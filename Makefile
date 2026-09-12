CC = cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -g

.PHONY: all clean
all: build/knobwm

build/knobwm: src/knobwm.c Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra \
		$(shell $(PKG_CONFIG) --cflags wayland-client) \
		src/knobwm.c $(LDFLAGS) -o $@ \
		$(shell $(PKG_CONFIG) --libs wayland-client) $(LDLIBS)

clean:
	rm -f build/knobwm
