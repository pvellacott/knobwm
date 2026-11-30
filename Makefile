CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -g
PREFIX ?= /usr/local

WARNFLAGS = -std=c99 -Wall -Wextra
WAYLAND_CFLAGS = $(shell $(PKG_CONFIG) --cflags wayland-client xkbcommon)
WAYLAND_LIBS = $(shell $(PKG_CONFIG) --libs wayland-client xkbcommon)

PROTOS = river-window-management-v1 river-xkb-bindings-v1 river-layer-shell-v1
PROTO_HDRS = $(patsubst %,build/%-client-protocol.h,$(PROTOS))
PROTO_SRCS = $(patsubst %,build/%-protocol.c,$(PROTOS))

WM_SRCS = src/config.c src/bindings.c src/layout.c src/ipc.c
WM_HDRS = src/config.h src/bindings.h src/layout.h src/ipc.h
TESTS = build/config-test build/bindings-test build/layout-test build/ipc-test build/wm-test

.PHONY: all check install clean
all: build/knobwm

build/knobwm: src/knobwm.c $(WM_SRCS) $(WM_HDRS) $(PROTO_HDRS) $(PROTO_SRCS) Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNFLAGS) -Ibuild $(WAYLAND_CFLAGS) \
		src/knobwm.c $(WM_SRCS) $(PROTO_SRCS) $(LDFLAGS) -o $@ $(WAYLAND_LIBS) $(LDLIBS)

build/%-client-protocol.h: protocol/%.xml Makefile
	mkdir -p build
	wayland-scanner client-header $< $@

build/%-protocol.c: protocol/%.xml Makefile
	mkdir -p build
	wayland-scanner private-code $< $@

build/config-test: tests/config_test.c src/config.c src/config.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -UNDEBUG $(WARNFLAGS) -Isrc \
		tests/config_test.c src/config.c $(LDFLAGS) -o $@ $(LDLIBS)

build/bindings-test: tests/bindings_test.c src/bindings.c src/bindings.h Makefile \
	build/river-window-management-v1-client-protocol.h \
	build/river-window-management-v1-protocol.c \
	build/river-xkb-bindings-v1-client-protocol.h \
	build/river-xkb-bindings-v1-protocol.c
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -UNDEBUG $(WARNFLAGS) -Ibuild $(WAYLAND_CFLAGS) \
		tests/bindings_test.c \
		build/river-window-management-v1-protocol.c \
		build/river-xkb-bindings-v1-protocol.c \
		$(LDFLAGS) -o $@ $(WAYLAND_LIBS) $(LDLIBS)

build/wm-test: tests/wm_test.c src/knobwm.c $(WM_SRCS) $(WM_HDRS) $(PROTO_HDRS) $(PROTO_SRCS) Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -UNDEBUG $(WARNFLAGS) -Ibuild $(WAYLAND_CFLAGS) \
		tests/wm_test.c $(WM_SRCS) $(PROTO_SRCS) $(LDFLAGS) -o $@ $(WAYLAND_LIBS) $(LDLIBS)

build/layout-test: tests/layout_test.c src/layout.c src/layout.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -UNDEBUG $(WARNFLAGS) -Isrc \
		tests/layout_test.c src/layout.c $(LDFLAGS) -o $@ $(LDLIBS)

build/ipc-test: tests/ipc_test.c src/ipc.c src/ipc.h Makefile
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -UNDEBUG $(WARNFLAGS) -Isrc \
		tests/ipc_test.c $(LDFLAGS) -o $@ $(LDLIBS)

check: $(TESTS)
	set -e; for t in $(TESTS); do ./$$t; done

install: build/knobwm
	install -Dm755 build/knobwm session/start-knobwm -t $(DESTDIR)$(PREFIX)/bin
	install -d $(DESTDIR)$(PREFIX)/share/wayland-sessions
	sed 's|@out@|$(PREFIX)|g' session/knobwm.desktop > $(DESTDIR)$(PREFIX)/share/wayland-sessions/knobwm.desktop
	chmod 644 $(DESTDIR)$(PREFIX)/share/wayland-sessions/knobwm.desktop

clean:
	rm -rf build
