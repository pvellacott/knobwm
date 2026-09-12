# knobwm

I guess this will be a window manager, what will it do different. Lets find out.

## Development

devenv shell
make
./build/knobwm
```


## Nested Testing

Inside the development shell, from an existing Wayland desktop:

```sh
WLR_BACKENDS=wayland river -no-xwayland -c './build/knobwm'
```

On NixOS, swaylock authentication requires host PAM configuration
`security.pam.services.swaylock = {};`.

## Dependencies
  Eventually probably:
    - river
    - foot
    - swaylock
    - fuzzel

