# Troubleshooting

Fixes for the problems that come up most often, grouped by topic. When a file will not play, start with Help > Codec and Format Support. When a decoder misbehaves, run `spool --hw-report`. Running Spool from a terminal shows mpv's messages, and `SPOOL_MPV_LOG=v` makes them more detailed.

## Installation and build

### On Fedora, dnf cannot install ffmpeg-libs because liboapv is missing

dnf says `nothing provides liboapv.so.11()(64bit) needed by ffmpeg-libs`. RPM Fusion rebuilt `ffmpeg-libs` against a newer `openapv` than Fedora's stable repository carries. The newer build is in updates-testing, and the gap closes when it reaches stable. To proceed sooner, run `sudo dnf upgrade --refresh --enablerepo=updates-testing openapv-libs ffmpeg ffmpeg-libs` if `ffmpeg` is already installed, or `sudo dnf swap --refresh --enablerepo=updates-testing ffmpeg-free ffmpeg --allowerasing` if it is not. Read dnf's transaction first and answer no if it removes or replaces anything beyond those packages. Then run `./install-fedora.sh` again. The installer prints this advice when it detects the failure. Other missing-library errors from `ffmpeg-libs` have the same cause, and `dnf repoquery --enablerepo=updates-testing --whatprovides '<library>'` names the package to take from testing.

### The installer stops with "has no libx264"

The installed `ffmpeg` is a restricted build, or another `ffmpeg` comes first in `PATH`. `which -a ffmpeg` lists them. Reinstall the distribution's full FFmpeg: `sudo apt install --reinstall ffmpeg` on Debian and Ubuntu, `sudo pacman -S ffmpeg` on Arch, and the RPM Fusion swap in [INSTALL.md](INSTALL.md#fedora) on Fedora. On openSUSE the installer only warns, because the full build comes from the Packman repository, which ends on 31 December 2026 (see [INSTALL.md](INSTALL.md#opensuse)).

### CMake warns "Building without Wayland idle inhibition and window activation"

The warning names what is missing: Qt 6.5 or newer, the Qt private headers, `wayland-client`, `wayland-scanner`, or the `wayland-protocols` files. Install the optional Wayland packages for your distribution (the package lists in [INSTALL.md](INSTALL.md) mark them) and configure again. Ubuntu 24.04 has Qt 6.4, so its build always lacks these two features. Spool still works there: the screen saver request goes over D-Bus and window focus goes through Qt.

### Qt 6 or libmpv is too old

The installers stop before installing anything large when the release carries Qt older than 6.4 or libmpv older than 0.37, which includes Debian 12 and Ubuntu 22.04. Use a newer release, or build Qt and mpv yourself.

## Playback

### A file fails to play

The status bar shows mpv's error. Open Help > Codec and Format Support to check whether the needed decoder exists.

### A video setting seems to do nothing

The picture may not depend on it. Debanding shows on gradients, `nearest` and `bicubic_fast` only differ from `lanczos` on a picture that is scaled, the tone mapping and target peak settings matter for HDR video, and the ICC profile matters when it differs from the primaries and curve that mpv would use. An Advanced line that the report marks "saved for the next start" has no effect until Spool restarts. A control that is missing means that the installed libmpv lacks the option.

### The terminal shows `Spool: mpv rejected saved video setting`

A value that Spool saved is not valid for the libmpv that is installed now, for example after a downgrade. Spool skips that value and starts. Open Video Settings and choose another value, or use the reset button of the tab. Deleting the `[video]` group from `~/.config/Spool/Spool.conf` resets everything.

### Screenshots look different from the player

Ctrl+S uses mpv's own function, which gives the picture without the color settings. A grab of the rendered frame, which Spool uses when mpv's function fails, includes them.

### A file does not resume

It must be at least 5 minutes long, Playback > Resume Where You Left Off must be on, and the position must be at least 30 seconds in and not near the end. A renamed or moved file has no record, and a file whose size changed starts at the beginning. `~/.local/share/spool/resume.json` shows what is saved. A damaged file is replaced, with a note on the terminal.

### Entries of a saved playlist are not found

A path in the file that does not start with `/` is looked up from the folder of the playlist, so a playlist copied away from its media needs its relative paths changed to full ones.

## Hardware decoding

