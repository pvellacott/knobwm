CC = cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -g

.PHONY: all check clean
all: build/knobwm

build/knobwm: src/knobwm.c src/config.c src/config.h Makefile \
	build/river-window-management-v1-client-protocol.h \
	build/river-window-management-v1-protocol.c
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Ibuild \
		$(shell $(PKG_CONFIG) --cflags wayland-client) \
		src/knobwm.c src/config.c build/river-window-management-v1-protocol.c \
		$(LDFLAGS) -o $@ \
		$(shell $(PKG_CONFIG) --libs wayland-client) $(LDLIBS)

build/river-window-management-v1-client-protocol.h: protocol/river-window-management-v1.xml Makefile
	mkdir -p build
	wayland-scanner client-header $< $@

build/river-window-management-v1-protocol.c: protocol/river-window-management-v1.xml Makefile
	mkdir -p build
	wayland-scanner private-code $< $@

build/config-test: tests/config_test.c src/config.c src/config.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -UNDEBUG -std=c99 -Wall -Wextra -Isrc \
		tests/config_test.c src/config.c $(LDFLAGS) -o $@ $(LDLIBS)

check: build/config-test
	./build/config-test

clean:
	rm -f build/knobwm build/config-test \
		build/river-window-management-v1-client-protocol.h \
		build/river-window-management-v1-protocol.c
