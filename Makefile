CC = cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -g

.PHONY: all clean
all: build/knobwm

build/knobwm: src/knobwm.c Makefile build/river-window-management-v1-client-protocol.h
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra \
		$(shell $(PKG_CONFIG) --cflags wayland-client) \
		src/knobwm.c $(LDFLAGS) -o $@ \
		$(shell $(PKG_CONFIG) --libs wayland-client) $(LDLIBS)

build/river-window-management-v1-client-protocol.h: protocol/river-window-management-v1.xml Makefile
	mkdir -p build
	wayland-scanner client-header $< $@

clean:
	rm -f build/knobwm build/river-window-management-v1-client-protocol.h
