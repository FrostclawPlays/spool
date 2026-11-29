# Build recipe for Spool. Call it with qt6Packages.callPackage so that qtbase,
# qtsvg, qtwayland, and wrapQtAppsHook come from the Qt 6 package set:
#
#   pkgs.qt6Packages.callPackage ./nix/package.nix { }
{
  lib,
  stdenv,
  cmake,
  pkg-config,
  wayland-scanner,
  addDriverRunpath,
  wrapQtAppsHook,
  qtbase,
  qtsvg,
  qtwayland,
  libGL,
  libva,
  wayland,
  wayland-protocols,
  ffmpeg-full,
  mpv-unwrapped,
}:

let
  # Spool and libmpv must use one FFmpeg, so that the codec dialog describes what
  # libmpv decodes. ffmpeg-full is nixpkgs' FFmpeg with its optional dependencies
  # enabled (x264, x265, and libvpl for Quick Sync, among others) except the
  # non-redistributable ones. Building libmpv against it compiles mpv once. To use
  # the cached default FFmpeg and mpv instead, override ffmpeg-full:
  #   spool.override { ffmpeg-full = pkgs.ffmpeg; }
  libmpv = mpv-unwrapped.override { ffmpeg = ffmpeg-full; };
in

stdenv.mkDerivation {
  pname = "spool";
  version = "1.0";

  src = lib.fileset.toSource {
    root = ../.;
    fileset = lib.fileset.unions [
      ../CMakeLists.txt
      ../src
      ../data
    ];
  };

  nativeBuildInputs = [
    cmake
    pkg-config
    wayland-scanner
    wrapQtAppsHook
  ];

  buildInputs = [
    qtbase
    qtsvg
    qtwayland
    libGL
    libva
    wayland
    wayland-protocols
    ffmpeg-full
    libmpv
  ];

  # NixOS keeps the GPU driver libraries in /run/opengl-driver. Spool opens
  # libcuda and libnvcuvid for the hardware decode check, and libva loads its
  # drivers from there, so the wrapper adds that directory to the library path.
  preFixup = ''
    qtWrapperArgs+=(--prefix LD_LIBRARY_PATH : ${addDriverRunpath.driverLink}/lib)
  '';

  meta = {
    description = "Native Linux media player built on Qt 6, libmpv, and FFmpeg";
    license = lib.licenses.gpl3Plus;
    mainProgram = "spool";
    platforms = lib.platforms.linux;
  };
}
