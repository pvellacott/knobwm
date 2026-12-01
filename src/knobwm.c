#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include <signal.h>
#include <wayland-client.h>

#include "river-window-management-v1-client-protocol.h"
#include "river-xkb-bindings-v1-client-protocol.h"
#include "river-layer-shell-v1-client-protocol.h"
#include "bindings.h"
#include "config.h"
#include "ipc.h"
#include "layout.h"

#define ALL_EDGES (RIVER_WINDOW_V1_EDGES_TOP | RIVER_WINDOW_V1_EDGES_BOTTOM | \
    RIVER_WINDOW_V1_EDGES_LEFT | RIVER_WINDOW_V1_EDGES_RIGHT)

struct knobwm_window {
    struct knobwm *state;
    struct river_window_v1 *window;
    struct river_node_v1 *node;
    struct wl_list link;
    struct wl_list layout_link;
    bool needs_initial_configure;
    bool hidden;
    bool floating;
    bool awaiting_size; /* Floating at a size of its own choosing, not yet known. */
    bool has_parent;    /* Dialogs and other transient windows. */
    bool informed_tiled; /* What the window was last told by set_tiled. */
    bool decoration_hint_pending; /* Answer with use_ssd in the next manage sequence. */
    int32_t pid; /* From River's unreliable_pid; 0 when unknown. */
    bool fullscreen; /* Wanted by the user or the client. */
    struct knobwm_output *fullscreen_output; /* Where River shows it fullscreen. */
    unsigned int workspace;
    int32_t width;
    int32_t height;
    int32_t min_width, min_height, max_width, max_height;
    int32_t float_x, float_y, float_width, float_height;
    struct box tile; /* Layout slot, borders included; only meaningful for tiles. */
    double split_ratio; /* Share of its cut given to the left or top; 0 means even. */
    struct split split; /* The cut this tile made in the last layout. */
    int32_t x;
    int32_t y;
    int32_t proposed_width;
    int32_t proposed_height;
    int32_t border_width;
};

struct knobwm_output {
    struct knobwm *state;
    struct river_output_v1 *output;
    struct river_layer_shell_output_v1 *layer_output;
    struct wl_list link;
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
    bool has_non_exclusive_area;
    int32_t usable_x;
    int32_t usable_y;
    int32_t usable_width;
    int32_t usable_height;
};

/* An edge of a tile being resized: the window whose cut made it, as the drag began. */
struct tile_edge {
    struct knobwm_window *owner;
    double start_ratio;
    int32_t size;
};

enum layer_focus {
    LAYER_FOCUS_NONE,
    LAYER_FOCUS_NON_EXCLUSIVE,
    LAYER_FOCUS_EXCLUSIVE,
};

struct knobwm_seat {
    struct knobwm *state;
    struct river_seat_v1 *seat;
    struct river_layer_shell_seat_v1 *layer_seat;
    enum layer_focus layer_focus;
    bool window_interacted;
    bool window_focus;
    bool removed;
    struct knobwm_window *hovered;
    struct knobwm_window *op_window;
    enum floating_action op;
    int32_t op_x, op_y, op_width, op_height;
    int32_t op_dx, op_dy;
    /* Resizing a tile drags the cuts along its vertical and horizontal edges. */
    bool op_tiled;
    struct tile_edge op_vertical, op_horizontal;
    bool op_released;
    struct knobwm_bindings *bindings;
    struct wl_list link;
};

struct knobwm {
    struct knobwm_config config;
    const char *config_file;
    const char *bindings_file;
    bool config_optional;
    bool bindings_optional;
    bool reload_pending;
    unsigned int workspace;
    bool locked;
    struct box usable; /* Output area left by panels, from the last manage sequence. */
    struct river_window_manager_v1 *window_manager;
    struct river_xkb_bindings_v1 *xkb_bindings;
    struct river_layer_shell_v1 *layer_shell;
    uint32_t layer_shell_name;
    uint32_t window_manager_name;
    uint32_t window_manager_version;
    int exit_status;
    bool exiting; /* exit_session was requested. */

    struct wl_list windows;
    struct wl_list layout_windows;
    struct wl_list outputs;
    struct wl_list seats;
};

static void layer_output_area(void *data,
    struct river_layer_shell_output_v1 *layer_output,
    int32_t x, int32_t y, int32_t width, int32_t height)
{
    struct knobwm_output *output = data;
    (void)layer_output;
    output->has_non_exclusive_area = true;
    output->usable_x = x;
    output->usable_y = y;
    output->usable_width = width;
    output->usable_height = height;
}

static const struct river_layer_shell_output_v1_listener layer_output_listener = {
    .non_exclusive_area = layer_output_area,
};

static void layer_focus_exclusive(void *data,
    struct river_layer_shell_seat_v1 *layer_seat)
{
    struct knobwm_seat *seat = data;
    (void)layer_seat;
    seat->layer_focus = LAYER_FOCUS_EXCLUSIVE;
}

static void layer_focus_non_exclusive(void *data,
    struct river_layer_shell_seat_v1 *layer_seat)
{
    struct knobwm_seat *seat = data;
    (void)layer_seat;
    seat->layer_focus = LAYER_FOCUS_NON_EXCLUSIVE;
}

static void layer_focus_none(void *data,
    struct river_layer_shell_seat_v1 *layer_seat)
{
    struct knobwm_seat *seat = data;
    (void)layer_seat;
    seat->layer_focus = LAYER_FOCUS_NONE;
}

static const struct river_layer_shell_seat_v1_listener layer_seat_listener = {
    .focus_exclusive = layer_focus_exclusive,
    .focus_non_exclusive = layer_focus_non_exclusive,
    .focus_none = layer_focus_none,
};

static void layer_output_init(struct knobwm *state, struct knobwm_output *output) {
    if (state->layer_shell == NULL || output->layer_output != NULL) {
        return;
    }
    output->layer_output = river_layer_shell_v1_get_output(
        state->layer_shell, output->output);
    if (output->layer_output == NULL) {
        fprintf(stderr, "knobwm: failed to create layer-shell output\n");
        exit(EXIT_FAILURE);
    }
    river_layer_shell_output_v1_add_listener(
        output->layer_output, &layer_output_listener, output);
}

static void layer_seat_init(struct knobwm *state, struct knobwm_seat *seat) {
    if (state->layer_shell == NULL || seat->layer_seat != NULL) {
        return;
    }
    seat->layer_seat = river_layer_shell_v1_get_seat(state->layer_shell, seat->seat);
    if (seat->layer_seat == NULL) {
        fprintf(stderr, "knobwm: failed to create layer-shell seat\n");
        exit(EXIT_FAILURE);
    }
    river_layer_shell_seat_v1_add_listener(
        seat->layer_seat, &layer_seat_listener, seat);
}

