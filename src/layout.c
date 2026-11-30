#include "layout.h"

#include <stdlib.h>

struct tiler tiler_start(struct box area, int count, int32_t min_size) {
    return (struct tiler){.rest = area, .count = count, .min_size = min_size};
}

static int32_t clamp_size(int32_t value, int32_t low, int32_t high) {
    return value < low ? low : value > high ? high : value;
}

/*
 * Cut the rest in two: side by side on even steps, stacked on odd ones.
 * Windows take the first part twice, then the second part twice, so
 * successive windows go left, top, right, bottom and the spiral winds inward.
 */
static bool split_rest(struct tiler *tiler, double ratio, struct box *tile, struct split *split) {
    bool side_by_side = tiler->index % 2 == 0;
    bool take_second = tiler->index % 4 >= 2;
    struct box first = tiler->rest, second = tiler->rest;
    int32_t size = side_by_side ? first.width : first.height;
    if (size < 2 * tiler->min_size) {
        return false;
    }
    /* Truncating keeps an even split identical to size / 2. */
    int32_t half = clamp_size((int32_t)(ratio * size),
        tiler->min_size, size - tiler->min_size);
    split->side_by_side = side_by_side;
    split->size = size;
    if (side_by_side) {
        first.width = half;
        second.x += half;
        second.width -= half;
    } else {
        first.height = half;
        second.y += half;
        second.height -= half;
    }
    *tile = take_second ? second : first;
    tiler->rest = take_second ? first : second;
    return true;
}

struct box tiler_next(struct tiler *tiler, double ratio, struct split *split) {
    struct box tile = tiler->rest;
    struct split made = {0};
    /* The last window takes whatever is left. */
    if (!tiler->stacked && tiler->index < tiler->count - 1) {
        tiler->stacked = !split_rest(tiler, ratio, &tile, &made);
    }
    tiler->index++;
    if (split != NULL) {
        *split = made;
    }
    return tile;
}

double split_drag(double start_ratio, int32_t delta, int32_t size, int32_t min_size) {
    if (size < 2 * min_size || size <= 0) {
        return start_ratio;
    }
    double ratio = start_ratio + (double)delta / size;
    double low = (double)min_size / size;
    return ratio < low ? low : ratio > 1 - low ? 1 - low : ratio;
}

struct box box_inset(struct box box, int32_t amount) {
    int32_t dx = amount < (box.width - 1) / 2 ? amount : (box.width - 1) / 2;
    int32_t dy = amount < (box.height - 1) / 2 ? amount : (box.height - 1) / 2;
    return (struct box){box.x + dx, box.y + dy, box.width - 2 * dx, box.height - 2 * dy};
}

/* Turn a box so that dir points right, leaving a single case to handle. */
static struct box facing_right(struct box box, enum direction dir) {
    switch (dir) {
    case DIRECTION_LEFT:
        return (struct box){-(box.x + box.width), box.y, box.width, box.height};
    case DIRECTION_UP:
        return (struct box){-(box.y + box.height), box.x, box.height, box.width};
    case DIRECTION_DOWN:
        return (struct box){box.y, box.x, box.height, box.width};
    case DIRECTION_RIGHT:
        break;
    }
    return box;
}

bool box_towards(struct box from, struct box to, enum direction dir,
    int32_t *gap, int32_t *offset)
{
    from = facing_right(from, dir);
    to = facing_right(to, dir);
    bool beyond = to.x >= from.x + from.width;
    bool shares_edge = to.y < from.y + from.height && from.y < to.y + to.height;
    if (!beyond || !shares_edge) {
        return false;
    }
    *gap = to.x - (from.x + from.width);
    *offset = abs(to.y - from.y);
    return true;
}
