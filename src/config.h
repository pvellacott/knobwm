#ifndef KNOBWM_CONFIG_H
#define KNOBWM_CONFIG_H

#include <stdbool.h>
#include <stdint.h>

struct knobwm_config {
    int32_t border_width;
    int32_t gaps_in;  /* Around each tile: neighbours are twice this apart. */
    int32_t gaps_out; /* Between tiles and the edge of the screen. */
    uint32_t focused_color;
    uint32_t unfocused_color;
};

/* A NULL path, or a missing optional file, gives the built-in defaults. */
bool config_load(struct knobwm_config *config, const char *path, bool optional);

#endif
