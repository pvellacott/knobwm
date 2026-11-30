#ifndef KNOBWM_LAYOUT_H
#define KNOBWM_LAYOUT_H

#include <stdbool.h>
#include <stdint.h>

struct box {
    int32_t x, y, width, height;
};

enum direction {
    DIRECTION_LEFT,
    DIRECTION_RIGHT,
    DIRECTION_UP,
    DIRECTION_DOWN,
};

/*
 * dwm's fibonacci spiral: each window takes half of the space left, halving
 * side by side then stacked, and the halves wind inward clockwise.
 */
struct tiler {
    struct box rest; /* Space left for the windows not yet placed. */
    int index, count;
    int32_t min_size;
    bool stacked; /* Out of room: remaining windows share the rest. */
};

/* The cut a window makes between its own tile and the space left after it. */
struct split {
    bool side_by_side; /* The edge is vertical, so it moves left and right. */
    int32_t size; /* Length that was divided; 0 when the window made no cut. */
};

/* Tile count windows into area; no tile is cut below min_size on either side. */
struct tiler tiler_start(struct box area, int count, int32_t min_size);
/*
 * The next window's tile, in layout order. ratio is the share of the cut
 * given to its left or top half; 0.5 splits evenly. split may be NULL.
 */
struct box tiler_next(struct tiler *tiler, double ratio, struct split *split);

/*
 * The ratio after dragging a cut's edge delta pixels from where start_ratio
 * put it, keeping both halves at least min_size.
 */
double split_drag(double start_ratio, int32_t delta, int32_t size, int32_t min_size);

/* Shrink box by amount on every side (grow it if negative), keeping at least a pixel. */
struct box box_inset(struct box box, int32_t amount);

/*
 * Whether to lies in direction dir from from, sharing part of that edge.
 * gap and offset rank candidates: the nearest, then the most aligned, is best.
 */
bool box_towards(struct box from, struct box to, enum direction dir,
    int32_t *gap, int32_t *offset);

#endif
