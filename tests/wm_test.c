#define main knobwm_main
#include "../src/knobwm.c"
#undef main

#include <assert.h>
#include <unistd.h>

int main(void) {
    struct knobwm state = {.workspace = 1};
    struct knobwm_seat seat = {.state = &state, .window_focus = true};
    struct knobwm_window windows[4] = {
        {.workspace = 2}, {.workspace = 1},
        {.workspace = 2}, {.workspace = 1},
    };
    wl_list_init(&state.windows);
    wl_list_init(&state.layout_windows);
    wl_list_init(&state.outputs);
    wl_list_init(&state.seats);
    wl_list_insert(&state.seats, &seat.link);
    assert(selected_window(&state) == NULL);
    for (size_t i = 0; i < 4; i++) {
        windows[i].state = &state;
        wl_list_insert(state.windows.prev, &windows[i].link);
        wl_list_insert(state.layout_windows.prev, &windows[i].layout_link);
    }

    /* Directional focus skips other workspaces and floating windows. */
    windows[1].tile = (struct box){0, 0, 500, 800};
    windows[3].tile = (struct box){500, 0, 500, 800};
    windows[0].tile = (struct box){1000, 0, 500, 800}; /* Workspace 2. */
    assert(neighbour(&state, &windows[1], DIRECTION_RIGHT) == &windows[3]);
    assert(neighbour(&state, &windows[3], DIRECTION_RIGHT) == NULL);
    assert(neighbour(&state, &windows[3], DIRECTION_LEFT) == &windows[1]);
    assert(neighbour(&state, &windows[1], DIRECTION_LEFT) == NULL);
    assert(neighbour(&state, &windows[1], DIRECTION_DOWN) == NULL);
    assert(neighbour(&state, NULL, DIRECTION_LEFT) == &windows[1]); /* Most recent tile. */
    windows[1].floating = true;
    assert(neighbour(&state, &windows[1], DIRECTION_LEFT) == &windows[3]);
    assert(neighbour(&state, &windows[3], DIRECTION_LEFT) == NULL);
    windows[1].floating = false;

    assert(selected_window(&state) == &windows[1]);
    wm_action(&seat, WM_FOCUS_LEFT); /* Already leftmost. */
    assert(selected_window(&state) == &windows[1] && !seat.window_interacted);
    wm_action(&seat, WM_FOCUS_RIGHT);
    assert(selected_window(&state) == &windows[3] && seat.window_interacted);
    assert(windows[3].layout_link.prev == &windows[2].layout_link); /* Tiles stay put. */
    wm_action(&seat, WM_FOCUS_LEFT);
    assert(selected_window(&state) == &windows[1]);
    seat.window_interacted = false;

    wm_action(&seat, WM_TOGGLE_FULLSCREEN);
    assert(windows[1].fullscreen);
    wm_action(&seat, WM_TOGGLE_FULLSCREEN);
    assert(!windows[1].fullscreen);
    seat.window_focus = false; /* A focused panel keeps the window as it is. */
    wm_action(&seat, WM_TOGGLE_FULLSCREEN);
    assert(!windows[1].fullscreen);
    seat.window_focus = true;
    window_fullscreen_requested(&windows[3], NULL, NULL);
    assert(windows[3].fullscreen);
    window_exit_fullscreen_requested(&windows[3], NULL);
    assert(!windows[3].fullscreen);

    /* Hover selects visible apps without moving tiles or stealing panel focus. */
    select_window(&seat, &windows[3], false);
    assert(selected_window(&state) == &windows[3] && seat.window_interacted);
    assert(windows[3].layout_link.prev == &windows[2].layout_link);
    seat.window_interacted = false;
    select_window(&seat, &windows[0], false);
    assert(selected_window(&state) == &windows[3] && !seat.window_interacted);
    windows[1].hidden = true;
    select_window(&seat, &windows[1], false);

    assert(selected_window(&state) == &windows[3] && !seat.window_interacted);
    windows[1].hidden = false;
    seat.layer_focus = LAYER_FOCUS_EXCLUSIVE;
    select_window(&seat, &windows[1], false);
    select_window(&seat, &windows[1], true);
    assert(selected_window(&state) == &windows[3] && !seat.window_interacted);
    seat.layer_focus = LAYER_FOCUS_NON_EXCLUSIVE;
    select_window(&seat, &windows[1], false);
    assert(selected_window(&state) == &windows[3] && !seat.window_interacted);
    select_window(&seat, &windows[1], true);
    assert(selected_window(&state) == &windows[1] && seat.window_interacted);
    seat.layer_focus = LAYER_FOCUS_NONE;
    seat.window_interacted = false;
    select_window(&seat, &windows[3], false);
    seat_pointer_leave(&seat, NULL);
    assert(selected_window(&state) == &windows[3]);
    select_window(&seat, &windows[1], false);

    /* Toggling preserves tile order and remembers the client-selected float size. */
    floating_action(&seat, FLOAT_TOGGLE);
    assert(windows[1].floating);
    assert(windows[1].layout_link.prev == &windows[0].layout_link);
    windows[1].width = 640;
    windows[1].height = 480;
    floating_action(&seat, FLOAT_TOGGLE);
    assert(!windows[1].floating);
    assert(windows[1].float_width == 640 && windows[1].float_height == 480);
    seat.window_focus = false;
    floating_action(&seat, FLOAT_TOGGLE);
    assert(!windows[1].floating);
    seat.window_focus = true;
    seat.layer_focus = LAYER_FOCUS_EXCLUSIVE;
    floating_action(&seat, FLOAT_TOGGLE);
    assert(!windows[1].floating);
    seat.layer_focus = LAYER_FOCUS_NONE;
    floating_action(&seat, FLOAT_MOVE); /* No hovered window. */
    seat.hovered = &windows[1];
    floating_action(&seat, FLOAT_MOVE); /* Tiles cannot be moved. */
    assert(seat.op == FLOAT_NONE);
    floating_action(&seat, FLOAT_RESIZE); /* The only tile here has no edge to drag. */
    assert(seat.op == FLOAT_NONE);
    seat.hovered = NULL;

    seat.op = FLOAT_MOVE;
    select_window(&seat, &windows[3], false);
    assert(selected_window(&state) == &windows[1]); /* Drag keeps its selection. */
    seat_op_delta(&seat, NULL, -90, 120);
    seat_op_release(&seat, NULL);
    assert(seat.op_dx == -90 && seat.op_dy == 120 && seat.op_released);
    seat.op = FLOAT_NONE;
    seat.op_released = false;
    assert(clamp(INT64_MAX, 1, 640) == 640);
    assert(clamp(INT64_MIN, 1, 640) == 1);

    /* Focus is filtered MRU, independent of tile order. */
    assert(selected_window(&state) == &windows[1]);
    wl_list_remove(&windows[3].link);
    wl_list_insert(&state.windows, &windows[3].link);
    assert(selected_window(&state) == &windows[3]);
    workspace_action(&seat, 2, false);
    assert(state.workspace == 2 && selected_window(&state) == &windows[0]);
    workspace_action(&seat, 9, false);
    assert(state.workspace == 9 && selected_window(&state) == NULL);
    workspace_action(&seat, 2, true); /* Empty workspace, even with window_focus. */
    assert(state.workspace == 9 && selected_window(&state) == NULL);
    workspace_action(&seat, 1, false);
    assert(selected_window(&state) == &windows[3]);
    wl_list_remove(&windows[1].link);
    wl_list_insert(&state.windows, &windows[1].link);
    assert(selected_window(&state) == &windows[1]);

    /* Same/invalid workspace actions must not reorder either list. */
    const unsigned int noops[] = {1, 0, 10, UINT32_MAX};
    for (size_t i = 0; i < sizeof noops / sizeof noops[0]; i++) {
        workspace_action(&seat, noops[i], false);
        workspace_action(&seat, noops[i], true);
        assert(state.workspace == 1);
        assert(selected_window(&state) == &windows[1]);
        assert(windows[1].link.next == &windows[3].link);
        assert(windows[3].link.next == &windows[0].link);
        assert(windows[0].link.next == &windows[2].link);
        assert(windows[2].link.next == &state.windows);
        for (size_t j = 0; j < 4; j++) {
            assert(windows[j].workspace == (j % 2 ? 1u : 2u));
            assert(windows[j].layout_link.prev == (j == 0 ?
                &state.layout_windows : &windows[j - 1].layout_link));
            assert(windows[j].layout_link.next == (j == 3 ?
                &state.layout_windows : &windows[j + 1].layout_link));
        }
    }

    /* A panel owning focus must not move the selected application. */
    seat.window_focus = false;
    layer_focus_exclusive(&seat, NULL);
    assert(seat.layer_focus == LAYER_FOCUS_EXCLUSIVE);
    workspace_action(&seat, 2, true);
    layer_focus_non_exclusive(&seat, NULL);
    assert(seat.layer_focus == LAYER_FOCUS_NON_EXCLUSIVE);
    workspace_action(&seat, 2, true);
    layer_focus_none(&seat, NULL);
    assert(seat.layer_focus == LAYER_FOCUS_NONE);
    workspace_action(&seat, 2, true); /* No application focus, without a panel. */
    assert(state.workspace == 1 && windows[1].workspace == 1);
    assert(selected_window(&state) == &windows[1]);
    assert(windows[1].layout_link.prev == &windows[0].layout_link);
    assert(windows[1].layout_link.next == &windows[2].layout_link);
    workspace_action(&seat, 9, false); /* Switching is allowed without focus. */
    assert(state.workspace == 9);
    workspace_action(&seat, 1, false);

    seat.window_focus = true;
    workspace_action(&seat, 2, true);
    assert(state.workspace == 1 && windows[1].workspace == 2);
    assert(selected_window(&state) == &windows[3]); /* Move does not follow. */
    assert(state.windows.next == &windows[1].link); /* Preserve MRU. */
    assert(state.layout_windows.next == &windows[0].layout_link);
    assert(windows[0].layout_link.next == &windows[2].layout_link);
    assert(windows[2].layout_link.next == &windows[3].layout_link);
    assert(windows[3].layout_link.next == &windows[1].layout_link);
    assert(state.layout_windows.prev == &windows[1].layout_link);
    assert(windows[1].layout_link.next == &state.layout_windows);
    workspace_action(&seat, 2, false);
    assert(selected_window(&state) == &windows[1]);

    /* Simulate closed-window unlinking, without protocol destruction/free. */
    wl_list_remove(&windows[1].link);
    wl_list_remove(&windows[1].layout_link);
    assert(selected_window(&state) == &windows[0]);
    wl_list_remove(&windows[0].link);
    wl_list_remove(&windows[0].layout_link);
    assert(selected_window(&state) == &windows[2]);
    wl_list_remove(&windows[2].link);
    wl_list_remove(&windows[2].layout_link);
    assert(selected_window(&state) == NULL); /* Never fall back across workspaces. */
    workspace_action(&seat, 1, false);
    assert(selected_window(&state) == &windows[3]);
    wl_list_remove(&windows[3].link);
    wl_list_remove(&windows[3].layout_link);
    assert(selected_window(&state) == NULL);
    assert(wl_list_empty(&state.windows) && wl_list_empty(&state.layout_windows));

    struct knobwm_output output = {.x = -1920, .y = 100, .width = 1920, .height = 1080};
    assert(!output.has_non_exclusive_area);
    layer_output_area(&output, NULL, -1910, 130, 1900, 1050);
    assert(output.has_non_exclusive_area);
    assert(output.usable_x == -1910 && output.usable_y == 130);
    assert(output.usable_width == 1900 && output.usable_height == 1050);
    assert(output.x == -1920 && output.y == 100);
    assert(output.width == 1920 && output.height == 1080);
    layer_output_area(&output, NULL, 20, -40, 0, 0);
    assert(output.has_non_exclusive_area);
    assert(output.usable_x == 20 && output.usable_y == -40);
    assert(output.usable_width == 0 && output.usable_height == 0);

    /* Dialogs and fixed-size windows float; resizable top-level windows tile. */
    struct knobwm_window plain = {0};
    assert(!wants_floating(&plain));
    window_parent(&plain, NULL, (struct river_window_v1 *)&plain);
    assert(plain.has_parent && wants_floating(&plain));
    window_parent(&plain, NULL, NULL);
    assert(!plain.has_parent && !wants_floating(&plain));
    window_dimensions_hint(&plain, NULL, 300, 200, 300, 200);
    assert(wants_floating(&plain));
    window_dimensions_hint(&plain, NULL, 300, 200, 0, 0); /* No maximum. */
    assert(!wants_floating(&plain));
    window_dimensions_hint(&plain, NULL, 300, 200, 300, 400); /* Only the width is fixed. */
    assert(!wants_floating(&plain));
    window_dimensions_hint(&plain, NULL, 0, 0, 0, 0);
    assert(!wants_floating(&plain));

    /* A window that picked its own size is centred in the usable area. */
    state.usable = (struct box){0, 30, 1280, 690};
    struct knobwm_window dialog = {.floating = true, .awaiting_size = true,
        .width = 400, .height = 300};
    center_floating(&state, &dialog);
    assert(!dialog.awaiting_size);
    assert(dialog.float_width == 400 && dialog.float_height == 300);
    assert(dialog.x == 440 && dialog.y == 225);
    assert(dialog.float_x == dialog.x && dialog.float_y == dialog.y);

    /*
     * Resizing a tile drags the cuts along its edges: in the spiral
     * left | top / right, the top tile's vertical edge is the left tile's cut
     * and its horizontal edge is its own.
     */
    struct knobwm_window left = {.workspace = 1, .split = {true, 1000}};
    struct knobwm_window top = {.workspace = 1, .split = {false, 800}};
    struct knobwm_window right = {.workspace = 1};
    struct knobwm_window floater = {.workspace = 1, .floating = true, .split = {false, 99}};
    struct knobwm_window *spiral[] = {&left, &floater, &top, &right};
    for (size_t i = 0; i < 4; i++) {
        wl_list_insert(state.layout_windows.prev, &spiral[i]->layout_link);
    }
    assert(previous_tile(&state, &top) == &left); /* Floating windows are skipped. */
    assert(previous_tile(&state, &left) == NULL);
    assert(grab_tile_edges(&seat, &top));
    assert(seat.op_vertical.owner == &left && seat.op_vertical.size == 1000);
    assert(seat.op_vertical.start_ratio == 0.5);
    assert(seat.op_horizontal.owner == &top && seat.op_horizontal.size == 800);
    drag_edge(&seat.op_vertical, -100, 10);
    drag_edge(&seat.op_horizontal, 80, 10);
    assert(left.split_ratio == 0.4 && top.split_ratio == 0.6);
    assert(grab_tile_edges(&seat, &right)); /* Only the top tile's cut borders it. */
    assert(seat.op_vertical.owner == NULL);
    assert(seat.op_horizontal.owner == &top && seat.op_horizontal.start_ratio == 0.6);
    assert(grab_tile_edges(&seat, &left)); /* Its own cut; nothing above or below. */
    assert(seat.op_vertical.owner == &left && seat.op_horizontal.owner == NULL);
    right.split_ratio = 0;
    assert(split_ratio(&right) == 0.5); /* New windows split evenly. */
    for (size_t i = 0; i < 4; i++) {
        wl_list_remove(&spiral[i]->layout_link);
    }
    wl_list_insert(&state.layout_windows, &right.layout_link);
    assert(!grab_tile_edges(&seat, &right)); /* A lone tile has nothing to resize. */
    wl_list_remove(&right.layout_link);
    seat.op_vertical = seat.op_horizontal = (struct tile_edge){0};

    /* Launched programs learn the focused window's process from the environment. */
    struct knobwm_window terminal = {0};
    window_unreliable_pid(&terminal, NULL, 4242);
    assert(terminal.pid == 4242);
    export_focused_pid(&terminal);
    assert(strcmp(getenv("KNOBWM_FOCUSED_PID"), "4242") == 0);
    export_focused_pid(NULL); /* Nothing focused, e.g. a panel has focus. */
    assert(getenv("KNOBWM_FOCUSED_PID") == NULL);
    export_focused_pid(&terminal);
    terminal.pid = 0; /* River never sent a PID. */
    export_focused_pid(&terminal);
    assert(getenv("KNOBWM_FOCUSED_PID") == NULL);

    /* Config files default to $XDG_CONFIG_HOME/knobwm, then ~/.config/knobwm. */
    char path[64];
    setenv("XDG_CONFIG_HOME", "/cfg", 1);
    setenv("HOME", "/home/me", 1);
    assert(strcmp(default_config_path("knobwm.conf", path, sizeof path),
        "/cfg/knobwm/knobwm.conf") == 0);
    setenv("XDG_CONFIG_HOME", "", 1);
    assert(strcmp(default_config_path("knobwm.bindings", path, sizeof path),
        "/home/me/.config/knobwm/knobwm.bindings") == 0);
    unsetenv("XDG_CONFIG_HOME");
    assert(strcmp(default_config_path("knobwm.conf", path, sizeof path),
        "/home/me/.config/knobwm/knobwm.conf") == 0);
    assert(default_config_path("knobwm.conf", path, 8) == NULL); /* Too long to fit. */
    unsetenv("HOME");
    assert(default_config_path("knobwm.conf", path, sizeof path) == NULL);

    /* Reload re-reads config and bindings; invalid edits keep the active ones. */
    char config_file[] = "build/wm-test-config-XXXXXX";
    char bindings_file[] = "build/wm-test-bindings-XXXXXX";
    int config_fd = mkstemp(config_file);
    int bindings_fd = mkstemp(bindings_file);
    assert(config_fd != -1 && bindings_fd != -1);
    assert(close(config_fd) == 0 && close(bindings_fd) == 0);
    FILE *file = fopen(config_file, "w");
    assert(file != NULL && fputs("border_width = 6\ngaps_in = 8\n", file) >= 0);
    assert(fclose(file) == 0);
    file = fopen(bindings_file, "w");
    assert(file != NULL && fputs("reload = Super+Shift+r\n", file) >= 0);
    assert(fclose(file) == 0);
    state.config_file = config_file;
    state.bindings_file = bindings_file;
    assert(!state.reload_pending);
    wm_action(&seat, WM_RELOAD);
    assert(state.reload_pending);
    reload_config(&state);
    assert(!state.reload_pending);
    assert(state.config.border_width == 6 && state.config.gaps_in == 8);
    file = fopen(config_file, "w");
    assert(file != NULL && fputs("border_width = 999\n", file) >= 0);
    assert(fclose(file) == 0);
    reload_config(&state);
    assert(state.config.border_width == 6);
    assert(unlink(config_file) == 0 && unlink(bindings_file) == 0);

    puts("wm tests passed");
    return 0;
}