static struct knobwm_window *selected_window(struct knobwm *state) {
    struct knobwm_window *window;
    wl_list_for_each(window, &state->windows, link) {
        if (window->workspace == state->workspace) {
            return window;
        }
    }
    return NULL;
}

static void select_window(struct knobwm_seat *seat,
    struct knobwm_window *window, bool interacted)
{
    struct knobwm *state = seat->state;
    if (seat->op != FLOAT_NONE || window->workspace != state->workspace || window->hidden ||
        seat->layer_focus == LAYER_FOCUS_EXCLUSIVE ||
        (seat->layer_focus == LAYER_FOCUS_NON_EXCLUSIVE && !interacted)) {
        return;
    }
    /* Selection changes focus/stacking, never the order of tiles. */
    wl_list_remove(&window->link);
    wl_list_insert(&state->windows, &window->link);
    seat->window_interacted = true;
}

/*
 * Programs launched by bindings inherit knobwm's environment, so this hands
 * them the focused window's process, e.g. to open a terminal in its directory.
 */
static void export_focused_pid(const struct knobwm_window *focused) {
    if (focused != NULL && focused->pid > 0) {
        char pid[16];
        snprintf(pid, sizeof pid, "%d", (int)focused->pid);
        setenv("KNOBWM_FOCUSED_PID", pid, 1);
    } else {
        unsetenv("KNOBWM_FOCUSED_PID");
    }
}

/* Dialogs and windows that can't be resized make poor tiles, so they float. */
static bool wants_floating(const struct knobwm_window *window) {
    bool fixed_size = window->min_width > 0 && window->min_width == window->max_width &&
        window->min_height > 0 && window->min_height == window->max_height;
    return window->has_parent || fixed_size;
}

static int32_t clamp(int64_t value, int32_t low, int32_t high) {
    return value < low ? low : value > high ? high : (int32_t)value;
}

static bool is_workspace_tile(struct knobwm *state, struct knobwm_window *window) {
    return window->workspace == state->workspace && !window->floating;
}

static double split_ratio(const struct knobwm_window *window) {
    return window->split_ratio > 0 ? window->split_ratio : 0.5;
}

/* The tile before window in layout order, whose cut is the edge window's tile starts at. */
static struct knobwm_window *previous_tile(struct knobwm *state, struct knobwm_window *window) {
    struct wl_list *link;
    for (link = window->layout_link.prev; link != &state->layout_windows; link = link->prev) {
        struct knobwm_window *item = wl_container_of(link, item, layout_link);
        if (is_workspace_tile(state, item)) {
            return item;
        }
    }
    return NULL;
}

/*
 * A tile is bounded by at most two cuts: its own, towards the windows after
 * it, and the previous tile's, which it was carved from. They always run in
 * different directions, so one follows the pointer sideways and one up and down.
 * Returns false for a tile with no edge to move, such as the only one.
 */
static bool grab_tile_edges(struct knobwm_seat *seat, struct knobwm_window *window) {
    struct knobwm_window *owners[] = {window, previous_tile(seat->state, window)};
    seat->op_vertical = seat->op_horizontal = (struct tile_edge){0};
    for (size_t i = 0; i < sizeof owners / sizeof owners[0]; i++) {
        struct knobwm_window *owner = owners[i];
        if (owner == NULL || owner->split.size == 0) {
            continue;
        }
        struct tile_edge *edge = owner->split.side_by_side
            ? &seat->op_vertical : &seat->op_horizontal;
        *edge = (struct tile_edge){owner, split_ratio(owner), owner->split.size};
    }
    return seat->op_vertical.owner != NULL || seat->op_horizontal.owner != NULL;
}

static void drag_edge(struct tile_edge *edge, int32_t delta, int32_t min_size) {
    if (edge->owner != NULL) {
        edge->owner->split_ratio = split_drag(edge->start_ratio, delta, edge->size, min_size);
    }
}

static void floating_action(void *data, enum floating_action action) {
    struct knobwm_seat *seat = data;
    struct knobwm_window *window = action == FLOAT_TOGGLE
        ? selected_window(seat->state) : seat->hovered;
    if (window == NULL || window->hidden || window->workspace != seat->state->workspace ||
        !seat->window_focus || seat->layer_focus == LAYER_FOCUS_EXCLUSIVE) {
        return;
    }
    if (action == FLOAT_TOGGLE) {
        /* A fullscreen window's size is the output's, not one worth remembering. */
        if (window->floating && window->fullscreen_output == NULL) {
            window->float_width = window->width > 0 ? window->width : window->float_width;
            window->float_height = window->height > 0 ? window->height : window->float_height;
        }
        window->floating = !window->floating;
        window->awaiting_size = false; /* The user has decided; no auto-centring later. */
        return;
    }
    /* Tiles keep their place in the layout, so they can be resized but not moved. */
    bool tiled = !window->floating;
    if ((tiled && action != FLOAT_RESIZE) || window->fullscreen || seat->op != FLOAT_NONE) {
        return;
    }
    struct knobwm_seat *other;
    wl_list_for_each(other, &seat->state->seats, link) {
        if (other->op_window == window) {
            return;
        }
    }
    if (tiled && !grab_tile_edges(seat, window)) {
        return;
    }
    seat->op_tiled = tiled;
    wl_list_remove(&window->link);
    wl_list_insert(&seat->state->windows, &window->link);
    seat->window_interacted = true;
    seat->op = action;
    seat->op_window = window;
    seat->op_x = window->x;
    seat->op_y = window->y;
    seat->op_width = window->width > 0 ? window->width : window->float_width;
    seat->op_height = window->height > 0 ? window->height : window->float_height;
    seat->op_dx = seat->op_dy = 0;
    seat->op_released = false;
    if (action == FLOAT_RESIZE) {
        river_window_v1_inform_resize_start(window->window);
    }
    river_seat_v1_op_start_pointer(seat->seat);
}

/* Only called during a manage sequence; a closed window has already been cleared. */
static void end_operation(struct knobwm_seat *seat) {
    if (seat->op == FLOAT_NONE) {
        return;
    }
    if (seat->op == FLOAT_RESIZE && seat->op_window != NULL) {
        river_window_v1_inform_resize_end(seat->op_window->window);
    }
    river_seat_v1_op_end(seat->seat);
    seat->op = FLOAT_NONE;
    seat->op_window = NULL;
    seat->op_tiled = false;
    seat->op_vertical = seat->op_horizontal = (struct tile_edge){0};
    seat->op_released = false;
}

