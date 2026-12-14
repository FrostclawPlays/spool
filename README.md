# Spool

[![Build](https://github.com/FrostclawPlays/spool/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/FrostclawPlays/spool/actions/workflows/build.yml) [![Windows](https://github.com/FrostclawPlays/spool/actions/workflows/windows.yml/badge.svg?branch=main)](https://github.com/FrostclawPlays/spool/actions/workflows/windows.yml)

A multimedia player for Linux and Windows, built with Qt 6, libmpv, and FFmpeg.

![Spool playing a video with the playlist panel open](docs/images/spool-main.png)

*Spool 1.0 on Linux playing a generated test video, with the playlist panel open. Captured on a headless X display, so the window has Qt's default style and no title bar. On your desktop it follows your own theme.*

Spool is a desktop media player for Linux and Windows 10 and 11, written in C++ with Qt 6 Widgets. It embeds libmpv, mpv's playback engine, which demuxes and decodes through FFmpeg. Spool plays whatever the FFmpeg on your system can play (on Windows, the FFmpeg that comes in the package), and it contains no codec code of its own. What it supplies is the interface, the playlist, the controls, the integration with the desktop, and two diagnostic windows that report what the installed FFmpeg build and the graphics hardware can decode.

It has a conventional menu bar, seek bar, playlist, and status bar, and it is meant to be a general-purpose player for video and audio files from a local disk or from the network.

## Why Spool exists

The design goals:

1. **Play every open format.** AV1, VP8, VP9, Theora, Dirac, FFV1, Opus, Vorbis, FLAC, and the other royalty-free and openly specified formats play out of the box, in Matroska, WebM, Ogg, MP4, AVI, MPEG-TS, and every other container FFmpeg knows. A built-in check confirms 37 of them against the FFmpeg libraries on your machine.
2. **Get the full FFmpeg on every supported system.** Some distributions ship an FFmpeg without H.264, HEVC, or AAC. The Linux installers detect this and set up a complete build (RPM Fusion on Fedora, Packman on openSUSE), or confirm that the distribution's own is complete (Debian, Ubuntu, Arch). On NixOS the package builds against `ffmpeg-full`. The Windows package carries MSYS2's full FFmpeg.
3. **Use the GPU, and show whether it works.** Hardware decoding through NVIDIA NVDEC, AMD UVD and VCN (VA-API on Linux, Direct3D 11 on Windows), and Intel Quick Sync is a menu choice. The Hardware Decode Check reports, layer by layer, which pieces are in place on your machine, so a missing driver package shows up as a named line in the report.
4. **Behave like a desktop application.** Media keys work (through MPRIS and `playerctl` on Linux, through registered keys on Windows), the screen saver stays off during playback, a second launch hands its files to the running window, and settings persist.

## Features

**Playback**

- Every audio and video format that the installed FFmpeg supports.
- Network playback (HTTP, HTTPS, RTSP, and the other protocols FFmpeg provides) through Open URL.
- Seek bar with click-to-jump, volume up to 130 percent, mute, and playback speed from 0.25x to 4x.
- Fullscreen with auto-hiding controls and cursor, and a status bar with the container, video codec, resolution, audio codec, and active hardware decoder.
- Audio and subtitle track menus, external subtitle loading, and automatic discovery of subtitle files next to the video.
- Chapter list, chapter ticks on the seek bar, and previous and next chapter keys.
- A-B loop, frame-by-frame stepping, and PNG screenshots with or without subtitles.
- A ten-band equalizer with a preamp and presets, plus audio delay and subtitle delay.
- Video settings for mpv's scaling filters, debanding, display primaries, transfer curve, peak brightness, HDR tone mapping, gamut mapping, and ICC profile, with a tab that takes any other mpv option.

**Playlists**

- Playlist panel with drag and drop of files from a file manager, reordering by dragging or with Alt+Up and Alt+Down, and a context menu.
- Saved playlists in M3U8 format. Spool also opens `.m3u`, `.m3u8`, and `.pls` files.
- Resume: opening a file again carries on where playback stopped, for files of five minutes or more.
- Shuffle that puts the playlist in random order and can put it back, and a Repeat menu with Off, Repeat File, and Repeat Playlist.

**Desktop integration**

- Linux: MPRIS 2, so media keys, shell media controls, and `playerctl` work with Spool. It publishes the title, artist, album, and cover art, and accepts seeking, volume, speed, repeat, and shuffle from outside.
- Windows: the Play/Pause, Stop, Next, and Previous media keys, registered while a file is open. Spool does not publish to the Windows media overlay.
- Screen saver and idle inhibition while a video plays. On Linux this goes over D-Bus first and then through the Wayland compositor's idle-inhibit protocol, and on Windows through `SetThreadExecutionState`.
- One window for every launch: `spool file.mkv` while Spool is running plays the file in that window, brings it forward, and exits. On Wayland, the launcher's activation token goes along so the compositor can focus the window.
- A desktop entry with MIME types and an icon on Linux. On Windows, the installer adds a Start menu entry and registers Spool for video and audio file types.

**Hardware decoding and diagnostics**

- Hardware decoder menu: automatic, NVIDIA NVDEC, Intel Quick Sync, and either VA-API and VDPAU (Linux) or Direct3D 11 and DXVA2 (Windows, which covers AMD UVD and VCN), each with a copy-back variant where it applies, plus software decoding. A status-bar warning appears when a chosen decoder falls back to software.
- Hardware Decode Check (Help menu, or `spool --hw-report` in a terminal) that tests the FFmpeg build, libmpv, driver libraries, and GPUs for each decoder.
- Help > Codec and Format Support lists every decoder, container, and protocol in the FFmpeg build. The file dialog's filter comes from FFmpeg's demuxer extension lists.

Spool remembers the window size, volume, last folder, hardware decoder choice, equalizer settings, screen-awake and resume settings, and video settings between runs.

| | |
| --- | --- |
| ![Video Settings: scaling filters and processing options](docs/images/spool-video-settings.png) | ![Codec and Format Support: open formats checked against the FFmpeg build](docs/images/spool-codecs.png) |
| *Video Settings* | *Codec and Format Support* |

## Installation

### Windows 10 and 11

Download `Spool-<version>-windows-x64-setup.exe` (an installer) or `Spool-<version>-windows-x64-portable.zip` from the repository's Releases page. Both carry Qt, libmpv, and a full FFmpeg, so there is nothing else to install. Keep these points in mind:

- **The files are not code-signed.** Windows SmartScreen can show "Windows protected your PC". Choose More info, then Run anyway. The workflow that builds the files is in the repository.
- **Windows asks you to choose the default player.** An installer cannot change it on Windows 10 or 11. The last page of the installer opens Settings > Default apps for you.
- **Use `spool.com` in a terminal.** `spool.exe` is a window program, and `spool.com` runs it with its output and exit code attached to the terminal. `spool.com --hw-report` prints the hardware decode report.
- **Testing status.** The Windows version was written and compile-checked without a Windows machine. A GitHub Actions workflow builds it and runs the installer, update, and uninstall paths on a Windows runner, but those runners have no GPU and no screen. Playback on a monitor, hardware decoding, and the media keys still need testing on real machines, and reports are welcome.

[docs/INSTALL.md](docs/INSTALL.md#windows-10-and-11) covers silent installs, what the package contains, building it from source, and what differs from Linux.

### Linux

Spool is built from source. Clone the repository and run the installer. It detects your distribution, installs a full FFmpeg, the GPU decode packages for the graphics hardware it finds, and the build dependencies, then builds and installs Spool under `/usr/local`:

```sh
git clone https://github.com/FrostclawPlays/spool.git
cd spool
./install.sh --dry-run    # shows the commands that need root, changes nothing
./install.sh
```

| Distribution | Releases | Installer |
| --- | --- | --- |
| Debian, Ubuntu, Linux Mint, Pop!_OS, and derivatives | Debian 13, Ubuntu 24.04, and newer | `install-debian.sh` |
| Fedora | Current releases | `install-fedora.sh` (RPM Fusion's full FFmpeg) |
| Arch Linux, Manjaro, EndeavourOS, and derivatives | Rolling | `install-arch.sh` |
| openSUSE | Tumbleweed, Slowroll, Leap 16 | `install-opensuse.sh` (Packman's full FFmpeg) |
| NixOS | nixos-26.05 | `nix profile install github:FrostclawPlays/spool`, or the flake in your configuration |

[docs/INSTALL.md](docs/INSTALL.md) has the details for each distribution: what the installer does, every package by hand, GPU driver setup, NixOS configuration, and how to uninstall.

Two things to know before you start:

- **Packman ends on 31 December 2026.** openSUSE's own FFmpeg omits H.264, HEVC, and AAC, and the Packman repository is where the installer gets a full build. Its maintainers have announced that the project ends on that date. After it, openSUSE users get a restricted FFmpeg unless they have another source. Details are in [docs/INSTALL.md](docs/INSTALL.md#opensuse).
- **Not every installer has run on its distribution yet.** The Fedora installer ran on Fedora 44 and the Debian installer completed a full install in a clean Ubuntu 24.04 container. The Arch, openSUSE, and Debian 13 package names were checked against the distributions' package listings, and the installers' logic was exercised against simulated package managers. The NixOS package evaluates but has not been built. A failure on any of these is a bug worth reporting.

Requirements, if you build by hand on Linux: CMake 3.21, a C++17 compiler, Qt 6.4 or newer, libmpv 0.37 or newer with its headers, and the FFmpeg development libraries. Qt 6.5 or newer adds Wayland idle inhibition, window activation, and hardware decoding interop.

## Using Spool

```sh
spool                        # opens the window; File > Open Files (Ctrl+O) chooses media
spool movie.mkv              # plays a file
spool --enqueue song.flac    # adds a file to the running window's playlist
spool --hw-report            # prints the hardware decode report and exits
```

On Windows, run the same commands with `spool.com` in a terminal. Starting `spool.exe` from the Start menu or a file's Open with menu needs no terminal.

| Key | Action |
| --- | --- |
| Space | Play or pause |
| Left, Right | Seek 5 seconds |
| Up, Down, mouse wheel | Volume |
| F, F11, double-click | Fullscreen |
| Ctrl+O, Ctrl+U | Open files, open URL |
| Ctrl+L | Show or hide the playlist |
| Ctrl+, | Video Settings |
| Ctrl+I | Codec and Format Support |

The [user guide](docs/USER-GUIDE.md) has the full key list and covers chapters, A-B loops, the equalizer, video settings, playlists, shuffle, and resume.

## Hardware video decoding

| GPU | Decoder | Where to choose it |
| --- | --- | --- |
| NVIDIA | NVDEC | Playback > Hardware Decoder > NVIDIA NVDEC |
| AMD (GCN to Vega) | UVD, through VA-API (Linux) or Direct3D 11 (Windows) | Playback > Hardware Decoder > VA-API or Direct3D 11 |
| AMD (Raven, RDNA, and newer) | VCN, through VA-API (Linux) or Direct3D 11 (Windows) | Playback > Hardware Decoder > VA-API or Direct3D 11 |
| Intel | Quick Sync, native or through VA-API (Linux) or Direct3D 11 (Windows) | Playback > Hardware Decoder > Intel Quick Sync, VA-API, or Direct3D 11 |

The default, Automatic, lets mpv pick. Choosing a decoder does not force it: when the GPU or driver cannot decode a file, mpv falls back to software and Spool shows a warning in the status bar. On Linux, the installers add the user-space decode packages for AMD and Intel GPUs. They add the NVIDIA decode library only when NVIDIA's proprietary driver is already loaded, because the driver itself is a larger decision than a media player should make for you. On Windows, the graphics driver from your GPU maker or Windows Update already provides everything.

On Linux, hardware decoding has been exercised on NVIDIA NVDEC. The AMD and Intel paths use the same libmpv and FFmpeg code that other VA-API players use, and the Hardware Decode Check tests them, but they have had less hardware testing. The Windows paths (Direct3D 11, DXVA2, NVDEC, and Quick Sync) have not run on a GPU yet. Reports from AMD and Intel machines are welcome. See [docs/HARDWARE-DECODE.md](docs/HARDWARE-DECODE.md) for the packages on each distribution, what Verified, Not verified, and Missing mean, and machines with more than one GPU.

## How Spool compares

Spool's playback quality and format support come from libmpv and FFmpeg, so for the same file and the same options they match what the `mpv` command produces. Spool puts mpv's engine in a graphical player with a playlist, desktop integration, and a way to check your codec and GPU setup.

Differences from running `mpv` directly:

- Spool reads its options from the Video Settings window and from `SPOOL_MPV_OPTIONS`. It does not read `mpv.conf`. Any mpv option still works through the Advanced tab.
- The default value of an mpv option follows the installed libmpv, which can differ from the command-line player's configuration.
- Spool is a windowed application with menus, and it has no scripting layer of its own.

Spool is also not a music library manager or a transcoder, and it does not play DRM-protected streams.

## Documentation

| Page | Contents |
| --- | --- |
| [docs/INSTALL.md](docs/INSTALL.md) | Installation on Windows, Debian, Ubuntu, Fedora, Arch, openSUSE, and NixOS, and on other distributions |
| [docs/USER-GUIDE.md](docs/USER-GUIDE.md) | Command line, keyboard shortcuts, and every group of controls |
| [docs/HARDWARE-DECODE.md](docs/HARDWARE-DECODE.md) | GPU packages per distribution, the Windows decoders, the Hardware Decode Check, and multi-GPU machines |
| [docs/CODECS.md](docs/CODECS.md) | What Spool can play and how each distribution's FFmpeg compares |
| [docs/DESKTOP-INTEGRATION.md](docs/DESKTOP-INTEGRATION.md) | MPRIS, Windows media keys, idle inhibition, single window, Wayland launcher tokens |
| [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md) | Fixes for common problems and the known limitations |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | Source layout and build options |

## Contributing

Bug reports, patches, and reports from distributions the installers have not run on are welcome. [CONTRIBUTING.md](CONTRIBUTING.md) explains how to build, what to include in a bug report, and what a good pull request looks like.

## License

Spool is licensed under the GNU General Public License, version 3 or later. See [LICENSE](LICENSE).

Spool links against Qt 6, libmpv, and FFmpeg, which are separate projects under their own licenses. The source repository does not include their code. The Windows installer and zip do carry built copies of those libraries from the MSYS2 project, and `NOTICE.txt` and `COMPONENTS.txt` in the package name each library, its license, and where its source is. The Linux builds use the libraries your distribution provides.
