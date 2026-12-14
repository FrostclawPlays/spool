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

## Windows

**"Windows protected your PC" when running the installer.** The installer and `spool.exe` are not code-signed, so SmartScreen has no reputation for them. Choose More info, then Run anyway. If your organization blocks unsigned programs, the portable zip may be blocked as well, and building Spool from source or asking the administrator are the options.

**Antivirus quarantines a file.** A few antivirus programs flag unsigned programs and the media libraries in them. Check that the file comes from the repository's Releases page, add an exclusion for the Spool folder, and report a false positive to the antivirus vendor.

**Nothing prints when I run `spool.exe --version` in Command Prompt or PowerShell.** `spool.exe` is a window program. Command Prompt does not wait for it, and the text can show up after the prompt returns or not at all in some terminals. Run `spool.com --version` or `spool.com --hw-report` instead. It waits, and it returns Spool's exit code.

**The installer says Spool needs 64-bit Windows 10 or Windows 11.** Spool has no 32-bit and no ARM64 build. On a Windows 11 ARM machine, the x64 build might run through Windows' emulation, but that is untested.

**Spool is not the default player.** Windows 10 and 11 do not let an installer change it. Open Settings > Apps > Default apps, choose Spool, and set the file types you want, or right-click a file, choose Open with > Choose another app, pick Spool, and choose Always. Spool appears in these lists only when the installer registered its file types. The silent install does that for every type, and the portable zip does not.

**The media keys control another program.** Windows gives each media key to one program, the first one that registers it. Close the other player or browser tab, then open a file in Spool. See [Desktop integration](DESKTOP-INTEGRATION.md#windows).

**The window opens black, or the console says it could not create the mpv OpenGL render context.** Spool needs OpenGL 3.3 or newer from the graphics driver. Virtual machines, remote desktop sessions, and Windows' Basic Display driver often do not provide it. Install the graphics driver from your GPU maker, and on a virtual machine, enable 3D acceleration. Run `spool.com --hw-report` to see which GPUs Spool found.

**Hardware decoding falls back to software.** Check that the graphics driver is current, then run `spool.com --hw-report` and read the section for your GPU. A Missing line names what failed. Switching between Direct3D 11 and DXVA2 in Playback > Hardware Decoder helps on some older GPUs and drivers. Machines with two GPUs can decode on one and render on the other, which needs a copy-back variant. See [Windows](HARDWARE-DECODE.md#windows).

**A video plays but the screen still turns off.** The setting Playback > Keep Screen Awake During Video has to be on, and a video track has to be playing. A group policy or a power plan can override what a program asks for. The status bar tells you when Windows refused the request.

**Settings and playlists.** Settings are in the registry under `HKEY_CURRENT_USER\Software\Spool`. Playlists and resume positions are in `%LOCALAPPDATA%\spool`. Deleting both resets Spool.

## Known limitations

- Hardware-decoded screenshots with NVDEC use Spool's renderer capture, because mpv's own screenshot command cannot convert frames that stay in GPU memory.
- mpv's own screenshot does not apply the color settings from Video Settings. The renderer capture does.
- Spool does not read the display's ICC profile. A profile has to be chosen by hand.
- Audio passthrough bypasses the equalizer, and Spool does not enable passthrough.
- Spool cannot be started through D-Bus activation.
- X11's `DESKTOP_STARTUP_ID` is not handled. Wayland activation tokens are.
- The Wayland idle inhibition and activation code uses Qt's private headers, so a Qt update can need a rebuild of Spool.
- Idle inhibition does not cover X11 sessions that have only `xscreensaver` or `xset` and no desktop service.
- Windows: unsigned binaries, so SmartScreen can warn on the first run. There is no Windows ARM64 build, and no integration with the Windows media overlay (System Media Transport Controls).
- Windows: settings are stored in the registry under `HKEY_CURRENT_USER\Software\Spool`, so the portable zip does not keep them next to the program.