static void workspace_action(void *data, unsigned int workspace, bool move) {
    struct knobwm_seat *seat = data;
    struct knobwm *state = seat->state;
    if (workspace < 1 || workspace > 9 || workspace == state->workspace) {
        return;
    }
    if (move) {
        struct knobwm_window *window = selected_window(state);
        if (!seat->window_focus || window == NULL) {
            return;
        }
        window->workspace = workspace;
        /* Append to the destination's tiles without changing its existing order. */
        wl_list_remove(&window->layout_link);
        wl_list_insert(state->layout_windows.prev, &window->layout_link);
    } else {
        state->workspace = workspace;
    }
}

/* Tell status bars which workspaces are in use; ipc skips unchanged updates. */
static void publish_status(struct knobwm *state) {
    struct ipc_status status = {.workspace = state->workspace};
    struct knobwm_window *window;
    wl_list_for_each(window, &state->windows, link) {
        status.occupied[window->workspace - 1] = true;
        if (window->workspace == state->workspace && window->fullscreen_output != NULL) {
            status.fullscreen = true;
        }
    }
    ipc_publish(&status);
}

/*
 * The tile next to from in direction dir: the nearest, then the best aligned,
 * then the most recently used. From a floating window or with nothing
 * focused, every direction leads back to the most recently used tile.
 */
static struct knobwm_window *neighbour(struct knobwm *state,
    struct knobwm_window *from, enum direction dir)
{
    struct knobwm_window *item, *best = NULL;
    int32_t best_gap = 0, best_offset = 0;
    wl_list_for_each(item, &state->windows, link) {
        if (item == from || !is_workspace_tile(state, item)) {
            continue;
        }
        if (from == NULL || from->floating) {
            return item;
        }
        int32_t gap, offset;
        if (box_towards(from->tile, item->tile, dir, &gap, &offset) &&
            (best == NULL || gap < best_gap || (gap == best_gap && offset < best_offset))) {
            best = item;
            best_gap = gap;
            best_offset = offset;
        }
    }
    return best;
}

static void wm_action(void *data, enum wm_action action) {
    struct knobwm_seat *seat = data;
    struct knobwm *state = seat->state;
    struct knobwm_window *focused = seat->window_focus ? selected_window(state) : NULL;
    switch (action) {
    case WM_NONE:
        break;
    case WM_CLOSE:
        if (focused != NULL) {
            river_window_v1_close(focused->window);
        }
        break;
    case WM_TOGGLE_FULLSCREEN:
        if (focused != NULL) {
            focused->fullscreen = !focused->fullscreen;
        }
        break;
    case WM_FOCUS_LEFT:
    case WM_FOCUS_RIGHT:
    case WM_FOCUS_UP:
    case WM_FOCUS_DOWN: {
        enum direction dir = action == WM_FOCUS_LEFT ? DIRECTION_LEFT
            : action == WM_FOCUS_RIGHT ? DIRECTION_RIGHT
            : action == WM_FOCUS_UP ? DIRECTION_UP : DIRECTION_DOWN;
        struct knobwm_window *target = neighbour(state, focused, dir);
        if (target != NULL) {
            select_window(seat, target, true);
        }
        break;
    }
    case WM_RELOAD:
        state->reload_pending = true;
        break;
    case WM_EXIT:
        if (state->window_manager_version >= 4) {
            river_window_manager_v1_exit_session(state->window_manager);
            state->exiting = true;
        } else {
            fprintf(stderr, "knobwm: this River version cannot exit the session\n");
        }
        break;
    }
}

/* Bring River's fullscreen state in line with what the window wants. */
static void sync_fullscreen(struct knobwm_window *window, struct knobwm_output *output) {
    if (window->fullscreen && output != NULL && window->fullscreen_output != output) {
        river_window_v1_fullscreen(window->window, output->output);
        river_window_v1_inform_fullscreen(window->window);
        window->fullscreen_output = output;
    } else if (!window->fullscreen && window->fullscreen_output != NULL) {
        river_window_v1_exit_fullscreen(window->window);
        river_window_v1_inform_not_fullscreen(window->window);
        window->fullscreen_output = NULL;
        /* River leaves the size undefined until the layout proposes one again. */
        window->proposed_width = window->proposed_height = 0;
    }
}

/*
 * Tell the window whether it is tiled. Tiled windows fill the size they are
 * given; otherwise apps like foot round down to whole character cells and
 * leave a strip of empty space on the right and bottom.
 */
static void inform_tiled(struct knobwm_window *window, bool tiled) {
    if (window->informed_tiled == tiled) {
        return;
    }
    river_window_v1_set_tiled(window->window, tiled ? ALL_EDGES : RIVER_WINDOW_V1_EDGES_NONE);
    window->informed_tiled = tiled;
}

/* Compare proposals, not client-selected sizes, to avoid resize loops. */
static void propose_dimensions(struct knobwm_window *window, int32_t width, int32_t height) {
    if (window->fullscreen_output != NULL ||
        (window->proposed_width == width && window->proposed_height == height)) {
        return;
    }
    river_window_v1_propose_dimensions(window->window, width, height);
    window->proposed_width = width;
    window->proposed_height = height;
}

static bool layer_owns_focus(const struct knobwm_seat *seat, bool has_window) {
    return seat->layer_focus == LAYER_FOCUS_EXCLUSIVE ||
        (seat->layer_focus == LAYER_FOCUS_NON_EXCLUSIVE &&
         !(seat->window_interacted && has_window));
}

static struct knobwm_output *active_output(struct knobwm *state) {
    struct knobwm_output *output;
    wl_list_for_each(output, &state->outputs, link) {
        if (output->width > 0 && output->height > 0) {
            return output;
        }
    }
    return NULL;
}

static struct box output_usable_area(struct knobwm_output *output) {
    if (output == NULL) {
        return (struct box){0};
    }
    if (output->layer_output != NULL) {
        river_layer_shell_output_v1_set_default(output->layer_output);
    }
    if (output->has_non_exclusive_area) {
        return (struct box){
            output->usable_x, output->usable_y,
            output->usable_width, output->usable_height,
        };
    }
    return (struct box){output->x, output->y, output->width, output->height};
}

static void destroy_removed_seats(struct knobwm *state) {
    struct knobwm_seat *seat, *next;
    wl_list_for_each_safe(seat, next, &state->seats, link) {
        if (!seat->removed) {
            continue;
        }
        end_operation(seat);
        wl_list_remove(&seat->link);
        bindings_destroy(seat->bindings);
        if (seat->layer_seat != NULL) {
            river_layer_shell_seat_v1_destroy(seat->layer_seat);
        }
        river_seat_v1_destroy(seat->seat);
        free(seat);
    }
}

