#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include <wayland-client.h>

#include "river-window-management-v1-client-protocol.h"
#include "config.h"




struct knobwm_window {
    struct knobwm *state;
    struct river_window_v1 *window;
    struct river_node_v1 *node;
    struct wl_list link;
    struct wl_list layout_link;
    bool needs_initial_configure;
    int32_t x;
    int32_t y;
    int32_t proposed_width;
    int32_t proposed_height;
    int32_t border_width;
};

struct knobwm_output {
    struct river_output_v1 *output;
    struct wl_list link;
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
};

struct knobwm_seat {
    struct river_seat_v1 *seat;
    struct wl_list link;
};

struct knobwm {
    struct knobwm_config config;
    struct river_window_manager_v1 *window_manager;
    uint32_t window_manager_name;
    uint32_t window_manager_version;
  int exit_status;

    struct wl_list windows;
    struct wl_list layout_windows;
    struct wl_list outputs;
    struct wl_list seats;
};

static void window_manager_manage_start(
    void *data,
    struct river_window_manager_v1 *window_manager
) {
    struct knobwm *state = data;
    struct knobwm_window *item;
    struct knobwm_seat *seat;
    struct river_window_v1 *focus = NULL;
    struct knobwm_output *output;
    struct knobwm_output *target = NULL;

    puts("knobwm: manage_start");

    wl_list_for_each(output, &state->outputs, link) {
        if (output->width > 0 && output->height > 0) {
            target = output;
            break;
        }
    }

    wl_list_for_each(item, &state->windows, link) {
        focus = item->window;
        break;
    }

    int count = wl_list_length(&state->layout_windows);
    int index = 0;
    int32_t offset = 0;

    wl_list_for_each(item, &state->layout_windows, layout_link) {
        if (item->needs_initial_configure) {
            river_window_v1_set_capabilities(item->window, 0);
            item->needs_initial_configure = false;
        }

        if (target != NULL) {
            int32_t width = target->width;
            /* Fall back to overlapping windows if columns would be narrower than 1. */
            if (count <= target->width) {
                width = target->width / count;
                if (index < target->width % count) {
                    width++;
                }
            }

            int32_t border = state->config.border_width;
            if (border > (width - 1) / 2) {
                border = (width - 1) / 2;
            }
            if (border > (target->height - 1) / 2) {
                border = (target->height - 1) / 2;
            }
            item->border_width = border;
            item->x = target->x + offset + border;
            item->y = target->y + border;
            int32_t content_width = width - 2 * border;
            int32_t content_height = target->height - 2 * border;

            /* Compare proposals, not client-selected sizes, to avoid resize loops. */
            if (item->proposed_width != content_width ||
                item->proposed_height != content_height) {
                river_window_v1_propose_dimensions(
                    item->window, content_width, content_height);
                printf("knobwm: proposed size=%dx%d at x=%d y=%d\n",
                    content_width, content_height, item->x, item->y);
                item->proposed_width = content_width;
                item->proposed_height = content_height;
            }

            if (count <= target->width) {
                offset += width;
            }
        }
        index++;
    }

    wl_list_for_each(seat, &state->seats, link) {
        if (focus != NULL) {
            river_seat_v1_focus_window(seat->seat, focus);
        } else {
            river_seat_v1_clear_focus(seat->seat);
        }
    }

    river_window_manager_v1_manage_finish(window_manager);
}

static void window_manager_render_start(
    void *data,
    struct river_window_manager_v1 *window_manager
) {
    struct knobwm *state = data;
    struct knobwm_window *item;
    bool selected = true;

    puts("knobwm: render_start");

    wl_list_for_each(item, &state->windows, link) {
        uint32_t color = selected ? state->config.focused_color
                                  : state->config.unfocused_color;
        selected = false;
        /* Expand each 8-bit channel to Wayland's full 32-bit color range. */
        river_window_v1_set_borders(item->window,
            RIVER_WINDOW_V1_EDGES_TOP | RIVER_WINDOW_V1_EDGES_BOTTOM |
            RIVER_WINDOW_V1_EDGES_LEFT | RIVER_WINDOW_V1_EDGES_RIGHT,
            item->border_width,
            ((color >> 16) & 0xffu) * 0x01010101u,
            ((color >> 8) & 0xffu) * 0x01010101u,
            (color & 0xffu) * 0x01010101u,
            UINT32_MAX);
        river_node_v1_set_position(item->node, item->x, item->y);
        /* Placing each successive window below the others keeps the first on top. */
        river_node_v1_place_bottom(item->node);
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
        wl_proxy_destroy((struct wl_proxy *)output->output);
        free(output);
    }

    struct knobwm_seat *seat;
    struct knobwm_seat *next_seat;

    wl_list_for_each_safe(seat, next_seat, &state->seats, link) {
        wl_list_remove(&seat->link);
        wl_proxy_destroy((struct wl_proxy *)seat->seat);
        free(seat);
    }

    if (state->window_manager != NULL) {
        wl_proxy_destroy((struct wl_proxy *)state->window_manager);
        state->window_manager = NULL;
    }
}

