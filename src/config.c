#include "config.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *trim(char *text) {
    while (isspace((unsigned char)*text)) {
        text++;
    }
    char *end = text + strlen(text);
    while (end > text && isspace((unsigned char)end[-1])) {
        end--;
    }
    *end = '\0';
    return text;
}

/* A whole number of logical pixels from 0 to max. */
static bool parse_size(const char *value, unsigned long max, int32_t *size) {
    errno = 0;
    char *number_end;
    unsigned long number = strtoul(value, &number_end, 10);
    if (!isdigit((unsigned char)*value) || *number_end != '\0' ||
        errno == ERANGE || number > max) {
        return false;
    }
    *size = (int32_t)number;
    return true;
}

static bool parse_color(const char *value, uint32_t *color) {
    if (strlen(value) != 7 || value[0] != '#' ||
        strspn(value + 1, "0123456789abcdefABCDEF") != 6) {
        return false;
    }
    *color = (uint32_t)strtoul(value + 1, NULL, 16);
    return true;
}

/* The built-in defaults match knobwm.conf. */
bool config_load(struct knobwm_config *config, const char *path, bool optional) {
    struct knobwm_config parsed = {
        .border_width = 2,
        .gaps_in = 5,
        .gaps_out = 10,
        .focused_color = 0xd8b878,
        .unfocused_color = 0x35373a,
    };

    FILE *file = path != NULL ? fopen(path, "r") : NULL;
    if (file == NULL) {
        if (path == NULL || (optional && errno == ENOENT)) {
            *config = parsed;
            return true;
        }
        fprintf(stderr, "knobwm: cannot open config %s: %s\n", path, strerror(errno));
        return false;
    }

    char line[512];
    unsigned int line_number = 0;
    const char *error = NULL;

    while (fgets(line, sizeof line, file) != NULL) {
        line_number++;
        if (strchr(line, '\n') == NULL && !feof(file)) {
            error = "line too long";
            break;
        }

        char *key = trim(line);
        if (*key == '\0' || *key == '#') {
            continue;
        }

        char *equals = strchr(key, '=');
        if (equals == NULL) {
            error = "expected key = value";
            break;
        }
        *equals = '\0';
        key = trim(key);
        char *value = trim(equals + 1);

        if (strcmp(key, "border_width") == 0) {
            if (!parse_size(value, 32, &parsed.border_width)) {
                error = "border_width must be an integer from 0 to 32";
                break;
            }
        } else if (strcmp(key, "gaps_in") == 0 || strcmp(key, "gaps_out") == 0) {
            int32_t *gap = strcmp(key, "gaps_in") == 0 ? &parsed.gaps_in : &parsed.gaps_out;
            if (!parse_size(value, 100, gap)) {
                error = "gaps must be integers from 0 to 100";
                break;
            }
        } else if (strcmp(key, "focused_color") == 0 ||
                   strcmp(key, "unfocused_color") == 0) {
            uint32_t *color = strcmp(key, "focused_color") == 0
                ? &parsed.focused_color : &parsed.unfocused_color;
            if (!parse_color(value, color)) {
                error = "colors must use #RRGGBB format";
                break;
            }
        } else {
            error = "unknown configuration key";
            break;
        }
    }

    if (ferror(file)) {
        error = "failed to read configuration";
    }
    if (fclose(file) != 0 && error == NULL) {
        error = "failed to close configuration";
    }
    if (error != NULL) {
        fprintf(stderr, "knobwm: %s:%u: %s\n", path, line_number, error);
        return false;
    }

    *config = parsed;
    return true;
}
