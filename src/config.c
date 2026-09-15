#include "config.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool config_load(struct knobwm_config *config, const char *path, bool optional) {
    struct knobwm_config parsed = {
        .border_width = 2,
        .focused_color = 0x89b4fa,
        .unfocused_color = 0x45475a,
    };

    FILE *file = fopen(path, "r");
    if (file == NULL) {
        if (optional && errno == ENOENT) {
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

        char *key = line;
        while (isspace((unsigned char)*key)) {
            key++;
        }
        if (*key == '\0' || *key == '#') {
            continue;
        }

        char *equals = strchr(key, '=');
        if (equals == NULL) {
            error = "expected key = value";
            break;
        }

        char *end = equals;
        while (end > key && isspace((unsigned char)end[-1])) {
            end--;
        }
        *end = '\0';

        char *value = equals + 1;
        while (isspace((unsigned char)*value)) {
            value++;
        }
        end = value + strlen(value);
        while (end > value && isspace((unsigned char)end[-1])) {
            end--;
        }
        *end = '\0';

        if (strcmp(key, "border_width") == 0) {
            errno = 0;
            char *number_end;
            unsigned long width = strtoul(value, &number_end, 10);
            if (!isdigit((unsigned char)*value) || *number_end != '\0' ||
                errno == ERANGE || width > 32) {
                error = "border_width must be an integer from 0 to 32";
                break;
            }
            parsed.border_width = (int32_t)width;
        } else if (strcmp(key, "focused_color") == 0 ||
                   strcmp(key, "unfocused_color") == 0) {
            if (strlen(value) != 7 || value[0] != '#' ||
                strspn(value + 1, "0123456789abcdefABCDEF") != 6) {
                error = "colors must use #RRGGBB format";
                break;
            }
            uint32_t color = (uint32_t)strtoul(value + 1, NULL, 16);
            if (strcmp(key, "focused_color") == 0) {
                parsed.focused_color = color;
            } else {
                parsed.unfocused_color = color;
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