// Window manager listeners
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

    puts("knobwm: River finished with the window manager");

    river_window_manager_v1_destroy(window_manager);
    state->window_manager = NULL;
}
// Session locking
static void window_manager_session_locked(
    void *data,
    struct river_window_manager_v1 *window_manager
) {
    (void)data;
    (void)window_manager;

    puts("knobwm: session locked");
}

static void window_manager_session_unlocked(
    void *data,
    struct river_window_manager_v1 *window_manager
) {
    (void)data;
    (void)window_manager;

    puts("knobwm: session unlocked");
}

// Output Callbacks
static void output_removed(
    void *data,
    struct river_output_v1 *output
) {
    struct knobwm_output *item = data;

    puts("knobwm: output removed");

    wl_list_remove(&item->link);
    river_output_v1_destroy(output);
    free(item);
}

static void output_wl_output(
    void *data,
    struct river_output_v1 *output,
    uint32_t name
) {
    (void)data;
    (void)output;

    printf("knobwm: output corresponds to wl_output id=%u\n", name);
}

static void output_position(
    void *data,
    struct river_output_v1 *output,
    int32_t x,
    int32_t y
) {
    struct knobwm_output *item = data;
    (void)output;

    item->x = x;
    item->y = y;

    printf("knobwm: output position x=%d y=%d\n", x, y);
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

    printf("knobwm: output dimensions width=%d height=%d\n",
        width, height);
}

static const struct river_output_v1_listener output_listener = {
    .removed = output_removed,
    .wl_output = output_wl_output,
    .position = output_position,
    .dimensions = output_dimensions,
};

// Output object handler
static void window_manager_output(
    void *data,
    struct river_window_manager_v1 *window_manager,
    struct river_output_v1 *output
) {
    struct knobwm *state = data;
    (void)window_manager;

    struct knobwm_output *item = malloc(sizeof *item);
    if (item == NULL) {
        fprintf(stderr, "knobwm: failed to allocate output record\n");
        exit(EXIT_FAILURE);
    }

    item->output = output;
    item->x = 0;
    item->y = 0;
    item->width = 0;
    item->height = 0;
    wl_list_insert(&state->outputs, &item->link);

    puts("knobwm: new output");
    river_output_v1_add_listener(output, &output_listener, item);
}

// Seat listeners
static void seat_removed(
    void *data,
    struct river_seat_v1 *seat
) {
    struct knobwm_seat *item = data;

    puts("knobwm: seat removed");

    wl_list_remove(&item->link);
    river_seat_v1_destroy(seat);
    free(item);
}

static void seat_wl_seat(
    void *data,
    struct river_seat_v1 *seat,
    uint32_t name
) {
    (void)data;
    (void)seat;

    printf("knobwm: seat corresponds to wl_seat id=%u\n", name);
}

static void seat_pointer_enter(
    void *data,
    struct river_seat_v1 *seat,
    struct river_window_v1 *window
) {
    (void)data;
    (void)seat;
    (void)window;

    puts("knobwm: pointer entered a window");
}

static void seat_pointer_leave(void *data, struct river_seat_v1 *seat) {
    (void)data;
    (void)seat;

    puts("knobwm: pointer left a window");
}

static void seat_window_interaction(
    void *data,
    struct river_seat_v1 *seat,
    struct river_window_v1 *window
) {
    (void)data;
    (void)seat;

    struct knobwm_window *item = river_window_v1_get_user_data(window);
    struct knobwm *state = item->state;

    wl_list_remove(&item->link);
    wl_list_insert(&state->windows, &item->link);

    puts("knobwm: selected interacted window");
}