### Hardware decoding misbehaves, especially on systems with more than one GPU

Try the copy-back variant of the decoder, or choose Playback > Hardware Decoder > Off.

### The report says libnvcuvid.so.1 is missing

NVDEC needs the decode library that matches the loaded NVIDIA driver. [HARDWARE-DECODE.md](HARDWARE-DECODE.md#nvidia) lists the package for each distribution. After installing it, run `sudo ldconfig` and `spool --hw-report` again. A driver installed from NVIDIA's own installer places the library in a different directory than the distribution packages do, and the dynamic linker has to be able to find it.

### The report says no VA-API driver was found

Install the VA-API driver for your GPU from [HARDWARE-DECODE.md](HARDWARE-DECODE.md#packages-by-distribution) and run `vainfo`, which lists the decode profiles when the driver works. `LIBVA_DRIVER_NAME=radeonsi` (AMD) or `LIBVA_DRIVER_NAME=iHD` (Intel) forces a driver when the automatic choice picks the wrong one.

### H.264 or HEVC decodes in software on an AMD GPU

Fedora and openSUSE leave the patent-encumbered decoders out of their Mesa builds. Install the codec-complete VA-API driver: `mesa-va-drivers-freeworld` on Fedora, or Packman's Mesa on openSUSE. See [HARDWARE-DECODE.md](HARDWARE-DECODE.md#amd).

## Desktop integration

### Media keys do nothing

Run `playerctl -l` or `busctl --user list | grep mpris`. If `spool` is missing from the list, Spool has no session bus or `SPOOL_NO_MPRIS` is set. If it is listed, the desktop decides which player gets the keys, and many desktops pick the player that most recently played, so start playback in Spool first. `playerctl -p spool play-pause` tests Spool alone.

### The screen still blanks during video

Check that Playback > Keep Screen Awake During Video is on, and that the file has a video track (audio files and cover art send no request). Run `dbus-monitor --session "interface='org.freedesktop.ScreenSaver'"` while the video plays. An `Inhibit` call means Spool asked, and the desktop's settings decide the rest. A status bar message about a missing service means the session bus has none of the services Spool knows, and the compositor offered no idle-inhibit protocol either.

### The screen still blanks on sway, Hyprland, or another compositor without a D-Bus screen saver service

Spool must be built with Wayland support, which `ldd "$(command -v spool)" | grep wayland-client` shows. CMake prints a warning at build time when it left the support out. Run `WAYLAND_DEBUG=client spool video.mkv 2>&1 | grep -E 'idle_inhibit'` and look for `zwp_idle_inhibit_manager_v1` in the list of services and for a `create_inhibitor` request once the video plays. Check that the window is not minimized or on a hidden workspace.

### A second launch on Wayland marks the window urgent and does not focus it

Run `env | grep ACTIVATION` from the launcher, for example in a script it starts, to see whether it sets `XDG_ACTIVATION_TOKEN`. A token works once and soon expires. The compositor's setting decides the rest, such as `focus_on_window_activation smart` in sway and the focus stealing prevention level in KDE Plasma.

### A second launch opens a new window instead of using the running one

Look for `spool-*.sock` in `$XDG_RUNTIME_DIR`. The running copy may have been started with `--new-instance`, or under another `DISPLAY` or `WAYLAND_DISPLAY`. A launcher that adds a `DISPLAY` for Xwayland when the first copy was started without one counts as another display too. A note on the terminal says when the socket could not be made or the running copy did not answer.

## Known limitations

- Hardware-decoded screenshots with NVDEC use Spool's renderer capture, because mpv's own screenshot command cannot convert frames that stay in GPU memory.
- mpv's own screenshot does not apply the color settings from Video Settings. The renderer capture does.
- Spool does not read the display's ICC profile. A profile has to be chosen by hand.
- Audio passthrough bypasses the equalizer, and Spool does not enable passthrough.
- Spool cannot be started through D-Bus activation.
- X11's `DESKTOP_STARTUP_ID` is not handled. Wayland activation tokens are.
- The Wayland idle inhibition and activation code uses Qt's private headers, so a Qt update can need a rebuild of Spool.
- Idle inhibition does not cover X11 sessions that have only `xscreensaver` or `xset` and no desktop service.
