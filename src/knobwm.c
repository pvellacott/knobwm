#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wayland-client.h>


static void registry_global(
    void *data,
    struct wl_registry *registry,
    uint32_t name,
    const char *interface,
    uint32_t version
) {
    (void)data;
    (void)registry;

    printf("id=%u interface=%s version=%u\n",
        name, interface, version);

    if (strcmp(interface, "river_window_manager_v1") == 0) {
        puts("knobwm: found River's window-management interface");
    }
}

static void registry_global_remove(
    void *data,
    struct wl_registry *registry,
    uint32_t name
) {
    (void)data;
    (void)registry;

    printf("removed interface id=%u\n", name);
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove,
};

int main(void) {
	struct wl_display *display = wl_display_connect(NULL);
	if (display == NULL) {
		fprintf(stderr, "knobwm: failed to connect to Wayland\n");
		return 1;
	}

	puts("knobwm: connected to Wayland");

  struct wl_registry *registry = wl_display_get_registry(display);
  if (registry == NULL) {
    fprintf(stderr, "knobwm: failed to create registry\n");
    wl_display_disconnect(display);
    return 1;
}

  puts("knobwm: created registry proxy");

  wl_registry_add_listener(registry, &registry_listener, NULL);

  if (wl_display_roundtrip(display) == -1) {
    fprintf(stderr, "knobwm: failed to receive registry events\n");
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return 1;
  }

  wl_registry_destroy(registry);
	wl_display_disconnect(display);
  return 0;
}
