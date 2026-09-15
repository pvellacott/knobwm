#define _POSIX_C_SOURCE 200809L

#include "config.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void write_config(const char *path, const char *text) {
    FILE *file = fopen(path, "w");
    assert(file != NULL);
    assert(fputs(text, file) >= 0);
    assert(fclose(file) == 0);
}

int main(void) {
    char path[] = "build/config-test-XXXXXX";
    int fd = mkstemp(path);
    assert(fd != -1);
    assert(close(fd) == 0);

    struct knobwm_config config;
    write_config(path, "");
    assert(config_load(&config, path, false));
    assert(config.border_width == 2);
    assert(config.focused_color == 0x89b4fa);
    assert(config.unfocused_color == 0x45475a);

    write_config(path,
        "  # a comment\r\n\n"
        " border_width = 32 \r\n"
        "focused_color=#Ab12Cd\n"
        "unfocused_color = #000000\n"
        "border_width=0");
    assert(config_load(&config, path, false));
    assert(config.border_width == 0);
    assert(config.focused_color == 0xab12cd);
    assert(config.unfocused_color == 0);

    write_config(path, "border_width=32\nfocused_color=#FFFFFF\n");
    assert(config_load(&config, path, false));
    assert(config.border_width == 32);
    assert(config.focused_color == 0xffffff);
    assert(config.unfocused_color == 0x45475a);

    const char *invalid[] = {
        "border_width=-1\n",
        "border_width=33\n",
        "border_width=999999999999999999999999999999\n",
        "border_width=2px\n",
        "border_width=1.5\n",
        "border_width=\n",
        "focused_color=#fff\n",
        "focused_color=#12345678\n",
        "focused_color=123456\n",
        "focused_color=#gg0000\n",
        "unfocused_color=#123456 trailing\n",
        "focused_colour=#ffffff\n",
        "border_width 2\n",
        "=2\n",
    };
    puts("Checking invalid configs; the following diagnostics are expected:");
    assert(fflush(stdout) == 0);
    for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; i++) {
        write_config(path, invalid[i]);
        assert(!config_load(&config, path, false));
        /* Invalid files must not partially overwrite the caller's config. */
        assert(config.border_width == 32);
        assert(config.focused_color == 0xffffff);
    }

    write_config(path, "border_width=7\nunknown=1\n");
    assert(!config_load(&config, path, false));
    assert(config.border_width == 32);

    char long_line[600];
    memset(long_line, 'x', sizeof long_line - 1);
    long_line[sizeof long_line - 1] = '\0';
    write_config(path, long_line);
    assert(!config_load(&config, path, false));

    assert(unlink(path) == 0);
    assert(!config_load(&config, path, false));
    assert(config_load(&config, path, true));
    assert(config.border_width == 2);
    assert(config.focused_color == 0x89b4fa);
    assert(config.unfocused_color == 0x45475a);

    assert(!config_load(&config, "build", true));

    puts("Config tests passed.");
    return 0;
}