static void reload_config(struct knobwm *state) {
    state->reload_pending = false;
    bool config_ok = config_load(&state->config, state->config_file, state->config_optional);
    bool bindings_ok = bindings_load(state->bindings_file, state->bindings_optional);
    if (!config_ok || !bindings_ok) {
        if (state->xkb_bindings != NULL) {
            const char *terminal = getenv("TERMINAL");
            char *const argv[] = {
                (char *)(terminal != NULL && *terminal != '\0' ? terminal : "foot"),
                "-e", "sh", "-c", "knobwm; read -r _", NULL,
            };
            bindings_spawn(argv);
        }
        return;
    }
    struct knobwm_seat *seat;
    wl_list_for_each(seat, &state->seats, link) {
        bindings_destroy(seat->bindings);
        seat->bindings = NULL;
    }
}

static void manage_seat_bindings(struct knobwm *state, bool usable) {
    struct knobwm_seat *seat;
    wl_list_for_each(seat, &state->seats, link) {
        if (seat->bindings == NULL) {
            seat->bindings = bindings_create(state->xkb_bindings, seat->seat);
            if (seat->bindings == NULL) {
                fprintf(stderr, "knobwm: failed to create keyboard bindings\n");
                state->exit_status = 1;
                break;
            }
        }
        struct knobwm_window *focused = usable ? selected_window(state) : NULL;
        seat->window_focus = !layer_owns_focus(seat, focused != NULL) && focused != NULL;
        export_focused_pid(seat->window_focus ? focused : NULL);
        const struct bindings_handler handler = {
            .workspace = workspace_action,
            .floating = floating_action,
            .wm = wm_action,
            .data = seat,
        };
        bindings_manage(seat->bindings, state->locked, &handler);
    }
}

static void manage_pointer_ops(struct knobwm *state, bool usable, int32_t min_tile) {
    struct knobwm_seat *seat;
    wl_list_for_each(seat, &state->seats, link) {
        struct knobwm_window *window = seat->op_window;
        if (seat->op == FLOAT_NONE) {
            continue;
        }
        /* Floating or tiling the window mid-drag ends the drag. */
        if (window == NULL || window->floating == seat->op_tiled ||
            window->workspace != state->workspace ||
            !usable || seat->layer_focus != LAYER_FOCUS_NONE) {
            end_operation(seat);
            continue;
        }
        if (seat->op_tiled) {
            drag_edge(&seat->op_vertical, seat->op_dx, min_tile);
            drag_edge(&seat->op_horizontal, seat->op_dy, min_tile);
        } else if (seat->op == FLOAT_MOVE) {
            window->float_x = clamp((int64_t)seat->op_x + seat->op_dx, INT32_MIN, INT32_MAX);
            window->float_y = clamp((int64_t)seat->op_y + seat->op_dy, INT32_MIN, INT32_MAX);
        } else {
            window->float_width = clamp((int64_t)seat->op_width + seat->op_dx, 1, INT32_MAX);
            window->float_height = clamp((int64_t)seat->op_height + seat->op_dy, 1, INT32_MAX);
        }
        /* Apply the last delta even when release arrives in the same batch. */
        if (seat->op_released) {
            end_operation(seat);
        }
    }
}

static void place_floating(struct knobwm *state, struct knobwm_window *window) {
    struct box usable = state->usable;
    int32_t border = state->config.border_width;
    border = clamp(border, 0, (usable.width - 1) / 2);
    border = clamp(border, 0, (usable.height - 1) / 2);
    window->border_width = border;
    inform_tiled(window, false);
    if (window->awaiting_size) {
        return; /* Centred in render_start once the window has picked a size. */
    }
    int32_t available_width = usable.width - 2 * border;
    int32_t available_height = usable.height - 2 * border;
    bool initial = window->float_width == 0;
    if (initial) {
        window->float_width = available_width - available_width / 3;
        window->float_height = available_height - available_height / 3;
    }
    int32_t max_width = window->max_width > 0
        ? clamp(window->max_width, 1, available_width) : available_width;
    int32_t max_height = window->max_height > 0
        ? clamp(window->max_height, 1, available_height) : available_height;
    window->float_width = clamp(window->float_width,
        clamp(window->min_width, 1, max_width), max_width);
    window->float_height = clamp(window->float_height,
        clamp(window->min_height, 1, max_height), max_height);
    if (initial) {
        window->float_x = usable.x + border + (available_width - window->float_width) / 2;
        window->float_y = usable.y + border + (available_height - window->float_height) / 2;
    }
    window->float_x = clamp(window->float_x, usable.x + border,
        usable.x + border + available_width - window->float_width);
    window->float_y = clamp(window->float_y, usable.y + border,
        usable.y + border + available_height - window->float_height);
    window->x = window->float_x;
    window->y = window->float_y;
    propose_dimensions(window, window->float_width, window->float_height);
}

static void place_tiled(struct knobwm *state, struct knobwm_window *window, struct tiler *tiler) {
    /* A fullscreen window keeps its tile so nothing reflows around it. */
    window->tile = tiler_next(tiler, split_ratio(window), &window->split);
    struct box frame = box_inset(window->tile, state->config.gaps_in);
    int32_t border = state->config.border_width;
    border = clamp(border, 0, (frame.width - 1) / 2);
    border = clamp(border, 0, (frame.height - 1) / 2);
    window->border_width = border;
    window->x = frame.x + border;
    window->y = frame.y + border;
    inform_tiled(window, true);
    propose_dimensions(window, frame.width - 2 * border, frame.height - 2 * border);
}

static void update_seat_focus(struct knobwm *state, struct river_window_v1 *focus) {
    struct knobwm_seat *seat;
    wl_list_for_each(seat, &state->seats, link) {
        bool layer_focus = layer_owns_focus(seat, focus != NULL);
        seat->window_focus = !layer_focus && focus != NULL;
        /* Leave on-demand focus alone until an explicit window interaction. */
        if (!layer_focus) {
            if (focus != NULL) {
                river_seat_v1_focus_window(seat->seat, focus);
            } else {
                river_seat_v1_clear_focus(seat->seat);
            }
        }
        seat->window_interacted = false;
    }
}

