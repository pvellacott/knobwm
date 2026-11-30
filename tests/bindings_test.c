#include "../src/bindings.c"

#include <assert.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>

static void write_config(const char *path, const char *text) {
    FILE *file = fopen(path, "w");
    assert(file != NULL);
    assert(fputs(text, file) >= 0);
    assert(fclose(file) == 0);
}

static void assert_table(const struct shortcut *expected) {
    for (size_t i = 0; i < SHORTCUT_COUNT; i++) {
        assert(strcmp(shortcuts[i].name, expected[i].name) == 0);
        assert(shortcuts[i].modifiers == expected[i].modifiers);
        assert(shortcuts[i].keysym == expected[i].keysym);
        assert(shortcuts[i].workspace == expected[i].workspace);
        assert(shortcuts[i].move == expected[i].move);
        assert(shortcuts[i].floating == expected[i].floating);
        assert(shortcuts[i].wm == expected[i].wm);
        assert(shortcuts[i].locked == expected[i].locked);
        assert(shortcuts[i].repeat == expected[i].repeat);
        assert(strcmp(shortcuts[i].command, expected[i].command) == 0);
    }
}

struct workspace_call {
    unsigned int count, workspace;
    bool move;
    enum floating_action floating;
    enum wm_action wm;
};

static void workspace_action(void *data, unsigned int workspace, bool move) {
    struct workspace_call *call = data;
    call->count++;
    call->workspace = workspace;
    call->move = move;
}

static void floating_action(void *data, enum floating_action action) {
    struct workspace_call *call = data;
    call->count++;
    call->floating = action;
}

static void wm_action(void *data, enum wm_action action) {
    struct workspace_call *call = data;
    call->count++;
    call->wm = action;
}

static void manage_locked(struct knobwm_bindings *bindings, struct workspace_call *call,
    bool locked)
{
    const struct bindings_handler handler = {
        .workspace = workspace_action,
        .floating = floating_action,
        .wm = wm_action,
        .data = call,
    };
    bindings_manage(bindings, locked, &handler);
}

static void manage(struct knobwm_bindings *bindings, struct workspace_call *call) {
    manage_locked(bindings, call, false);
}

/* The SigIgn mask from a copy of /proc/<pid>/status, once it is complete. */
static bool read_ignored_signals(const char *path, unsigned long long *mask) {
    FILE *file = fopen(path, "r");
    if (file == NULL) {
        return false;
    }
    char line[256];
    bool found = false;
    while (!found && fgets(line, sizeof line, file) != NULL) {
        found = sscanf(line, "SigIgn: %llx", mask) == 1;
    }
    fclose(file);
    return found;
}

static size_t shortcut_index(const char *name) {
    for (size_t i = 0; i < SHORTCUT_COUNT; i++) {
        if (strcmp(shortcuts[i].name, name) == 0) {
            return i;
        }
    }
    assert(!"no such shortcut");
    return 0;
}

