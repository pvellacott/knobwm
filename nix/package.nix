# knobwm and its login session (start-knobwm).
# Used from nix-dots with pkgs.callPackage.
{
  lib,
  stdenv,
  makeWrapper,
  pkg-config,
  wayland,
  wayland-scanner,
  libxkbcommon,
  river,
}:

stdenv.mkDerivation {
  pname = "knobwm";
  version = "0-unstable";

  # Only what the build reads, so dev-shell state and build output never cause rebuilds.
  src = lib.fileset.toSource {
    root = ./..;
    fileset = lib.fileset.unions [
      ../Makefile
      ../src
      ../protocol
      ../tests
      ../session
    ];
  };

  nativeBuildInputs = [
    makeWrapper
    pkg-config
    wayland-scanner
  ];
  buildInputs = [
    wayland
    libxkbcommon
  ];

  makeFlags = [ "PREFIX=${placeholder "out"}" ];
  doCheck = true;

  # River is the only program the session itself runs; everything the autostart
  # and bindings launch comes from the system PATH.
  postFixup = ''
    wrapProgram $out/bin/start-knobwm --prefix PATH : ${lib.makeBinPath [ river ]}:$out/bin
  '';

  passthru.providedSessions = [ "knobwm" ];

  meta = {
    description = "A sexy window manager for the River Wayland compositor";
    license = lib.licenses.mit;
    mainProgram = "knobwm";
    platforms = lib.platforms.linux;
  };
}
