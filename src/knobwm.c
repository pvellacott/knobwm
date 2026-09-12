#include <stdio.h>
#include <wayland-client.h>

int main(void) {
	struct wl_display *display = wl_display_connect(NULL);
	if (display == NULL) {
		fprintf(stderr, "knobwm: failed to connect to Wayland\n");
		return 1;
	}

	puts("knobwm: connected to Wayland");
	wl_display_disconnect(display);
	return 0;
}
