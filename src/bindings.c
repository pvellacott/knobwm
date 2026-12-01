#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/timerfd.h>
#include <unistd.h>
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#include <xkbcommon/xkbcommon.h>

#include "river-window-management-v1-client-protocol.h"
#include "river-xkb-bindings-v1-client-protocol.h"
#include "bindings.h"

extern char **environ;

#define CTRL_SUPER (RIVER_SEAT_V1_MODIFIERS_CTRL | RIVER_SEAT_V1_MODIFIERS_MOD4)
#define WORKSPACE_SHORTCUTS(n) \
    {.name = "workspace_" #n, .modifiers = CTRL_SUPER, .keysym = XKB_KEY_##n, \
        .workspace = n}, \
    {.name = "move_to_workspace_" #n, .modifiers = CTRL_SUPER | RIVER_SEAT_V1_MODIFIERS_SHIFT, \
        .keysym = XKB_KEY_##n, .workspace = n, .move = true}

/* River matches base-level keysyms with all modifiers before translated keysyms. */
static const struct shortcut {
    const char *name;
    uint32_t modifiers;
    uint32_t keysym; /* Linux button code for pointer actions. */
    /* Exactly one of the following says what the shortcut does. */
    unsigned int workspace;
    bool move;
    char command[256];
    enum floating_action floating;
    enum wm_action wm;
    /* Flags given before '=' in the bindings file. */
    bool locked; /* Stays enabled while the session is locked. */
    bool repeat; /* Runs again while held, like a typed key. */
} default_shortcuts[] = {
    {.name = "close", .modifiers = CTRL_SUPER, .keysym = XKB_KEY_c, .wm = WM_CLOSE},
    WORKSPACE_SHORTCUTS(1),
    WORKSPACE_SHORTCUTS(2),
    WORKSPACE_SHORTCUTS(3),
    WORKSPACE_SHORTCUTS(4),
    WORKSPACE_SHORTCUTS(5),
    WORKSPACE_SHORTCUTS(6),
    WORKSPACE_SHORTCUTS(7),
    WORKSPACE_SHORTCUTS(8),
    WORKSPACE_SHORTCUTS(9),
    {.name = "toggle_fullscreen", .modifiers = CTRL_SUPER, .keysym = XKB_KEY_f,
        .wm = WM_TOGGLE_FULLSCREEN},
    {.name = "focus_left", .modifiers = CTRL_SUPER, .keysym = XKB_KEY_Left,
        .wm = WM_FOCUS_LEFT},
    {.name = "focus_right", .modifiers = CTRL_SUPER, .keysym = XKB_KEY_Right,
        .wm = WM_FOCUS_RIGHT},
    {.name = "focus_up", .modifiers = CTRL_SUPER, .keysym = XKB_KEY_Up, .wm = WM_FOCUS_UP},
    {.name = "focus_down", .modifiers = CTRL_SUPER, .keysym = XKB_KEY_Down,
        .wm = WM_FOCUS_DOWN},
    {.name = "reload", .modifiers = CTRL_SUPER | RIVER_SEAT_V1_MODIFIERS_SHIFT,
        .keysym = XKB_KEY_r, .wm = WM_RELOAD},
    {.name = "exit", .modifiers = CTRL_SUPER | RIVER_SEAT_V1_MODIFIERS_SHIFT,
        .keysym = XKB_KEY_e, .wm = WM_EXIT},
    {.name = "toggle_floating", .modifiers = CTRL_SUPER, .keysym = XKB_KEY_v,
        .floating = FLOAT_TOGGLE},
    {.name = "move_floating", .modifiers = CTRL_SUPER, .keysym = BTN_LEFT,
        .floating = FLOAT_MOVE},
    {.name = "resize_floating", .modifiers = CTRL_SUPER, .keysym = BTN_RIGHT,
        .floating = FLOAT_RESIZE},
};

#undef WORKSPACE_SHORTCUTS
#undef CTRL_SUPER

#define SHORTCUT_COUNT (sizeof default_shortcuts / sizeof default_shortcuts[0])
#define MAX_SHORTCUTS 64
#define MAX_COMMAND_ARGS 16

static struct shortcut shortcuts[MAX_SHORTCUTS];
static size_t shortcut_count;

static bool pointer_shortcut(const struct shortcut *shortcut) {
    return shortcut->floating == FLOAT_MOVE || shortcut->floating == FLOAT_RESIZE;
}

static char *trim(char *text) {
    while (isspace((unsigned char)*text)) {
        text++;
    }
    char *end = text + strlen(text);
    while (end > text && isspace((unsigned char)end[-1])) {
        *--end = '\0';
    }
    return text;
}

/* Deliberately not a shell parser: arguments are separated only by whitespace. */
static bool command_argv(char *command, char *argv[MAX_COMMAND_ARGS + 1]) {
    if (strpbrk(command, "\"'\\;|&<>`$()") != NULL) {
        return false;
    }
    size_t count = 0;
    char *save;
    for (char *arg = strtok_r(command, " \t\r\n", &save); arg != NULL;
         arg = strtok_r(NULL, " \t\r\n", &save)) {
        if (count == MAX_COMMAND_ARGS) {
            return false;
        }
        argv[count++] = arg;
    }
    argv[count] = NULL;
    return count > 0;
}

void bindings_spawn(char *const argv[]) {
    /*
     * knobwm ignores SIGCHLD so its children are reaped automatically, but
     * programs it launches must not inherit that: tools such as wl-copy wait
     * for children of their own and fail when they can't.
     */
    posix_spawnattr_t attributes;
    sigset_t defaults;
    posix_spawnattr_init(&attributes);
    sigemptyset(&defaults);
    sigaddset(&defaults, SIGCHLD);
    posix_spawnattr_setsigdefault(&attributes, &defaults);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGDEF);
    pid_t pid;
    int error = posix_spawnp(&pid, argv[0], NULL, &attributes, argv, environ);
    posix_spawnattr_destroy(&attributes);
    if (error != 0) {
        fprintf(stderr, "knobwm: failed to spawn %s: %s\n", argv[0], strerror(error));
    }
}