static void window_manager_manage_start(
    void *data,
    struct river_window_manager_v1 *window_manager
) {
    struct knobwm *state = data;
    struct knobwm_output *target = active_output(state);
    struct box usable_area = output_usable_area(target);
    bool usable = usable_area.width > 0 && usable_area.height > 0;

    destroy_removed_seats(state);

    /* Apply input before calculating visibility, layout, and final focus. */
    unsigned int requested_workspace = ipc_take_workspace();
    if (requested_workspace != 0) {
        state->workspace = requested_workspace;
    }
    manage_seat_bindings(state, usable);
    if (state->reload_pending) {
        reload_config(state);
        manage_seat_bindings(state, usable);
    }

    /* Keep at least a pixel of content inside each tile's gaps and borders. */
    int32_t gaps_in = state->config.gaps_in;
    int32_t min_tile = 2 * (gaps_in + state->config.border_width) + 1;
    manage_pointer_ops(state, usable, min_tile);

    struct knobwm_window *focused = usable ? selected_window(state) : NULL;
    state->usable = usable_area;

    /* Decided once, before counting tiles; later toggles are the user's choice. */
    struct knobwm_window *item;
    wl_list_for_each(item, &state->windows, link) {
        if (item->needs_initial_configure && wants_floating(item)) {
            item->floating = true;
            item->awaiting_size = true;
        }
    }

    int count = 0;
    wl_list_for_each(item, &state->layout_windows, layout_link) {
        if (is_workspace_tile(state, item)) {
            count++;
        }
    }

    /*
     * Each tile is later inset by gaps_in, so moving the screen edge by the
     * difference leaves exactly gaps_out there and twice gaps_in between tiles.
     */
    struct box area = box_inset(usable_area, state->config.gaps_out - gaps_in);
    struct tiler tiler = tiler_start(area, count, min_tile);

    wl_list_for_each(item, &state->layout_windows, layout_link) {
        if (item->needs_initial_configure) {
            river_window_v1_set_capabilities(item->window,
                RIVER_WINDOW_V1_CAPABILITIES_FULLSCREEN);
            /* Hidden new windows still need an initial configure; 0x0 lets the client choose. */
            if (!usable || item->workspace != state->workspace || item->awaiting_size) {
                river_window_v1_propose_dimensions(item->window, 0, 0);
            }
            item->needs_initial_configure = false;
        }

        /* knobwm draws the borders, so windows able to skip their own title bars should. */
        if (item->decoration_hint_pending) {
            river_window_v1_use_ssd(item->window);
            item->decoration_hint_pending = false;
        }

        /* Fullscreen gives way to focus elsewhere on its workspace rather than hide it. */
        if (focused != NULL && item != focused && item->workspace == focused->workspace) {
            item->fullscreen = false;
        }
        sync_fullscreen(item, target);

        /* Hide rather than configure invalid sizes when panels consume the output. */
        item->hidden = !usable || item->workspace != state->workspace;
        if (item->hidden) {
            continue;
        }
        if (item->floating) {
            place_floating(state, item);
        } else {
            place_tiled(state, item, &tiler);
        }
    }

    update_seat_focus(state, focused != NULL ? focused->window : NULL);
    publish_status(state);
    river_window_manager_v1_manage_finish(window_manager);
}

/* Adopt the size a window picked for itself and centre it; manage clamps it from then on. */
static void center_floating(struct knobwm *state, struct knobwm_window *window) {
    window->float_width = window->width;
    window->float_height = window->height;
    window->float_x = state->usable.x + (state->usable.width - window->width) / 2;
    window->float_y = state->usable.y + (state->usable.height - window->height) / 2;
    window->x = window->float_x;
    window->y = window->float_y;
    window->awaiting_size = false;
}

static void window_manager_render_start(
    void *data,
    struct river_window_manager_v1 *window_manager
) {
    struct knobwm *state = data;
    struct knobwm_window *item;
    struct knobwm_seat *seat;
    bool selected = false;
    wl_list_for_each(seat, &state->seats, link) {
        selected |= seat->window_focus;
    }

    /* Dimensions arrive just before render_start, so centring here is right from the first frame. */
    wl_list_for_each(item, &state->windows, link) {
        if (item->floating && item->awaiting_size && item->width > 0) {
            center_floating(state, item);
        }
    }

    struct knobwm_window *focused = selected ? selected_window(state) : NULL;
    /* Stack fullscreen over floating over tiles, preserving MRU within each layer. */
    for (int layer = 2; layer >= 0; layer--) {
        wl_list_for_each(item, &state->windows, link) {
            int item_layer = item->fullscreen_output != NULL ? 2 : item->floating ? 1 : 0;
            if (item_layer != layer) {
                continue;
            }
            if (item->hidden) {
                river_window_v1_hide(item->window);
                continue;
            }
            uint32_t color = item == focused ? state->config.focused_color
                : state->config.unfocused_color;
            river_window_v1_show(item->window);
            /* Expand each 8-bit channel to Wayland's full 32-bit color range. */
            river_window_v1_set_borders(item->window, ALL_EDGES, item->border_width,
                ((color >> 16) & 0xffu) * 0x01010101u,
                ((color >> 8) & 0xffu) * 0x01010101u,
                (color & 0xffu) * 0x01010101u,
                UINT32_MAX);
            river_node_v1_set_position(item->node, item->x, item->y);
            /* Placing each successive window below the others keeps the first on top. */
            river_node_v1_place_bottom(item->node);
        }
    }

    river_window_manager_v1_render_finish(window_manager);
}

static void cleanup_objects(struct knobwm *state) {
    struct knobwm_window *window;
    struct knobwm_window *next_window;

    wl_list_for_each_safe(window, next_window, &state->windows, link) {
        wl_list_remove(&window->link);
        wl_list_remove(&window->layout_link);
        wl_proxy_destroy((struct wl_proxy *)window->node);
        wl_proxy_destroy((struct wl_proxy *)window->window);
        free(window);
    }

    struct knobwm_output *output;
    struct knobwm_output *next_output;

    wl_list_for_each_safe(output, next_output, &state->outputs, link) {
        wl_list_remove(&output->link);
        if (output->layer_output != NULL) {
            river_layer_shell_output_v1_destroy(output->layer_output);
        }
        wl_proxy_destroy((struct wl_proxy *)output->output);
        free(output);
    }

    struct knobwm_seat *seat;
    struct knobwm_seat *next_seat;

    wl_list_for_each_safe(seat, next_seat, &state->seats, link) {
        wl_list_remove(&seat->link);
        bindings_destroy(seat->bindings);
        if (seat->layer_seat != NULL) {
            river_layer_shell_seat_v1_destroy(seat->layer_seat);
        }
        wl_proxy_destroy((struct wl_proxy *)seat->seat);
        free(seat);
    }

    if (state->layer_shell != NULL) {
        river_layer_shell_v1_destroy(state->layer_shell);
        state->layer_shell = NULL;
    }
    if (state->xkb_bindings != NULL) {
        river_xkb_bindings_v1_destroy(state->xkb_bindings);
        state->xkb_bindings = NULL;
    }
    if (state->window_manager != NULL) {
        wl_proxy_destroy((struct wl_proxy *)state->window_manager);
        state->window_manager = NULL;
    }
}

