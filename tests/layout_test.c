#include "layout.h"

#include <assert.h>
#include <stdio.h>

static bool same(struct box a, struct box b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

static void tile(struct box area, int count, int32_t min_size, struct box *tiles) {
    struct tiler tiler = tiler_start(area, count, min_size);
    for (int i = 0; i < count; i++) {
        tiles[i] = tiler_next(&tiler, 0.5, NULL);
    }
}

int main(void) {
    const struct box area = {0, 0, 1000, 800};
    struct box tiles[8];

    tile(area, 1, 1, tiles);
    assert(same(tiles[0], area));

    /* Left, then top right, then the spiral turns inward clockwise. */
    tile(area, 5, 1, tiles);
    assert(same(tiles[0], (struct box){0, 0, 500, 800}));
    assert(same(tiles[1], (struct box){500, 0, 500, 400}));
    assert(same(tiles[2], (struct box){750, 400, 250, 400}));
    assert(same(tiles[3], (struct box){500, 600, 250, 200}));
    assert(same(tiles[4], (struct box){500, 400, 250, 200}));

    /* Odd sizes and offset areas are covered exactly, without overlap. */
    const struct box odd = {-7, 13, 1001, 777};
    tile(odd, 8, 1, tiles);
    int64_t covered = 0;
    for (int i = 0; i < 8; i++) {
        assert(tiles[i].width > 0 && tiles[i].height > 0);
        assert(tiles[i].x >= odd.x && tiles[i].x + tiles[i].width <= odd.x + odd.width);
        assert(tiles[i].y >= odd.y && tiles[i].y + tiles[i].height <= odd.y + odd.height);
        covered += (int64_t)tiles[i].width * tiles[i].height;
        for (int j = 0; j < i; j++) {
            assert(tiles[i].x >= tiles[j].x + tiles[j].width ||
                tiles[j].x >= tiles[i].x + tiles[i].width ||
                tiles[i].y >= tiles[j].y + tiles[j].height ||
                tiles[j].y >= tiles[i].y + tiles[i].height);
        }
    }
    assert(covered == (int64_t)odd.width * odd.height);

    /* Once a half would be too small, the remaining windows share the rest. */
    tile((struct box){0, 0, 100, 100}, 5, 30, tiles);
    assert(same(tiles[0], (struct box){0, 0, 50, 100}));
    assert(same(tiles[1], (struct box){50, 0, 50, 50}));
    for (int i = 2; i < 5; i++) {
        assert(same(tiles[i], (struct box){50, 50, 50, 50})); /* 25 < 30: no split. */
    }

    /* Ratios move each cut, and every window reports the cut it made. */
    struct tiler tiler = tiler_start(area, 3, 1);
    struct split split;
    assert(same(tiler_next(&tiler, 0.7, &split), (struct box){0, 0, 700, 800}));
    assert(split.side_by_side && split.size == 1000);
    assert(same(tiler_next(&tiler, 0.25, &split), (struct box){700, 0, 300, 200}));
    assert(!split.side_by_side && split.size == 800);
    assert(same(tiler_next(&tiler, 0.9, &split), (struct box){700, 200, 300, 600}));
    assert(split.size == 0); /* The last window takes the rest without a cut. */

    /* Ratios never cut a tile below min_size. */
    tiler = tiler_start(area, 2, 100);
    assert(same(tiler_next(&tiler, 0.99, NULL), (struct box){0, 0, 900, 800}));
    assert(same(tiler_next(&tiler, 0.5, NULL), (struct box){900, 0, 100, 800}));
    tiler = tiler_start(area, 4, 1);
    tiler_next(&tiler, 0.5, NULL);
    tiler_next(&tiler, 0.5, NULL);
    /* The third window takes the second part, so a small ratio makes it bigger. */
    assert(same(tiler_next(&tiler, 0.2, NULL), (struct box){600, 400, 400, 400}));
    assert(same(tiler_next(&tiler, 0.5, NULL), (struct box){500, 400, 100, 400}));

    /* Dragging follows the pointer, clamped so both halves keep min_size. */
    assert(split_drag(0.5, 100, 1000, 10) == 0.6);
    assert(split_drag(0.5, -100, 1000, 10) == 0.4);
    assert(split_drag(0.5, 5000, 1000, 100) == 0.9);
    assert(split_drag(0.5, -5000, 1000, 100) == 0.1);
    assert(split_drag(0.3, 50, 100, 60) == 0.3); /* Too small to cut: unchanged. */

    /* Directions, using the four-window spiral: left | top right / bottom pair. */
    tile(area, 4, 1, tiles);
    const struct box left = tiles[0], top = tiles[1], right = tiles[2], middle = tiles[3];
    int32_t gap, offset;
    assert(box_towards(left, top, DIRECTION_RIGHT, &gap, &offset) && gap == 0 && offset == 0);
    assert(box_towards(left, middle, DIRECTION_RIGHT, &gap, &offset) &&
        gap == 0 && offset == 400);
    assert(box_towards(left, right, DIRECTION_RIGHT, &gap, &offset) && gap == 250);
    assert(!box_towards(left, top, DIRECTION_LEFT, &gap, &offset));
    assert(!box_towards(left, top, DIRECTION_UP, &gap, &offset));
    assert(box_towards(top, left, DIRECTION_LEFT, &gap, &offset) && gap == 0);
    assert(box_towards(top, middle, DIRECTION_DOWN, &gap, &offset) && offset == 0);
    assert(box_towards(top, right, DIRECTION_DOWN, &gap, &offset) && offset == 250);
    assert(box_towards(middle, top, DIRECTION_UP, &gap, &offset) && gap == 0);
    assert(box_towards(middle, right, DIRECTION_RIGHT, &gap, &offset) && gap == 0);
    assert(box_towards(right, middle, DIRECTION_LEFT, &gap, &offset) && gap == 0);
    assert(!box_towards(right, left, DIRECTION_UP, &gap, &offset));
    assert(!box_towards(middle, middle, DIRECTION_RIGHT, &gap, &offset));

    /* Insets shrink evenly, grow when negative, and never empty a box. */
    assert(same(box_inset(area, 10), (struct box){10, 10, 980, 780}));
    assert(same(box_inset(area, -5), (struct box){-5, -5, 1010, 810}));
    assert(same(box_inset(area, 0), area));
    assert(same(box_inset((struct box){0, 0, 9, 100}, 10), (struct box){4, 10, 1, 80}));
    assert(same(box_inset((struct box){0, 0, 1, 1}, 3), (struct box){0, 0, 1, 1}));

    puts("layout tests passed");
    return 0;
}
