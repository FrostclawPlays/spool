# Installing Spool

Spool is built from source. An installer for each distribution family sets up everything Spool needs and then builds and installs it: a full FFmpeg, the GPU decode packages for the graphics hardware it finds, the build dependencies, and the Qt plugins. There are no prebuilt packages yet (no Flatpak, AppImage, `.deb`, `.rpm`, or AUR package). NixOS has a package definition and a flake in place of an installer script.

- [Quick start](#quick-start)
- [Requirements](#requirements)
- [Support status](#support-status)
- [Installer options](#installer-options)
- [Debian, Ubuntu, and derivatives](#debian-ubuntu-and-derivatives)
- [Fedora](#fedora)
- [Arch Linux, Manjaro, and derivatives](#arch-linux-manjaro-and-derivatives)
- [openSUSE](#opensuse)
- [NixOS](#nixos)
- [Other distributions](#other-distributions)
- [Checking the installation](#checking-the-installation)
- [Updating and uninstalling](#updating-and-uninstalling)

## Quick start

```sh
git clone https://github.com/FrostclawPlays/spool.git
cd spool
./install.sh --dry-run     # prints the commands that need root, changes nothing
./install.sh               # installs everything, builds Spool, and prints a hardware decode report
```

`install.sh` reads `/etc/os-release` and runs the installer for your distribution:

| Distribution | Installer run by `install.sh` |
| --- | --- |
| Debian, Ubuntu, Linux Mint, Pop!_OS, and other derivatives | `install-debian.sh` |
| Fedora | `install-fedora.sh` |
| Arch Linux, Manjaro, EndeavourOS, CachyOS, and other derivatives | `install-arch.sh` |
| openSUSE Tumbleweed, Slowroll, and Leap 16 | `install-opensuse.sh` |
| NixOS | none; `nix profile install .`, see [NixOS](#nixos) |

The installers compile Spool as your user and use `sudo` only for package installs and for `cmake --install`. They install under `/usr/local`, outside the package manager's records, so Spool never collides with a package from your distribution. Spool starts from the application menu or with `spool`.

If you would rather run the steps yourself, each distribution section below lists the packages and commands.

## Requirements

| Component | Needed for | Minimum |
| --- | --- | --- |
| C++17 compiler, CMake | Building | CMake 3.21 |
| Qt 6 (Widgets, OpenGLWidgets, DBus, Network, Svg) | The interface | 6.4 |
| libmpv with development headers | Playback engine | mpv 0.37 (libmpv client API 2.2) |
| FFmpeg libraries (libavcodec, libavformat, libavutil) with development headers | Codec dialog, cover art; libmpv decodes through the same libraries | Any release libmpv links against |
| A full FFmpeg build (with `libx264`) | H.264, HEVC, and AAC playback | See [CODECS.md](CODECS.md) |
| libva with development headers | Hardware report for VA-API (AMD, Intel) | Optional |
| Qt 6.5 or newer with private headers, `libwayland-client`, `wayland-scanner`, `wayland-protocols` | Wayland idle inhibition and window activation | Optional |
| Qt Wayland and Qt SVG plugins | Native Wayland windows and SVG icons | Runtime |

The mpv version is the one that matters most. Debian 12 (libmpv 0.35) and Ubuntu 22.04 (Qt 6.2) are too old. The installers check this before installing anything large and stop with a message.

The optional Wayland features need Qt 6.5. On Qt 6.4, which Ubuntu 24.04 ships, CMake prints a warning and builds Spool without them. The screen saver request then goes over D-Bus and window focus goes through Qt. Everything else is unchanged. On Wayland, hardware decoding interop also needs Qt 6.5, and mpv falls back to copy-back decoding on older Qt.

## Support status

How each installer has been checked, so you know what to expect:

| Distribution | Releases | Checked how |
| --- | --- | --- |
| Fedora | Current Fedora releases (the ones RPM Fusion supports) | Developed and used on Fedora 44 with KDE Plasma on Wayland. The installer ran there. |
| Ubuntu | 24.04 and newer | A complete install (dependencies, build, install, hardware report) ran in a clean Ubuntu 24.04 container. Package names for 26.04 were checked against the package listings. |
| Debian | 13 (trixie) and newer | Package names checked against Debian's package listings. The installer has not run on Debian. |
| Arch, Manjaro | Rolling | Package names checked against the Arch repositories. The installer logic ran against a simulated `pacman`. It has not run on Arch or Manjaro. |
| openSUSE | Tumbleweed, Slowroll, Leap 16 | Package names checked against openSUSE's package listings. The installer logic ran against a simulated `zypper`. It has not run on openSUSE. |
| NixOS | nixos-26.05, which the flake pins | The package definition evaluates for x86_64-linux and aarch64-linux. It has not been built. |

Reports from the distributions that have not run the installer are welcome. A failure of the installer on any distribution is a bug, and [CONTRIBUTING.md](../CONTRIBUTING.md) says what to include.

## Installer options

The four script installers take the same options. Run `./install.sh --dry-run` first to see exactly what will change.

| Option | Effect |
| --- | --- |
| `--yes`, `-y` | Answers every package manager prompt. Without it, the package manager asks before each transaction. |
| `--prefix DIR` | Installs Spool under `DIR` (default `/usr/local`). |
| `--skip-gpu-drivers` | Installs FFmpeg and Spool and leaves GPU packages alone. |
| `--dry-run` | Prints the privileged commands without running them. |
| `--skip-packman` | openSUSE only. Does not add the Packman repository or switch packages to its builds. |

The GPU step installs the AMD and Intel decode packages for the GPUs it finds in `/sys/bus/pci`. It never installs NVIDIA's proprietary driver, which is a larger decision than a media player should make. When that driver is already loaded, it installs the matching decode library. When it is not, it prints the instructions for your distribution.

## Debian, Ubuntu, and derivatives

Debian 13 and Ubuntu 24.04 are the oldest releases that carry Qt 6.4 and libmpv 0.37. Derivatives such as Linux Mint 22, Pop!_OS 24.04, and elementary OS 8 qualify when they are built on one of those. Ubuntu needs the `universe` component enabled, which `sudo add-apt-repository universe` does.

```sh
./install-debian.sh
```

The installer:

1. Runs `apt-get update` and checks that the release has Qt 6.4 and libmpv 0.37.
2. Installs `ffmpeg`. Debian and Ubuntu build it with H.264, HEVC, and the other GPL codecs, so no extra repository is needed.
3. Installs `vainfo` and the decode packages for the GPUs it finds (see [HARDWARE-DECODE.md](HARDWARE-DECODE.md)).
4. Installs the build dependencies and Qt runtime plugins, builds Spool, and installs it.

By hand:

```sh
sudo apt update
sudo apt install ffmpeg build-essential cmake pkg-config qt6-base-dev libgl-dev \
    libmpv-dev libavcodec-dev libavformat-dev libavutil-dev libva-dev desktop-file-utils
sudo apt install qt6-wayland libqt6svg6 libxcb-cursor0
sudo apt install qt6-base-private-dev libwayland-dev wayland-protocols   # optional: Wayland features (Qt 6.5 or newer)

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
sudo cmake --install build
```

GPU packages, if you want hardware decoding:

| GPU | Packages |
| --- | --- |
| Any | `vainfo` |
| AMD | `mesa-va-drivers` (on releases where Mesa's VA-API driver is part of `mesa-libgallium`, there is nothing more to install) |
| Intel | `intel-media-va-driver-non-free` (Debian's `non-free` component, Ubuntu's `multiverse`) or `intel-media-va-driver`, plus `libvpl2` and `libmfx-gen1.2` |
| NVIDIA, Ubuntu | `sudo ubuntu-drivers install`, reboot, then `libnvidia-decode-<branch>` for the installed driver branch |
| NVIDIA, Debian | `nvidia-driver` from the `non-free` component ([wiki.debian.org/NvidiaGraphicsDrivers](https://wiki.debian.org/NvidiaGraphicsDrivers)), reboot, then `libnvcuvid1` |

The non-free iHD driver and the two Intel runtime packages are optional. `intel-media-va-driver` conflicts with the non-free build, so install only one.

## Fedora

Fedora's own `ffmpeg-free` leaves out H.264, HEVC, and some other patent-encumbered codecs. `install-fedora.sh` therefore always sets up RPM Fusion's full `ffmpeg`.

```sh
./install-fedora.sh
```

The installer:

1. Enables the RPM Fusion free and nonfree repositories.
2. Runs `dnf swap ffmpeg-free ffmpeg --allowerasing` (or installs `ffmpeg` with `--allowerasing` when only `libavcodec-free` is present). libmpv links FFmpeg dynamically, so it uses the replacement libraries. Help > Codec and Format Support shows the FFmpeg build in use.
3. Stops with an error if the installed `ffmpeg` has no `libx264`, which only a full build has.
4. Installs the decode packages for the GPUs it finds: `mesa-va-drivers-freeworld` for AMD, `intel-media-driver`, `libvpl`, and `intel-vpl-gpu-rt` for Intel, and `xorg-x11-drv-nvidia-cuda-libs` when RPM Fusion's NVIDIA driver is present.
5. Installs the build dependencies (`ffmpeg-devel` comes from RPM Fusion), builds Spool, installs it, and prints the hardware decode report.

By hand:

```sh
sudo dnf install \
    https://mirrors.rpmfusion.org/free/fedora/rpmfusion-free-release-$(rpm -E %fedora).noarch.rpm \
    https://mirrors.rpmfusion.org/nonfree/fedora/rpmfusion-nonfree-release-$(rpm -E %fedora).noarch.rpm
sudo dnf swap ffmpeg-free ffmpeg --allowerasing
sudo dnf install cmake gcc-c++ pkgconf-pkg-config qt6-qtbase-devel mpv-devel libva-devel libva-utils ffmpeg-devel
sudo dnf install qt6-qtwayland qt6-qtsvg
sudo dnf install qt6-qtbase-private-devel wayland-devel wayland-protocols-devel   # optional: Wayland features

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
sudo cmake --install build
```

For NVIDIA, install the driver from RPM Fusion ([rpmfusion.org/Howto/NVIDIA](https://rpmfusion.org/Howto/NVIDIA): `akmod-nvidia` and `xorg-x11-drv-nvidia-cuda`), reboot, and run the installer again. The decode library `libnvcuvid` comes from `xorg-x11-drv-nvidia-cuda-libs` and has to match the driver version.

If `dnf` stops with `nothing provides liboapv.so.11()(64bit) needed by ffmpeg-libs`, RPM Fusion's `ffmpeg-libs` is ahead of Fedora's stable repository. The installer prints the steps for it, and [TROUBLESHOOTING.md](TROUBLESHOOTING.md#on-fedora-dnf-cannot-install-ffmpeg-libs-because-liboapv-is-missing) explains them.

## Arch Linux, Manjaro, and derivatives

Arch ships a full FFmpeg and a current Qt and mpv, so no extra repository is involved. Arch does not support installing packages against a stale package database, so the installer starts with a full system upgrade.

```sh
./install-arch.sh
```

The installer:

1. Runs `pacman -Syu`.
2. Installs `ffmpeg` and checks that it has `libx264`.
3. Installs the decode packages for the GPUs it finds: `mesa` for AMD, `intel-media-driver`, `libvpl`, and `vpl-gpu-rt` for Intel, and, for NVIDIA, a check of the decode library.
4. Installs the build dependencies, builds Spool, and installs it.

By hand:

```sh
sudo pacman -Syu
sudo pacman -S --needed base-devel cmake qt6-base qt6-wayland qt6-svg mpv ffmpeg libva \
    wayland wayland-protocols desktop-file-utils libva-utils

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
sudo cmake --install build
```

`wayland` and `wayland-protocols` are optional (Wayland features). Arch's `qt6-base` includes the private headers.

GPU packages: AMD needs `mesa`, which carries the VA-API driver. Intel needs `intel-media-driver`, and for native Quick Sync `libvpl` and `vpl-gpu-rt`. NVIDIA needs `nvidia-open` (Turing and newer) or `nvidia`, which pull in `nvidia-utils` with the decode library ([wiki.archlinux.org/title/NVIDIA](https://wiki.archlinux.org/title/NVIDIA)). On Manjaro, `sudo mhwd -a pci nonfree 0300` installs the proprietary driver.

Spool is not in the AUR. The installer puts it under `/usr/local`, which pacman does not track.

## openSUSE

The installer supports Tumbleweed, Slowroll, and Leap 16 or newer. Leap 15 has Qt and mpv releases older than Spool needs, and the transactional variants (MicroOS, Aeon, Kalpa) cannot install packages this way.

openSUSE's own FFmpeg leaves out the patent-encumbered codecs (H.264, HEVC, AAC). The [Packman](https://packman.links2linux.de) repository supplies a full build, and the installer adds it and switches the multimedia packages to Packman's builds.

> **Packman is ending.** Its maintainers announced that Packman will cease operations on 31 December 2026 because no one volunteered to take it over ([announcement](https://forums.opensuse.org/t/the-packman-project-to-discontinue-on-31-12-2026/196000)). Until then the installer works as described. After that date the repository and its mirrors may disappear. When the installer cannot add or refresh Packman, it prints a warning and continues with openSUSE's own FFmpeg, and Spool then plays what that build can decode: every royalty-free format, but not H.264, HEVC, or AAC. Packman builds that are already installed keep working and stop receiving updates. No replacement source for a full FFmpeg on openSUSE has been verified for this project. Check what the openSUSE community recommends at the time, and use `--skip-packman` if you manage codecs yourself.

```sh
./install-opensuse.sh
```

The installer:

1. Adds Packman at priority 70, runs `zypper dist-upgrade --from packman --allow-downgrade --allow-vendor-change` to move installed packages that Packman also builds, and installs Packman's `ffmpeg` and `libavcodec-full`.
2. Installs the decode packages for the GPUs it finds: `Mesa-libva` for AMD, `intel-media-driver`, `libvpl2`, and `libmfx-gen1_2` for Intel, and `nvidia-video-G0N` when NVIDIA's driver is present.
3. Installs the build dependencies, including the FFmpeg development packages that match the FFmpeg libmpv links against, builds Spool, and installs it.

By hand, on Tumbleweed (use `openSUSE_Slowroll` or `openSUSE_Leap_16.0` in the URL on those):

```sh
# Full FFmpeg from Packman (see the note above about its end date)
sudo zypper addrepo --check --refresh --priority 70 \
    https://ftp.gwdg.de/pub/linux/misc/packman/suse/openSUSE_Tumbleweed/ packman
sudo zypper refresh
sudo zypper dist-upgrade --from packman --allow-downgrade --allow-vendor-change
sudo zypper install --from packman --allow-vendor-change ffmpeg libavcodec-full

# Build dependencies
sudo zypper install cmake gcc-c++ pkgconf-pkg-config desktop-file-utils mpv-devel libva-devel \
    qt6-base-common-devel qt6-core-devel qt6-gui-devel qt6-widgets-devel qt6-opengl-devel \
    qt6-openglwidgets-devel qt6-dbus-devel qt6-network-devel qt6-svg-devel qt6-wayland
sudo zypper install qt6-gui-private-devel wayland-devel wayland-protocols-devel   # optional: Wayland features
```

openSUSE names the FFmpeg development packages after the FFmpeg major version, and several versions can coexist. They have to match the FFmpeg that libmpv uses. `ldd "$(/sbin/ldconfig -p | awk '/libmpv\.so\.2 /{print $NF; exit}')" | grep libavcodec` prints the library version, and the FFmpeg major version is that number minus 54 (`libavcodec.so.62` is FFmpeg 8). Then:

```sh
sudo zypper install ffmpeg-8-libavcodec-devel ffmpeg-8-libavformat-devel ffmpeg-8-libavutil-devel

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
sudo cmake --install build
```

For NVIDIA, install the driver from NVIDIA's repository ([en.opensuse.org/SDB:NVIDIA_drivers](https://en.opensuse.org/SDB:NVIDIA_drivers)), reboot, and run the installer again. It installs `nvidia-video-G06` or whichever generation matches.

## NixOS

NixOS has no installer script. The repository holds a package definition (`nix/package.nix`), a flake (`flake.nix`), and a `default.nix` for use without flakes. Nix supplies the build dependencies, and the package builds against `ffmpeg-full`, nixpkgs' FFmpeg with its optional dependencies enabled, so no extra repository or setup is involved.

The package uses nixpkgs' `mpv-unwrapped`, rebuilt against `ffmpeg-full` so that Spool and libmpv use one FFmpeg. That rebuild compiles mpv once, which takes a few minutes. To use the cached mpv and the default FFmpeg (which already has x264 and x265) instead, override the input: `spool.override { ffmpeg-full = pkgs.ffmpeg; }`.

### With flakes

Try it without installing, from a checkout or straight from GitHub:

```sh
nix run github:FrostclawPlays/spool
nix run .                     # from a checkout
```

Install it into your user profile:

```sh
nix profile install github:FrostclawPlays/spool
```

Install it system-wide through your NixOS configuration. Add the input, and use either the package or the overlay:

```nix
# flake.nix
{
  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.05";
    spool.url = "github:FrostclawPlays/spool";
    spool.inputs.nixpkgs.follows = "nixpkgs";
  };
}
```

```nix
# configuration.nix (receives `inputs` through specialArgs = { inherit inputs; })
{ inputs, pkgs, ... }:
{
  environment.systemPackages = [
    inputs.spool.packages.${pkgs.stdenv.hostPlatform.system}.default
  ];
}
```

With the overlay, `pkgs.spool` exists everywhere in the configuration, and Home Manager can use it too:

```nix
{ inputs, pkgs, ... }:
{
  nixpkgs.overlays = [ inputs.spool.overlays.default ];
  environment.systemPackages = [ pkgs.spool ];
}
```

`nix develop` in a checkout gives a shell with every build dependency and `gdb`.

### Without flakes

```sh
nix-build                     # from a checkout; the binary is ./result/bin/spool
nix-env -if .                 # installs it into your user profile
```

In a NixOS configuration, point `callPackage` at the package file:

```nix
{ pkgs, ... }:
{
  environment.systemPackages = [
    (pkgs.qt6Packages.callPackage /path/to/spool/nix/package.nix { })
  ];
}
```

### Hardware decoding on NixOS

Decode drivers come from the system configuration. Spool's wrapper adds `/run/opengl-driver/lib` to the library path, which is where NixOS puts the GPU libraries.

```nix
{ pkgs, ... }:
{
  hardware.graphics.enable = true;       # Mesa: AMD UVD and VCN through VA-API

  # Intel: the iHD driver for VA-API, and the runtime for native Quick Sync
  hardware.graphics.extraPackages = with pkgs; [ intel-media-driver vpl-gpu-rt ];

  # NVIDIA: the proprietary driver provides NVDEC (libnvcuvid)
  services.xserver.videoDrivers = [ "nvidia" ];
  hardware.nvidia.open = true;           # Turing and newer; set false for older GPUs
}
```

Keep the lines for the GPUs you have. `nvidia-vaapi-driver` is not needed for Spool's NVIDIA NVDEC path, which uses NVDEC directly. After rebuilding the system, run `spool --hw-report`.

## Other distributions

Install the packages in the [requirements](#requirements) table, using your distribution's names for them, then build with CMake:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
sudo cmake --install build
```

`cmake --install` puts the binary in `<prefix>/bin`, the desktop entry in `<prefix>/share/applications`, and the icons in `<prefix>/share/icons/hicolor`. The default prefix is `/usr/local`, and `-DCMAKE_INSTALL_PREFIX=/usr` or `$HOME/.local` change it. To run Spool without installing it, use `./build/spool`.

Make sure your FFmpeg has H.264, HEVC, and AAC if you need them (`ffmpeg -hide_banner -encoders | grep libx264` prints a line on a full build), and see [HARDWARE-DECODE.md](HARDWARE-DECODE.md) for the decode libraries.

Other CMake options are in [ARCHITECTURE.md](ARCHITECTURE.md#build-options).

## Checking the installation

```sh
spool --version        # prints "Spool 1.0"
spool --hw-report      # tests each hardware decoder in layers
```

In Spool, Help > Codec and Format Support lists every decoder, container, and protocol in the FFmpeg build, and Help > Hardware Decode Check shows the same report as `--hw-report`. Open a file, choose Playback > Hardware Decoder, and read `hwdec:` in the status bar to see what decodes the picture.

## Updating and uninstalling

To update, pull the new source and run the installer again (`git pull && ./install.sh`). On NixOS, update the flake input (`nix flake update spool`) or run `nix profile upgrade spool`.

To remove a build that an installer script or `cmake --install` put on the system, run this from the source directory where you built it:

```sh
sudo xargs rm < build/install_manifest.txt
```

On NixOS, remove the line from the configuration, or run `nix profile remove spool`.

Spool's own files stay in your home folder: settings in `~/.config/Spool`, playlists and resume positions in `~/.local/share/spool`, and cover-art files in `~/.cache/Spool`. Delete them for a clean start. The installers leave the FFmpeg, driver, and repository changes in place, because other programs use them.