/* Window manager listeners */
static void window_manager_unavailable(
    void *data,
    struct river_window_manager_v1 *window_manager
) {
    struct knobwm *state = data;

    fprintf(stderr, "knobwm: River window management is unavailable\n");
    state->exit_status = 1;

    river_window_manager_v1_destroy(window_manager);
    state->window_manager = NULL;
}

static void window_manager_finished(
    void *data,
    struct river_window_manager_v1 *window_manager
) {
    struct knobwm *state = data;

    river_window_manager_v1_destroy(window_manager);
    state->window_manager = NULL;
}

static void window_manager_session_locked(
    void *data,
    struct river_window_manager_v1 *window_manager
) {
    struct knobwm *state = data;
    (void)window_manager;
    state->locked = true;
}

static void window_manager_session_unlocked(
    void *data,
    struct river_window_manager_v1 *window_manager
) {
    struct knobwm *state = data;
    (void)window_manager;
    state->locked = false;
}

/* Output listeners */
static void output_removed(void *data, struct river_output_v1 *output) {
    struct knobwm_output *item = data;

    /* River has already ended fullscreen here; the next manage picks another output. */
    struct knobwm_window *window;
    wl_list_for_each(window, &item->state->windows, link) {
        if (window->fullscreen_output == item) {
            window->fullscreen_output = NULL;
            window->proposed_width = window->proposed_height = 0;
        }
    }

    wl_list_remove(&item->link);
    if (item->layer_output != NULL) {
        river_layer_shell_output_v1_destroy(item->layer_output);
    }
    river_output_v1_destroy(output);
    free(item);
}

static void output_wl_output(void *data, struct river_output_v1 *output, uint32_t name) {
    (void)data; (void)output; (void)name;
}

static void output_position(void *data, struct river_output_v1 *output, int32_t x, int32_t y) {
    struct knobwm_output *item = data;
    (void)output;
    item->x = x;
    item->y = y;
}

static void output_dimensions(
    void *data,
    struct river_output_v1 *output,
    int32_t width,
    int32_t height
) {
    struct knobwm_output *item = data;
    (void)output;
    item->width = width;
    item->height = height;
}

static const struct river_output_v1_listener output_listener = {
    .removed = output_removed,
    .wl_output = output_wl_output,
    .position = output_position,
    .dimensions = output_dimensions,
};

static void window_manager_output(
    void *data,
    struct river_window_manager_v1 *window_manager,
    struct river_output_v1 *output
) {
    struct knobwm *state = data;
    (void)window_manager;

    struct knobwm_output *item = calloc(1, sizeof *item);
    if (item == NULL) {
        fprintf(stderr, "knobwm: failed to allocate output record\n");
        exit(EXIT_FAILURE);
    }

    item->state = state;
    item->output = output;
    wl_list_insert(&state->outputs, &item->link);

    river_output_v1_add_listener(output, &output_listener, item);
    layer_output_init(state, item);
}

/* Seat listeners */
static void seat_removed(void *data, struct river_seat_v1 *seat) {
    struct knobwm_seat *item = data;
    (void)seat;
    item->removed = true;
}

static void seat_wl_seat(void *data, struct river_seat_v1 *seat, uint32_t name) {
    (void)data; (void)seat; (void)name;
}

static void seat_pointer_enter(
    void *data,
    struct river_seat_v1 *seat,
    struct river_window_v1 *window
) {
    (void)seat;
    struct knobwm_seat *item = data;
    item->hovered = river_window_v1_get_user_data(window);
    select_window(item, item->hovered, false);
}

static void seat_pointer_leave(void *data, struct river_seat_v1 *seat) {
    struct knobwm_seat *item = data;
    (void)seat;
    item->hovered = NULL;
}

static void seat_window_interaction(
    void *data,
    struct river_seat_v1 *seat,
    struct river_window_v1 *window
) {
    (void)seat;
    select_window(data, river_window_v1_get_user_data(window), true);
}

static void seat_shell_surface_interaction(
    void *data,
    struct river_seat_v1 *seat,
    struct river_shell_surface_v1 *shell_surface
) {
    (void)data; (void)seat; (void)shell_surface;
}

static void seat_op_delta(void *data, struct river_seat_v1 *seat, int32_t dx, int32_t dy) {
    struct knobwm_seat *item = data;
    (void)seat;
    item->op_dx = dx;
    item->op_dy = dy;
}

static void seat_op_release(void *data, struct river_seat_v1 *seat) {
    struct knobwm_seat *item = data;
    (void)seat;
    item->op_released = true;
}

static void seat_pointer_position(void *data, struct river_seat_v1 *seat, int32_t x, int32_t y) {
    (void)data; (void)seat; (void)x; (void)y;
}

static const struct river_seat_v1_listener seat_listener = {
    .removed = seat_removed,
    .wl_seat = seat_wl_seat,
    .pointer_enter = seat_pointer_enter,
    .pointer_leave = seat_pointer_leave,
    .window_interaction = seat_window_interaction,
    .shell_surface_interaction = seat_shell_surface_interaction,
    .op_delta = seat_op_delta,
    .op_release = seat_op_release,
    .pointer_position = seat_pointer_position,
};

static void window_manager_seat(
    void *data,
    struct river_window_manager_v1 *window_manager,
    struct river_seat_v1 *seat
) {
    struct knobwm *state = data;
    (void)window_manager;

    struct knobwm_seat *item = calloc(1, sizeof *item);
    if (item == NULL) {
        fprintf(stderr, "knobwm: failed to allocate seat record\n");
        exit(EXIT_FAILURE);
    }

    item->seat = seat;
    item->state = state;
    wl_list_insert(&state->seats, &item->link);

    river_seat_v1_add_listener(seat, &seat_listener, item);
    layer_seat_init(state, item);
}

/* Window listeners */
static void window_closed(void *data, struct river_window_v1 *window) {
    struct knobwm_window *item = data;

    struct knobwm_seat *seat;
    wl_list_for_each(seat, &item->state->seats, link) {
        if (seat->hovered == item) {
            seat->hovered = NULL;
        }
        if (seat->op_window == item) {
            seat->op_window = NULL;
        }
        if (seat->op_vertical.owner == item) {
            seat->op_vertical.owner = NULL;
        }
        if (seat->op_horizontal.owner == item) {
            seat->op_horizontal.owner = NULL;
        }
    }

    wl_list_remove(&item->link);
    wl_list_remove(&item->layout_link);
    river_node_v1_destroy(item->node);
    river_window_v1_destroy(window);
    free(item);
}

static void window_title(void *data, struct river_window_v1 *window, const char *title) {
    (void)data; (void)window; (void)title;
}

static void window_app_id(void *data, struct river_window_v1 *window, const char *app_id) {
    (void)data; (void)window; (void)app_id;
}

