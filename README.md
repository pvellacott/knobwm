# knobwm

I guess this will be a window manager, what will it do different. Lets find out. Probably nothing

## Dependencies

- river
- wayland
- libxkbcommon

Build:

- cc
- make
- pkg-config
- wayland-scanner

## Development

```sh
devenv shell
make
make check
```

## Nested Testing

Inside the development shell, from an existing Wayland desktop, using the
repository's `knobwm.conf` and `knobwm.bindings`:

```sh
WLR_BACKENDS=wayland river -log-level warning -no-xwayland \
    -c './build/knobwm knobwm.conf knobwm.bindings & foot'
```

## Configuration

knobwm reads `knobwm.conf` and `knobwm.bindings` from `$XDG_CONFIG_HOME/knobwm`
(usually `~/.config/knobwm`), falling back to built-in defaults. Files given on
the command line (`knobwm [config [bindings]]`) override that.

## Login Session

`nix/package.nix` builds knobwm and `start-knobwm`, the login session's
command, plus a `knobwm.desktop` session entry. `start-knobwm` starts River and
inside it knobwm, restarting knobwm if it crashes. River is the only other
program it needs.

Everything else, such as a bar, an idle daemon or output configuration, goes in
`~/.config/knobwm/autostart`, an executable that runs alongside knobwm when the
session starts. For example:

```sh
#!/bin/sh
dbus-update-activation-environment --systemd WAYLAND_DISPLAY XDG_CURRENT_DESKTOP
waybar &
swayidle -w timeout 300 'swaylock -f'
```

On NixOS, swaylock authentication requires `security.pam.services.swaylock = {};`.