static void seat_shell_surface_interaction(
    void *data,
    struct river_seat_v1 *seat,
    struct river_shell_surface_v1 *shell_surface
) {
    (void)data;
    (void)seat;
    (void)shell_surface;

    puts("knobwm: shell surface interaction");
}

static void seat_op_delta(
    void *data,
    struct river_seat_v1 *seat,
    int32_t dx,
    int32_t dy
) {
    (void)data;
    (void)seat;

    printf("knobwm: pointer operation dx=%d dy=%d\n", dx, dy);
}

static void seat_op_release(void *data, struct river_seat_v1 *seat) {
    (void)data;
    (void)seat;

    puts("knobwm: pointer operation input released");
}

static void seat_pointer_position(
    void *data,
    struct river_seat_v1 *seat,
    int32_t x,
    int32_t y
) {
    (void)data;
    (void)seat;

    printf("knobwm: pointer position x=%d y=%d\n", x, y);
}

// Listener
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

    struct knobwm_seat *item = malloc(sizeof *item);
    if (item == NULL) {
        fprintf(stderr, "knobwm: failed to allocate seat record\n");
        exit(EXIT_FAILURE);
    }

    item->seat = seat;
    wl_list_insert(&state->seats, &item->link);

    puts("knobwm: new seat");
    river_seat_v1_add_listener(seat, &seat_listener, item);
}

static void window_closed(
    void *data,
    struct river_window_v1 *window
) {
    struct knobwm_window *item = data;

    puts("knobwm: window closed");

    wl_list_remove(&item->link);
    wl_list_remove(&item->layout_link);
    river_node_v1_destroy(item->node);
    river_window_v1_destroy(window);
    free(item);
}

static void window_title(
    void *data,
    struct river_window_v1 *window,
    const char *title
) {
    (void)data;
    (void)window;

    if (title != NULL) {
        printf("knobwm: window title=%s\n", title);
    } else {
        puts("knobwm: window has no title");
    }
}

static void window_app_id(
    void *data,
    struct river_window_v1 *window,
    const char *app_id
) {
    (void)data;
    (void)window;

    if (app_id != NULL) {
        printf("knobwm: window app_id=%s\n", app_id);
    } else {
        puts("knobwm: window has no application ID");
    }
}

static void window_dimensions(
    void *data,
    struct river_window_v1 *window,
    int32_t width,
    int32_t height
) {
    (void)data;
    (void)window;

    printf("knobwm: window dimensions width=%d height=%d\n",
        width, height);
}

static void window_dimensions_hint(
    void *data,
    struct river_window_v1 *window,
    int32_t min_width,
    int32_t min_height,
    int32_t max_width,
    int32_t max_height
) {
    (void)data;
    (void)window;

    printf("knobwm: size hints min=%dx%d max=%dx%d\n",
        min_width, min_height, max_width, max_height);
}

static void window_parent(
    void *data,
    struct river_window_v1 *window,
    struct river_window_v1 *parent
) {
    (void)data;
    (void)window;

    if (parent != NULL) {
        puts("knobwm: window has a parent");
    } else {
        puts("knobwm: window has no parent");
    }
}

static void window_decoration_hint(
    void *data,
    struct river_window_v1 *window,
    uint32_t hint
) {
    (void)data;
    (void)window;

    printf("knobwm: decoration hint=%u\n", hint);
}

static void window_pointer_move_requested(
    void *data,
    struct river_window_v1 *window,
    struct river_seat_v1 *seat
) {
    (void)data;
    (void)window;
    (void)seat;

    puts("knobwm: window requested a pointer move");
}

static void window_pointer_resize_requested(
    void *data,
    struct river_window_v1 *window,
    struct river_seat_v1 *seat,
    uint32_t edges
) {
    (void)data;
    (void)window;
    (void)seat;

    printf("knobwm: window requested a pointer resize, edges=%u\n",
        edges);
}

static void window_show_window_menu_requested(
    void *data,
    struct river_window_v1 *window,
    int32_t x,
    int32_t y
) {
    (void)data;
    (void)window;

    printf("knobwm: window menu requested at x=%d y=%d\n", x, y);
}