static void spawn_command(const char *command) {
    char copy[sizeof shortcuts[0].command];
    strcpy(copy, command);
    char *argv[MAX_COMMAND_ARGS + 1];
    if (command_argv(copy, argv)) {
        bindings_spawn(argv);
    }
}

static bool parse_flags(char **save, bool *locked, bool *repeat) {
    *locked = false;
    *repeat = false;
    for (char *flag; (flag = strtok_r(NULL, " \t", save)) != NULL;) {
        bool *target = strcmp(flag, "locked") == 0 ? locked
            : strcmp(flag, "repeat") == 0 ? repeat : NULL;
        if (target == NULL || *target) {
            return false;
        }
        *target = true;
    }
    return true;
}

/* Consume "Modifier+" prefixes from *spec, leaving just the key or mouse button name. */
static bool parse_modifiers(char **spec, uint32_t *modifiers) {
    *modifiers = 0;
    char *key = *spec;
    char *plus;
    while ((plus = strchr(key, '+')) != NULL) {
        *plus = '\0';
        uint32_t modifier = 0;
        if (strcmp(key, "Ctrl") == 0) {
            modifier = RIVER_SEAT_V1_MODIFIERS_CTRL;
        } else if (strcmp(key, "Super") == 0) {
            modifier = RIVER_SEAT_V1_MODIFIERS_MOD4;
        } else if (strcmp(key, "Alt") == 0) {
            modifier = RIVER_SEAT_V1_MODIFIERS_MOD1;
        } else if (strcmp(key, "Shift") == 0) {
            modifier = RIVER_SEAT_V1_MODIFIERS_SHIFT;
        }
        if (modifier == 0 || (*modifiers & modifier) != 0) {
            return false;
        }
        *modifiers |= modifier;
        key = plus + 1;
    }
    *spec = key;
    return true;
}

