#ifndef KNOBWM_BINDINGS_H
#define KNOBWM_BINDINGS_H

#include <stdbool.h>

struct river_xkb_bindings_v1;
struct river_seat_v1;
struct knobwm_bindings;

enum floating_action {
    FLOAT_NONE,
    FLOAT_TOGGLE,
    FLOAT_MOVE,
    FLOAT_RESIZE,
};

enum wm_action {
    WM_NONE,
    WM_CLOSE,
    WM_TOGGLE_FULLSCREEN,
    WM_FOCUS_LEFT,
    WM_FOCUS_RIGHT,
    WM_FOCUS_UP,
    WM_FOCUS_DOWN,
    WM_RELOAD,
    WM_EXIT,
};

/* Window manager callbacks for non-launch shortcuts. */
struct bindings_handler {
    /* Receives 1..9; move requests move focused without following. */
    void (*workspace)(void *data, unsigned int workspace, bool move);
    void (*floating)(void *data, enum floating_action action);
    void (*wm)(void *data, enum wm_action action);
    void *data;
};

/* Load or reload the shortcut table. A NULL path, or a missing optional file,
 * gives the built-in defaults; a parse error leaves the current table intact and promts the error. */
bool bindings_load(const char *path, bool optional);

/* Create and manage bindings only during a River manage sequence. */
struct knobwm_bindings *bindings_create(
    struct river_xkb_bindings_v1 *manager, struct river_seat_v1 *seat);
/* While locked, only bindings marked 'locked' are enabled. */
void bindings_manage(struct knobwm_bindings *bindings, bool locked,
    const struct bindings_handler *handler);
void bindings_destroy(struct knobwm_bindings *bindings);

/* Launch an argv vector with default signal handling. */
void bindings_spawn(char *const argv[]);

/* Readable when a held 'repeat' binding is due; -1 if repeating is unavailable. */
int bindings_repeat_fd(void);
/* Consume the timer; true when a manage sequence is needed to run the repeat. */
bool bindings_repeat_due(void);

#endif