static void window_maximize_requested(
    void *data,
    struct river_window_v1 *window
) {
    (void)data;
    (void)window;

    puts("knobwm: maximize requested");
}

static void window_unmaximize_requested(
    void *data,
    struct river_window_v1 *window
) {
    (void)data;
    (void)window;

    puts("knobwm: unmaximize requested");
}

static void window_fullscreen_requested(
    void *data,
    struct river_window_v1 *window,
    struct river_output_v1 *output
) {
    (void)data;
    (void)window;

    if (output != NULL) {
        puts("knobwm: fullscreen requested on a preferred output");
    } else {
        puts("knobwm: fullscreen requested without an output preference");
    }
}

static void window_exit_fullscreen_requested(
    void *data,
    struct river_window_v1 *window
) {
    (void)data;
    (void)window;

    puts("knobwm: exit fullscreen requested");
}

static void window_minimize_requested(
    void *data,
    struct river_window_v1 *window
) {
    (void)data;
    (void)window;

    puts("knobwm: minimize requested");
}

static void window_unreliable_pid(
    void *data,
    struct river_window_v1 *window,
    int32_t pid
) {
    (void)data;
    (void)window;

    printf("knobwm: unreliable window PID=%d\n", pid);
}

static void window_presentation_hint(
    void *data,
    struct river_window_v1 *window,
    uint32_t hint
) {
    (void)data;
    (void)window;

    printf("knobwm: window presentation hint=%u\n", hint);
}

static void window_identifier(
    void *data,
    struct river_window_v1 *window,
    const char *identifier
) {
    (void)data;
    (void)window;

    printf("knobwm: window identifier=%s\n", identifier);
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

    struct knobwm_window *item = malloc(sizeof *item);
    if (item == NULL) {
        fprintf(stderr, "knobwm: failed to allocate window record\n");
        exit(EXIT_FAILURE);
    }
    item->state = state;
    item->window = window;
    item->needs_initial_configure = true;

    item->node = river_window_v1_get_node(window);
    if (item->node == NULL) {
        fprintf(stderr, "knobwm: failed to create window render node\n");
        free(item);
        exit(EXIT_FAILURE);
    }

    item->x = 0;
    item->y = 0;
    item->proposed_width = 0;
    item->proposed_height = 0;
    item->border_width = 0;

    wl_list_insert(&state->windows, &item->link);

    puts("knobwm: new window");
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
    (void)registry;

    printf("id=%u interface=%s version=%u\n",
        name, interface, version);

    if (strcmp(interface, "river_window_manager_v1") == 0) {
        state->window_manager_name = name;
        state->window_manager_version = version;

        puts("knobwm: found River's window-management interface");
    }
}

static void registry_global_remove(
    void *data,
    struct wl_registry *registry,
    uint32_t name
) {
    (void)data;
    (void)registry;

    printf("removed interface id=%u\n", name);
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove,
};



int main(int argc, char *argv[]) {
  struct knobwm state = {0};

  if (argc > 2) {
      fprintf(stderr, "usage: %s [config-file]\n", argv[0]);
      return 1;
  }
  if (!config_load(&state.config, argc == 2 ? argv[1] : "knobwm.conf", argc == 1)) {
      return 1;
  }

  wl_list_init(&state.windows);
  wl_list_init(&state.layout_windows);
  wl_list_init(&state.outputs);
  wl_list_init(&state.seats);

	struct wl_display *display = wl_display_connect(NULL);
	if (display == NULL) {
		fprintf(stderr, "knobwm: failed to connect to Wayland\n");
		return 1;
	}

	puts("knobwm: connected to Wayland");

  struct wl_registry *registry = wl_display_get_registry(display);
  if (registry == NULL) {
    fprintf(stderr, "knobwm: failed to create registry\n");
    wl_display_disconnect(display);
    return 1;
}

  puts("knobwm: created registry proxy");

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
    } else {
        state.window_manager = wl_registry_bind(
            registry,
            state.window_manager_name,
            &river_window_manager_v1_interface,
            1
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

    while (state.window_manager != NULL && state.exit_status == 0) {
        if (wl_display_dispatch(display) == -1) {
            fprintf(stderr, "knobwm: Wayland event dispatch failed\n");
            state.exit_status = 1;
        }
    }

    cleanup_objects(&state);
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return state.exit_status;
}