static bool parse_key(const char *key, bool is_pointer, uint32_t *keysym, const char **error) {
    if (is_pointer) {
        if (strcmp(key, "MouseLeft") == 0) {
            *keysym = BTN_LEFT;
        } else if (strcmp(key, "MouseRight") == 0) {
            *keysym = BTN_RIGHT;
        } else if (strcmp(key, "MouseMiddle") == 0) {
            *keysym = BTN_MIDDLE;
        } else {
            *error = "pointer actions require MouseLeft, MouseRight, or MouseMiddle";
            return false;
        }
        return true;
    }
    *keysym = xkb_keysym_from_name(key, XKB_KEYSYM_NO_FLAGS);
    if (*keysym == XKB_KEY_NoSymbol) {
        *error = "unknown key (use an XKB keysym name, e.g. c, Return, F1, plus)";
        return false;
    }
    return true;
}

static bool has_duplicate_shortcut(const struct shortcut *list, size_t count) {
    for (size_t i = 0; i < count; i++) {
        for (size_t j = 0; j < i; j++) {
            if (pointer_shortcut(&list[i]) == pointer_shortcut(&list[j]) &&
                list[i].keysym == list[j].keysym &&
                list[i].modifiers == list[j].modifiers) {
                return true;
            }
        }
    }
    return false;
}

/* Parse one non-empty line: action [locked] [repeat] = Modifier+key [command] */
static const char *parse_binding_line(char *line, struct shortcut parsed[MAX_SHORTCUTS],
    size_t *count, bool seen[SHORTCUT_COUNT])
{
    const char *syntax = "expected action = Modifier+key (no spaces inside the shortcut)";
    char *equals = strchr(line, '=');
    if (equals == NULL) {
        return syntax;
    }
    *equals = '\0';

    char *save;
    char *name = strtok_r(line, " \t", &save);
    char value[256];
    int consumed = 0;
    if (name == NULL || sscanf(equals + 1, " %255s%n", value, &consumed) != 1) {
        return syntax;
    }

    bool locked, repeat;
    if (!parse_flags(&save, &locked, &repeat)) {
        return "unknown or repeated flag (use locked, repeat)";
    }

    char *command = trim(equals + 1 + consumed);
    size_t index = 0;
    if (strcmp(name, "launch") == 0) {
        if (*count == MAX_SHORTCUTS) {
            return "too many bindings (maximum 64 including built-in actions)";
        }
        char copy[sizeof parsed[0].command];
        char *argv[MAX_COMMAND_ARGS + 1];
        if (strlen(command) >= sizeof copy) {
            return "launch command too long (maximum 255 characters)";
        }
        strcpy(copy, command);
        if (!command_argv(copy, argv)) {
            return "expected a launch command with at most 16 words; no quotes or shell syntax";
        }
        index = (*count)++;
        parsed[index].name = "launch";
        strcpy(parsed[index].command, command);
    } else {
        for (index = 0; index < SHORTCUT_COUNT; index++) {
            if (strcmp(name, parsed[index].name) == 0) {
                break;
            }
        }
        if (index == SHORTCUT_COUNT || seen[index] || *command != '\0') {
            return "unknown/repeated action or unexpected trailing text";
        }
        seen[index] = true;
    }

    bool is_pointer = pointer_shortcut(&parsed[index]);
    if (is_pointer && (locked || repeat)) {
        return "pointer actions take no flags";
    }
    parsed[index].locked = locked;
    parsed[index].repeat = repeat;

    char *key = value;
    if (!parse_modifiers(&key, &parsed[index].modifiers)) {
        return "unknown or repeated modifier (use Ctrl, Super, Alt, Shift)";
    }
    const char *error = NULL;
    if (!parse_key(key, is_pointer, &parsed[index].keysym, &error)) {
        return error;
    }
    return NULL;
}