static void window_dimensions(
    void *data,
    struct river_window_v1 *window,
    int32_t width,
    int32_t height
) {
    struct knobwm_window *item = data;
    (void)window;
    item->width = width;
    item->height = height;
}

static void window_dimensions_hint(
    void *data,
    struct river_window_v1 *window,
    int32_t min_width,
    int32_t min_height,
    int32_t max_width,
    int32_t max_height
) {
    struct knobwm_window *item = data;
    (void)window;
    item->min_width = min_width;
    item->min_height = min_height;
    item->max_width = max_width;
    item->max_height = max_height;
}

static void window_parent(
    void *data,
    struct river_window_v1 *window,
    struct river_window_v1 *parent
) {
    struct knobwm_window *item = data;
    (void)window;
    item->has_parent = parent != NULL;
}

static void window_decoration_hint(void *data, struct river_window_v1 *window, uint32_t hint) {
    struct knobwm_window *item = data;
    (void)window; (void)hint;
    /* River sends this for every new window, so answering it covers all of them. */
    item->decoration_hint_pending = true;
}

static void window_pointer_move_requested(
    void *data, struct river_window_v1 *window, struct river_seat_v1 *seat)
{
    (void)data; (void)window; (void)seat;
}

static void window_pointer_resize_requested(
    void *data, struct river_window_v1 *window, struct river_seat_v1 *seat, uint32_t edges)
{
    (void)data; (void)window; (void)seat; (void)edges;
}

static void window_show_window_menu_requested(
    void *data, struct river_window_v1 *window, int32_t x, int32_t y)
{
    (void)data; (void)window; (void)x; (void)y;
}

static void window_maximize_requested(void *data, struct river_window_v1 *window) {
    (void)data; (void)window;
}

static void window_unmaximize_requested(void *data, struct river_window_v1 *window) {
    (void)data; (void)window;
}

static void window_fullscreen_requested(
    void *data,
    struct river_window_v1 *window,
    struct river_output_v1 *output
) {
    struct knobwm_window *item = data;
    (void)window;
    (void)output; /* Layout uses a single output, so the preference cannot be honoured. */
    item->fullscreen = true;
}

static void window_exit_fullscreen_requested(void *data, struct river_window_v1 *window) {
    struct knobwm_window *item = data;
    (void)window;
    item->fullscreen = false;
}

static void window_minimize_requested(void *data, struct river_window_v1 *window) {
    (void)data; (void)window;
}

static void window_unreliable_pid(void *data, struct river_window_v1 *window, int32_t pid) {
    struct knobwm_window *item = data;
    (void)window;
    /* Unreliable only for sandboxed or proxied clients; fine for terminals. */
    item->pid = pid;
}

static void window_presentation_hint(void *data, struct river_window_v1 *window, uint32_t hint) {
    (void)data; (void)window; (void)hint;
}

static void window_identifier(void *data, struct river_window_v1 *window, const char *identifier) {
    (void)data; (void)window; (void)identifier;
}

static const struct river_window_v1_listener window_listener = {
    .closed = window_closed,
    .dimensions_hint = window_dimensions_hint,
    .dimensions = window_dimensions,
    .app_id = window_app_id,
    .title = window_title,
    .parent = window_parent,
    .decoration_hint = window_decoration_hint,
    .pointer_move_requested = window_pointer_move_requested,
    .pointer_resize_requested = window_pointer_resize_requested,
    .show_window_menu_requested = window_show_window_menu_requested,
    .maximize_requested = window_maximize_requested,
    .unmaximize_requested = window_unmaximize_requested,
    .fullscreen_requested = window_fullscreen_requested,
    .exit_fullscreen_requested = window_exit_fullscreen_requested,
    .minimize_requested = window_minimize_requested,
    .unreliable_pid = window_unreliable_pid,
    .presentation_hint = window_presentation_hint,
    .identifier = window_identifier,
};

static void window_manager_window(
    void *data,
    struct river_window_manager_v1 *window_manager,
    struct river_window_v1 *window
) {
    struct knobwm *state = data;
    (void)window_manager;

    struct knobwm_window *item = calloc(1, sizeof *item);
    if (item == NULL) {
        fprintf(stderr, "knobwm: failed to allocate window record\n");
        exit(EXIT_FAILURE);
    }
    item->state = state;
    item->window = window;
    item->needs_initial_configure = true;
    item->hidden = true;
    item->workspace = state->workspace;

    item->node = river_window_v1_get_node(window);
    if (item->node == NULL) {
        fprintf(stderr, "knobwm: failed to create window render node\n");
        free(item);
        exit(EXIT_FAILURE);
    }

    wl_list_insert(&state->windows, &item->link);
    wl_list_insert(state->layout_windows.prev, &item->layout_link);
    river_window_v1_add_listener(window, &window_listener, item);
}

static const struct river_window_manager_v1_listener window_manager_listener = {
    .unavailable = window_manager_unavailable,
    .finished = window_manager_finished,
    .manage_start = window_manager_manage_start,
    .render_start = window_manager_render_start,
    .session_locked = window_manager_session_locked,
    .session_unlocked = window_manager_session_unlocked,
    .window = window_manager_window,
    .output = window_manager_output,
    .seat = window_manager_seat,
};

static void registry_global(
    void *data,
    struct wl_registry *registry,
    uint32_t name,
    const char *interface,
    uint32_t version
) {
    struct knobwm *state = data;

    if (strcmp(interface, "river_window_manager_v1") == 0) {
        state->window_manager_name = name;
        state->window_manager_version = version;
    } else if (strcmp(interface, "river_xkb_bindings_v1") == 0) {
        /* Version 2 adds stop_repeat. */
        state->xkb_bindings = wl_registry_bind(
            registry, name, &river_xkb_bindings_v1_interface, version < 2 ? version : 2);
    } else if (strcmp(interface, "river_layer_shell_v1") == 0 &&
               state->layer_shell == NULL) {
        state->layer_shell = wl_registry_bind(
            registry, name, &river_layer_shell_v1_interface, 1);
        state->layer_shell_name = name;
        struct knobwm_output *output;
        struct knobwm_seat *seat;
        wl_list_for_each(output, &state->outputs, link) {
            layer_output_init(state, output);
        }
        wl_list_for_each(seat, &state->seats, link) {
            layer_seat_init(state, seat);
        }
    }
}

static void registry_global_remove(
    void *data,
    struct wl_registry *registry,
    uint32_t name
) {
    struct knobwm *state = data;
    (void)registry;

    if (state->layer_shell != NULL && state->layer_shell_name == name) {
        /* Child objects live until their corresponding output/seat is removed. */
        river_layer_shell_v1_destroy(state->layer_shell);
        state->layer_shell = NULL;
        state->layer_shell_name = 0;
    }
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove,
};

