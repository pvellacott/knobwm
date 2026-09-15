#ifndef KNOBWM_CONFIG_H
#define KNOBWM_CONFIG_H

#include <stdbool.h>
#include <stdint.h>

struct knobwm_config {
    int32_t border_width;
    uint32_t focused_color;
    uint32_t unfocused_color;
};

bool config_load(struct knobwm_config *config, const char *path, bool optional);

#endif