bool bindings_load(const char *path, bool optional) {
    FILE *file = path != NULL ? fopen(path, "r") : NULL;
    if (file == NULL) {
        if (path == NULL || (optional && errno == ENOENT)) {
            memcpy(shortcuts, default_shortcuts, sizeof default_shortcuts);
            shortcut_count = SHORTCUT_COUNT;
            return true;
        }
        fprintf(stderr, "knobwm: cannot open bindings %s: %s\n", path, strerror(errno));
        return false;
    }

    struct shortcut parsed[MAX_SHORTCUTS] = {0};
    memcpy(parsed, default_shortcuts, sizeof default_shortcuts);
    size_t count = SHORTCUT_COUNT;
    bool seen[SHORTCUT_COUNT] = {false};
    char line[512];
    unsigned int line_number = 0;
    const char *error = NULL;

    while (fgets(line, sizeof line, file) != NULL) {
        line_number++;
        if (strchr(line, '\n') == NULL && !feof(file)) {
            error = "line too long";
            break;
        }
        char *start = trim(line);
        if (*start == '\0' || *start == '#') {
            continue;
        }
        error = parse_binding_line(start, parsed, &count, seen);
        if (error != NULL) {
            break;
        }
    }

    if (ferror(file)) {
        error = "failed to read bindings";
    }
    if (fclose(file) != 0 && error == NULL) {
        error = "failed to close bindings";
    }
    /* Check after parsing so two actions can exchange shortcuts. */
    if (error == NULL && has_duplicate_shortcut(parsed, count)) {
        error = "two actions use the same shortcut";
    }
    if (error != NULL) {
        fprintf(stderr, "knobwm: %s:%u: %s\n", path, line_number, error);
        return false;
    }
    memcpy(shortcuts, parsed, sizeof shortcuts);
    shortcut_count = count;
    return true;
}

/* The usual XKB defaults: 600 ms before repeating, then 25 per second. */
#define REPEAT_DELAY_MS 600
#define REPEAT_INTERVAL_MS 40

struct binding {
    struct river_xkb_binding_v1 *proxy;
    struct river_pointer_binding_v1 *pointer;
    bool pending;
    bool held; /* Pressed and not yet released or told to stop repeating. */
};

struct knobwm_bindings {
    struct binding keys[MAX_SHORTCUTS];
    bool locked;
};

/* Only one key repeats at a time, so a single timer serves every seat. */
static int repeat_timer = -1;
static struct binding *repeating;

int bindings_repeat_fd(void) {
    static bool created;
    if (!created) {
        created = true;
        repeat_timer = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
        if (repeat_timer == -1) {
            perror("knobwm: key repeat disabled: timerfd_create");
        }
    }
    return repeat_timer;
}

static struct timespec milliseconds(long ms) {
    return (struct timespec){.tv_sec = ms / 1000, .tv_nsec = ms % 1000 * 1000000};
}

/* Start repeating binding, or stop repeating with NULL. */
static void set_repeating(struct binding *binding) {
    repeating = binding;
    struct itimerspec timer = {0};
    if (binding != NULL) {
        timer.it_value = milliseconds(REPEAT_DELAY_MS);
        timer.it_interval = milliseconds(REPEAT_INTERVAL_MS);
    }
    if (bindings_repeat_fd() != -1) {
        timerfd_settime(repeat_timer, 0, &timer, NULL);
    }
}

static void stop_repeating(struct binding *binding) {
    binding->held = false;
    if (repeating == binding) {
        set_repeating(NULL);
    }
}

bool bindings_repeat_due(void) {
    uint64_t expirations;
    if (read(repeat_timer, &expirations, sizeof expirations) != sizeof expirations ||
        repeating == NULL) {
        return false;
    }
    repeating->pending = true;
    return true;
}

static void binding_pressed(void *data, struct river_xkb_binding_v1 *proxy) {
    (void)proxy;
    struct binding *binding = data;
    binding->pending = true;
    binding->held = true;
}

/* Also handles stop_repeat: River sends it when another key is pressed meanwhile. */
static void binding_released(void *data, struct river_xkb_binding_v1 *proxy) {
    (void)proxy;
    stop_repeating(data);
}

static const struct river_xkb_binding_v1_listener binding_listener = {
    .pressed = binding_pressed,
    .released = binding_released,
    .stop_repeat = binding_released,
};

static void pointer_pressed(void *data, struct river_pointer_binding_v1 *proxy) {
    (void)proxy;
    struct binding *binding = data;
    binding->pending = true;
}