/*
 * $XDG_CONFIG_HOME/knobwm/<name>, or ~/.config/knobwm/<name>. NULL when
 * neither variable is set, which the loaders treat as a missing file.
 */
static const char *default_config_path(const char *name, char *path, size_t size) {
    const char *config_home = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    int length;
    if (config_home != NULL && *config_home != '\0') {
        length = snprintf(path, size, "%s/knobwm/%s", config_home, name);
    } else if (home != NULL && *home != '\0') {
        length = snprintf(path, size, "%s/.config/knobwm/%s", home, name);
    } else {
        return NULL;
    }
    return length >= 0 && (size_t)length < size ? path : NULL;
}

/* One socket per Wayland display, so nested sessions don't collide. */
static void start_ipc(void) {
    const char *runtime_dir = getenv("XDG_RUNTIME_DIR");
    const char *display = getenv("WAYLAND_DISPLAY");
    char path[256];
    if (runtime_dir == NULL || display == NULL || strchr(display, '/') != NULL ||
        snprintf(path, sizeof path, "%s/knobwm-%s.sock", runtime_dir, display) >=
            (int)sizeof path) {
        fprintf(stderr, "knobwm: IPC disabled: needs XDG_RUNTIME_DIR and a WAYLAND_DISPLAY name\n");
        return;
    }
    ipc_start(path);
}

/*
 * Like wl_display_dispatch, but also wakes up when a held key is due to
 * repeat or a status bar talks to the IPC socket.
 */
static int dispatch_events(struct knobwm *state, struct wl_display *display) {
    struct pollfd fds[2 + IPC_MAX_FDS] = {
        {.fd = wl_display_get_fd(display), .events = POLLIN},
        {.fd = bindings_repeat_fd(), .events = POLLIN}, /* Ignored by poll if -1. */
    };
    size_t ipc_fds = ipc_poll_fds(&fds[2]);
    while (wl_display_prepare_read(display) != 0) {
        if (wl_display_dispatch_pending(display) == -1) {
            return -1;
        }
    }
    if (wl_display_flush(display) == -1 && errno != EAGAIN) {
        wl_display_cancel_read(display);
        return -1;
    }
    if (poll(fds, 2 + ipc_fds, -1) == -1) {
        wl_display_cancel_read(display);
        return errno == EINTR ? 0 : -1;
    }
    if (fds[0].revents & POLLIN) {
        if (wl_display_read_events(display) == -1) {
            return -1;
        }
    } else {
        wl_display_cancel_read(display);
        if (fds[0].revents & (POLLERR | POLLHUP)) {
            return -1;
        }
    }
    if (wl_display_dispatch_pending(display) == -1) {
        return -1;
    }
    /* Repeats and IPC commands run like key presses, inside a manage sequence. */
    bool repeat_due = (fds[1].revents & POLLIN) && bindings_repeat_due();
    bool command_due = ipc_dispatch(&fds[2], ipc_fds);
    if ((repeat_due || command_due) && state->window_manager != NULL) {
        river_window_manager_v1_manage_dirty(state->window_manager);
    }
    return 0;
}
int main(int argc, char *argv[]) {
    struct knobwm state = {.workspace = 1};

    if (argc > 3) {
        fprintf(stderr, "usage: %s [config-file [bindings-file]]\n", argv[0]);
        return 1;
    }
    /* Files given on the command line must exist; missing default ones mean built-in settings. */
    char config_path[1024], bindings_path[1024];
    state.config_file = argc >= 2 ? argv[1]
        : default_config_path("knobwm.conf", config_path, sizeof config_path);
    state.bindings_file = argc == 3 ? argv[2]
        : default_config_path("knobwm.bindings", bindings_path, sizeof bindings_path);
    state.config_optional = argc == 1;
    state.bindings_optional = argc < 3;
    if (!config_load(&state.config, state.config_file, state.config_optional)) {
        return 1;
    }
    if (!bindings_load(state.bindings_file, state.bindings_optional)) {
        return 1;
    }

    wl_list_init(&state.windows);
    wl_list_init(&state.layout_windows);
    wl_list_init(&state.outputs);
    wl_list_init(&state.seats);

    /* Reap launched child processes automatically without blocking the event loop. */
    if (signal(SIGCHLD, SIG_IGN) == SIG_ERR) {
        perror("knobwm: failed to configure SIGCHLD");
        return 1;
    }

    struct wl_display *display = wl_display_connect(NULL);
    if (display == NULL) {
        fprintf(stderr, "knobwm: failed to connect to Wayland\n");
        return 1;
    }

    struct wl_registry *registry = wl_display_get_registry(display);
    if (registry == NULL) {
        fprintf(stderr, "knobwm: failed to create registry\n");
        wl_display_disconnect(display);
        return 1;
    }

    wl_registry_add_listener(registry, &registry_listener, &state);

    if (wl_display_roundtrip(display) == -1) {
        fprintf(stderr, "knobwm: failed to receive registry events\n");
        cleanup_objects(&state);
        wl_registry_destroy(registry);
        wl_display_disconnect(display);
        return 1;
    }

    if (state.window_manager_version == 0) {
        fprintf(stderr, "knobwm: River window management is not advertised\n");
        state.exit_status = 1;
    } else if (state.xkb_bindings == NULL) {
        fprintf(stderr, "knobwm: River keyboard bindings are unavailable\n");
        state.exit_status = 1;
    } else {
        /* Version 4 adds exit_session. */
        state.window_manager = wl_registry_bind(
            registry,
            state.window_manager_name,
            &river_window_manager_v1_interface,
            state.window_manager_version < 4 ? state.window_manager_version : 4
        );

        if (state.window_manager == NULL) {
            fprintf(stderr, "knobwm: failed to create window-manager proxy\n");
            state.exit_status = 1;
        } else if (river_window_manager_v1_add_listener(
            state.window_manager,
            &window_manager_listener,
            &state
        ) != 0) {
            fprintf(stderr, "knobwm: failed to attach window-manager listener\n");
            state.exit_status = 1;
        }
    }

    if (state.window_manager != NULL && state.exit_status == 0) {
        start_ipc();
    }
    while (state.window_manager != NULL && state.exit_status == 0) {
        if (dispatch_events(&state, display) == -1) {
            /* After exit_session River hangs up on us; that is a clean exit, not a crash. */
            if (state.exiting) {
                break;
            }
            fprintf(stderr, "knobwm: Wayland event dispatch failed\n");
            state.exit_status = 1;
        }
    }

    ipc_stop();
    cleanup_objects(&state);
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return state.exit_status;
}
