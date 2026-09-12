{ pkgs, ... }:
{
  packages = with pkgs; [
    gcc
    gnumake
    pkg-config
    wayland
    wayland-scanner
    libxkbcommon
    river
    foot
    fuzzel
    swaylock
  ];
}