static void pointer_released(void *data, struct river_pointer_binding_v1 *proxy) {
    (void)data;
    (void)proxy;
}

static const struct river_pointer_binding_v1_listener pointer_listener = {
    .pressed = pointer_pressed,
    .released = pointer_released,
};

static void set_enabled(struct binding *binding, bool enabled) {
    if (binding->pointer != NULL) {
        if (enabled) {
            river_pointer_binding_v1_enable(binding->pointer);
        } else {
            river_pointer_binding_v1_disable(binding->pointer);
        }
    } else if (binding->proxy != NULL) {
        if (enabled) {
            river_xkb_binding_v1_enable(binding->proxy);
        } else {
            river_xkb_binding_v1_disable(binding->proxy);
        }
    }
    if (!enabled) {
        stop_repeating(binding);
    }
}

struct knobwm_bindings *bindings_create(
    struct river_xkb_bindings_v1 *manager, struct river_seat_v1 *seat
) {
    struct knobwm_bindings *bindings = calloc(1, sizeof *bindings);
    if (bindings == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < shortcut_count; i++) {
        struct binding *binding = &bindings->keys[i];
        if (pointer_shortcut(&shortcuts[i])) {
            binding->pointer = river_seat_v1_get_pointer_binding(
                seat, shortcuts[i].keysym, shortcuts[i].modifiers);
            if (binding->pointer == NULL || river_pointer_binding_v1_add_listener(
                    binding->pointer, &pointer_listener, binding) != 0) {
                bindings_destroy(bindings);
                return NULL;
            }
        } else {
            binding->proxy = river_xkb_bindings_v1_get_xkb_binding(
                manager, seat, shortcuts[i].keysym, shortcuts[i].modifiers);
            if (binding->proxy == NULL || river_xkb_binding_v1_add_listener(
                    binding->proxy, &binding_listener, binding) != 0) {
                bindings_destroy(bindings);
                return NULL;
            }
        }
        set_enabled(binding, true);
    }
    return bindings;
}

static void run_shortcut(const struct shortcut *shortcut,
    const struct bindings_handler *handler)
{
    if (shortcut->floating != FLOAT_NONE) {
        handler->floating(handler->data, shortcut->floating);
    } else if (shortcut->wm != WM_NONE) {
        handler->wm(handler->data, shortcut->wm);
    } else if (shortcut->workspace != 0) {
        handler->workspace(handler->data, shortcut->workspace, shortcut->move);
    } else if (shortcut->command[0] != '\0') {
        spawn_command(shortcut->command);
    }
}

void bindings_manage(struct knobwm_bindings *bindings, bool locked,
    const struct bindings_handler *handler)
{
    if (bindings->locked != locked) {
        bindings->locked = locked;
        for (size_t i = 0; i < shortcut_count; i++) {
            if (!shortcuts[i].locked) {
                set_enabled(&bindings->keys[i], !locked);
            }
        }
    }
    for (size_t i = 0; i < shortcut_count; i++) {
        struct binding *binding = &bindings->keys[i];
        if (!binding->pending) {
            continue;
        }
        binding->pending = false;
        /* A press may arrive in the same batch as the lock that disabled it. */
        if (locked && !shortcuts[i].locked) {
            continue;
        }
        run_shortcut(&shortcuts[i], handler);
        /* The press may already have been released within this batch. */
        if (shortcuts[i].repeat && binding->held && repeating != binding) {
            set_repeating(binding);
        }
    }
}

void bindings_destroy(struct knobwm_bindings *bindings) {
    if (bindings == NULL) {
        return;
    }
    for (size_t i = 0; i < MAX_SHORTCUTS; i++) {
        stop_repeating(&bindings->keys[i]);
        if (bindings->keys[i].proxy != NULL) {
            river_xkb_binding_v1_destroy(bindings->keys[i].proxy);
        }
        if (bindings->keys[i].pointer != NULL) {
            river_pointer_binding_v1_destroy(bindings->keys[i].pointer);
        }
    }
    free(bindings);
}