int main(void) {
    assert(bindings_load(NULL, false));
    assert(shortcut_count == SHORTCUT_COUNT);
    const uint32_t ctrl_super = RIVER_SEAT_V1_MODIFIERS_CTRL | RIVER_SEAT_V1_MODIFIERS_MOD4;
    const uint32_t ctrl_super_shift = ctrl_super | RIVER_SEAT_V1_MODIFIERS_SHIFT;
    const uint32_t alt_shift = RIVER_SEAT_V1_MODIFIERS_MOD1 | RIVER_SEAT_V1_MODIFIERS_SHIFT;
    assert(SHORTCUT_COUNT == 9 * 2 + 7 + 3);
    assert(strcmp(shortcuts[0].name, "close") == 0);
    assert(shortcuts[0].modifiers == ctrl_super);
    assert(shortcuts[0].keysym == XKB_KEY_c);
    assert(shortcuts[0].wm == WM_CLOSE);
    bool seen[9][2] = {{false}};
    for (size_t i = 0; i < SHORTCUT_COUNT; i++) {
        const struct shortcut *shortcut = &shortcuts[i];
        if (shortcut->floating != FLOAT_NONE) {
            assert(shortcut->modifiers == ctrl_super);
            assert(shortcut->keysym == (shortcut->floating == FLOAT_TOGGLE ? XKB_KEY_v :
                shortcut->floating == FLOAT_MOVE ? BTN_LEFT : BTN_RIGHT));
            struct knobwm_bindings bindings = {0};
            struct workspace_call call = {0};
            if (pointer_shortcut(shortcut)) {
                pointer_pressed(&bindings.keys[i], NULL);
            } else {
                binding_pressed(&bindings.keys[i], NULL);
            }
            manage(&bindings, &call);
            assert(call.count == 1 && call.floating == shortcut->floating);
            manage(&bindings, &call);
            assert(call.count == 1);
            continue;
        }
        if (shortcut->wm != WM_NONE) {
            assert(shortcut->workspace == 0 && shortcut->command[0] == '\0');
            struct knobwm_bindings bindings = {0};
            struct workspace_call call = {0};
            binding_pressed(&bindings.keys[i], NULL);
            binding_released(&bindings.keys[i], NULL);
            manage(&bindings, &call);
            assert(call.count == 1 && call.wm == shortcut->wm);
            continue;
        }
        assert(shortcut->workspace >= 1 && shortcut->workspace <= 9);
        assert(!seen[shortcut->workspace - 1][shortcut->move]);
        seen[shortcut->workspace - 1][shortcut->move] = true;
        char name[64];
        snprintf(name, sizeof name, "%s%u",
            shortcut->move ? "move_to_workspace_" : "workspace_", shortcut->workspace);
        assert(strcmp(shortcut->name, name) == 0);
        assert(shortcut->modifiers == (ctrl_super |
            (shortcut->move ? RIVER_SEAT_V1_MODIFIERS_SHIFT : 0)));
        assert(shortcut->keysym == XKB_KEY_1 + shortcut->workspace - 1);

        struct knobwm_bindings bindings = {0};
        struct workspace_call call = {0};
        binding_pressed(&bindings.keys[i], NULL);
        manage(&bindings, &call);
        assert(call.count == 1);
        assert(call.workspace == shortcut->workspace);
        assert(call.move == shortcut->move);
        assert(!bindings.keys[i].pending);
        binding_released(&bindings.keys[i], NULL);
        manage(&bindings, &call);
        assert(call.count == 1);
    }
    for (unsigned int workspace = 0; workspace < 9; workspace++) {
        assert(seen[workspace][false] && seen[workspace][true]);
    }
    struct knobwm_bindings bindings = {0};
    struct workspace_call call = {0};
    struct shortcut defaults[SHORTCUT_COUNT];
    memcpy(defaults, shortcuts, sizeof defaults);

    char path[] = "build/bindings-test-XXXXXX";
    int fd = mkstemp(path);
    assert(fd != -1);
    assert(close(fd) == 0);

    const size_t exit_index = shortcut_index("exit");
    const struct {
        const char *text;
        uint32_t close_modifiers, close_key, exit_modifiers, exit_key;
    } valid[] = {
        {"", ctrl_super, XKB_KEY_c, ctrl_super_shift, XKB_KEY_e},
        {" \t# comment\r\n\r\n \t\n", ctrl_super, XKB_KEY_c, ctrl_super_shift, XKB_KEY_e},
        {" \t# shortcuts\r\n close \t= Alt+Shift+F1 \t\r\n"
         "\texit=Super+Ctrl+Shift+e \t",
            alt_shift, XKB_KEY_F1, ctrl_super_shift, XKB_KEY_e},
        {"close=plus", 0, XKB_KEY_plus, ctrl_super_shift, XKB_KEY_e},
        {"exit=Shift+Super+Alt+Ctrl+space\n",
            ctrl_super, XKB_KEY_c, ctrl_super | alt_shift, XKB_KEY_space},
        {"close=Ctrl+Super+Shift+e\nexit=Super+Ctrl+c\n",
            ctrl_super_shift, XKB_KEY_e, ctrl_super, XKB_KEY_c},
    };
    for (size_t i = 0; i < sizeof valid / sizeof valid[0]; i++) {
        memcpy(shortcuts, defaults, sizeof defaults);
        write_config(path, valid[i].text);
        assert(bindings_load(path, false));
        struct shortcut expected[SHORTCUT_COUNT];
        memcpy(expected, defaults, sizeof expected);
        expected[0].modifiers = valid[i].close_modifiers;
        expected[0].keysym = valid[i].close_key;
        expected[exit_index].modifiers = valid[i].exit_modifiers;
        expected[exit_index].keysym = valid[i].exit_key;
        assert_table(expected);
    }

    /* Every workspace action is configurable without changing its dispatch metadata. */
    for (size_t i = 0; i < SHORTCUT_COUNT; i++) {
        if (defaults[i].workspace == 0) {
            continue;
        }
        memcpy(shortcuts, defaults, sizeof defaults);
        char text[128];
        snprintf(text, sizeof text, "%s=Alt+Shift+F1\n", defaults[i].name);
        write_config(path, text);
        assert(bindings_load(path, false));
        struct shortcut expected[SHORTCUT_COUNT];
        memcpy(expected, defaults, sizeof expected);
        expected[i].modifiers = alt_shift;
        expected[i].keysym = XKB_KEY_F1;
        assert_table(expected);
    }

    write_config(path, "launch=Ctrl+Super+m fuzzel --no-icons\n"
        "launch = Alt+F2 foot --title=example\n");
    assert(bindings_load(path, false));
    assert(shortcut_count == SHORTCUT_COUNT + 2);
    assert(strcmp(shortcuts[SHORTCUT_COUNT].command, "fuzzel --no-icons") == 0);
    assert(strcmp(shortcuts[SHORTCUT_COUNT + 1].command, "foot --title=example") == 0);
    assert(shortcuts[SHORTCUT_COUNT + 1].keysym == XKB_KEY_F2);
    write_config(path, "launch=Ctrl+Super+m fuzzel\nlaunch=Ctrl+Super+m foot\n");
    assert(!bindings_load(path, false));
    assert(shortcut_count == SHORTCUT_COUNT + 2);
    assert(strcmp(shortcuts[SHORTCUT_COUNT].command, "fuzzel --no-icons") == 0);

    char command[] = "test\tone = one";
    char *argv[MAX_COMMAND_ARGS + 1];
    assert(command_argv(command, argv));
    assert(strcmp(argv[0], "test") == 0 && strcmp(argv[1], "one") == 0);
    assert(strcmp(argv[2], "=") == 0 && strcmp(argv[3], "one") == 0 && argv[4] == NULL);
    write_config(path, "launch=Ctrl+Super+F9 test one = one\n");
    assert(bindings_load(path, false));
    binding_pressed(&bindings.keys[SHORTCUT_COUNT], NULL);
    manage(&bindings, &call);
    int status;
    assert(waitpid(-1, &status, 0) > 0);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    manage(&bindings, &call);
    assert(waitpid(-1, &status, WNOHANG) == -1 && errno == ECHILD);

    /*
     * Launched programs get SIGCHLD back even though knobwm ignores it. cp
     * copies its own /proc status, showing what it inherited; a shell would
     * not do, because shells reset SIGCHLD themselves.
     */
    const char *result = "build/bindings-test-sigchld";
    unlink(result);
    assert(signal(SIGCHLD, SIG_IGN) != SIG_ERR);
    spawn_command("cp /proc/self/status build/bindings-test-sigchld");
    unsigned long long mask = 0;
    bool found = false;
    for (int tries = 0; !found && tries < 200; tries++) {
        poll(NULL, 0, 10); /* 10 ms, while cp starts and writes. */
        found = read_ignored_signals(result, &mask);
    }
    assert(found);
    assert((mask & (1ull << (SIGCHLD - 1))) == 0);
    assert(signal(SIGCHLD, SIG_DFL) != SIG_ERR);
    assert(unlink(result) == 0);

    write_config(path, "toggle_floating=Alt+F8\nmove_floating=Alt+MouseMiddle\n"
        "resize_floating=Super+MouseLeft\n");
    assert(bindings_load(path, false));
    assert(shortcuts[SHORTCUT_COUNT - 3].keysym == XKB_KEY_F8);
    assert(shortcuts[SHORTCUT_COUNT - 2].keysym == BTN_MIDDLE);
    assert(shortcuts[SHORTCUT_COUNT - 1].keysym == BTN_LEFT);
    write_config(path, "launch=Ctrl+Super+0x110 true\n");
    assert(bindings_load(path, false)); /* Keyboard and mouse codes are separate. */

    /* Flags sit between the action and '='. */
    write_config(path, "focus_right locked = Alt+F1\n"
        "launch repeat locked = XF86AudioRaiseVolume wpctl set-volume -l 1 @DEFAULT_AUDIO_SINK@ 5%+\n");
    assert(bindings_load(path, false));
    const size_t left = shortcut_index("focus_left"), right = shortcut_index("focus_right");
    assert(shortcuts[right].locked && !shortcuts[right].repeat);
    assert(!shortcuts[left].locked && !shortcuts[left].repeat);
    assert(shortcuts[SHORTCUT_COUNT].locked && shortcuts[SHORTCUT_COUNT].repeat);
    assert(shortcuts[SHORTCUT_COUNT].keysym == XKB_KEY_XF86AudioRaiseVolume);
    assert(strcmp(shortcuts[SHORTCUT_COUNT].command,
        "wpctl set-volume -l 1 @DEFAULT_AUDIO_SINK@ 5%+") == 0);

    /* While locked only 'locked' bindings run, even for presses racing the lock. */
    struct knobwm_bindings guarded = {0};
    struct workspace_call guarded_call = {0};
    binding_pressed(&guarded.keys[left], NULL);
    binding_pressed(&guarded.keys[right], NULL);
    manage_locked(&guarded, &guarded_call, true);
    assert(guarded.locked && !guarded.keys[left].pending);
    assert(guarded_call.count == 1 && guarded_call.wm == WM_FOCUS_RIGHT);
    binding_pressed(&guarded.keys[left], NULL);
    manage(&guarded, &guarded_call);
    assert(!guarded.locked);
    assert(guarded_call.count == 2 && guarded_call.wm == WM_FOCUS_LEFT);

    /* Holding a 'repeat' binding runs it again once the timer fires. */
    write_config(path, "focus_right repeat = Alt+F1\n");
    assert(bindings_load(path, false));
    struct knobwm_bindings held = {0};
    struct workspace_call held_call = {0};
    struct binding *key = &held.keys[right];
    binding_pressed(key, NULL);
    binding_released(key, NULL); /* Released within the same batch: no repeat. */
    manage(&held, &held_call);
    assert(held_call.count == 1 && repeating == NULL);
    binding_pressed(key, NULL);
    manage(&held, &held_call);
    assert(held_call.count == 2 && repeating == key);
    struct pollfd timer = {.fd = bindings_repeat_fd(), .events = POLLIN};
    assert(poll(&timer, 1, 2 * REPEAT_DELAY_MS) == 1);
    assert(bindings_repeat_due() && key->pending);
    manage(&held, &held_call);
    assert(held_call.count == 3 && repeating == key);
    binding_released(key, NULL); /* stop_repeat shares this handler. */
    assert(repeating == NULL && !key->held && !bindings_repeat_due());
    binding_pressed(key, NULL);
    manage(&held, &held_call);
    assert(repeating == key);
    manage_locked(&held, &held_call, true); /* Locking disables and stops it. */
    assert(repeating == NULL && held_call.count == 4);

    write_config(path, "");
    assert(bindings_load(path, false));
    assert(shortcut_count == SHORTCUT_COUNT);
    const char *invalid[] = {
        "toggle_floating=Ctrl+Super+c\n",
        "toggle_floating=Ctrl+Super+MouseLeft\n",
        "move_floating=Ctrl+Super+F1\n",
        "resize_floating=Ctrl+Super+MouseLeft\n",
        "move_floating=Alt+MouseMiddle\nresize_floating=Alt+MouseMiddle\n",
        "move_floating=Alt+MouseLeft\nmove_floating=Super+MouseLeft\n",
        "launch=Ctrl+Super+m\n",
        "close locked locked=Alt+F1\n",
        "close sticky=Alt+F1\n",
        "close locked\n",
        "move_floating locked=Alt+MouseLeft\n",
        "launch repeat=Ctrl+Super+m\n",
        "launch=Ctrl+Super+c fuzzel\n",
        "launch=UnknownKey fuzzel\n",
        "launch=Ctrl+Super+m fuzzel;foot\n",
        "launch=Ctrl+Super+m fuzzel | foot\n",
        "launch=Ctrl+Super+m foot --title='two words'\n",
        "launch=Ctrl+Super+m $TERMINAL\n",
        "launch=Ctrl+Super+m a b c d e f g h i j k l m n o p q\n",
        "workspace_0=Alt+F1\n",
        "workspace_10=Alt+F1\n",
        "move_to_workspace_0=Alt+F1\n",
        "move_to_workspace_10=Alt+F1\n",
        "workspace_1=Alt+F1\nworkspace_1=Alt+F2\n",
        "move_to_workspace_9=Alt+F1\nmove_to_workspace_9=Alt+F2\n",
        "workspace_1=Ctrl+Super+2\n",
        "move_to_workspace_9=Ctrl+Super+Shift+1\n",
        "workspace_1=Alt+F1\nmove_to_workspace_1=Alt+F1\n",
        "close=Ctrl+Super+1\n",
        "workspace_1=Alt+F1\nmove_to_workspace_9=UnknownKey\n",
        "unknown=Ctrl+c\n",
        "close=NotAnXKBKey\n",
        "close=Hyper+c\n",
        "close=ctrl+c\n",
        "close=Ctrl+Ctrl+c\n",
        "close=Alt+Shift+Alt+c\n",
        "close=F1\nclose=F2\n",
        "close=+c\n",
        "close=Ctrl++c\n",
        "close=Ctrl+\n",
        "close=+\n",
        "close Ctrl+c\n",
        "=Ctrl+c\n",
        "close=\n",
        "close= \t\r\n",
        "close=Ctrl+c junk\n",
        "close=Ctrl+c # inline comment\n",
        "close=Ctrl+ c\n",
        "close=Ctrl+c=oops\n",
        "close=Alt+F1\nexit=Alt+F1\n",
        "close=Ctrl+Super+Shift+e\n",
        "exit=Super+Ctrl+c\n",
        "exit=Alt+F2\nclose=NotAnXKBKey\n",
    };
    puts("Checking invalid bindings; the following diagnostics are expected:");
    assert(fflush(stdout) == 0);
    for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; i++) {
        memcpy(shortcuts, defaults, sizeof defaults);
        write_config(path, invalid[i]);
        assert(!bindings_load(path, false));
        assert_table(defaults);
    }

    memcpy(shortcuts, defaults, sizeof defaults);
    char long_line[600];
    memset(long_line, 'x', sizeof long_line - 1);
    long_line[0] = '#';
    long_line[sizeof long_line - 1] = '\0';
    write_config(path, long_line);
    assert(!bindings_load(path, false));
    assert_table(defaults);

    FILE *many = fopen(path, "w");
    assert(many != NULL);
    for (size_t i = 0; i <= MAX_SHORTCUTS - SHORTCUT_COUNT; i++) {
        assert(fprintf(many, "launch=Alt+0x%zx true\n", 0x1000 + i) > 0);
    }
    assert(fclose(many) == 0);
    assert(!bindings_load(path, false));
    assert_table(defaults);

    /* A failed load must preserve the current table, not restore defaults. */
    memcpy(shortcuts, defaults, sizeof defaults);
    write_config(path, "close=Alt+F1\nexit=Shift+F2\n");
    assert(bindings_load(path, false));
    struct shortcut current[SHORTCUT_COUNT];
    memcpy(current, shortcuts, sizeof current);
    write_config(path, "close=F3\nexit=UnknownKey\n");
    assert(!bindings_load(path, false));
    assert_table(current);

    /* No path at all gives the built-in shortcuts, even when not optional. */
    write_config(path, "close=Alt+F1\n");
    assert(bindings_load(path, false));
    assert(bindings_load(NULL, false));
    assert_table(defaults);

    assert(unlink(path) == 0);
    for (int optional = 0; optional <= 1; optional++) {
        memcpy(shortcuts, defaults, sizeof defaults);
        assert(bindings_load(path, optional) == (bool)optional);
        assert_table(defaults);

        memcpy(shortcuts, defaults, sizeof defaults);
        assert(!bindings_load("build", optional));
        assert_table(defaults);
    }

    puts("Bindings tests passed.");
    return 0;
}
