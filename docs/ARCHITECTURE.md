# Architecture

How the source is organized. This page is for contributors and for anyone curious about how the pieces fit together.

## Source layout

```
MainWindow ---- controls, menus, playlist and chapter docks, fullscreen logic
   |
MpvWidget ----- QOpenGLWidget that owns the libmpv handle and the OpenGL render context
   |              properties flow in as signals, commands flow out as strings
libmpv -------- playback engine, A/V sync, subtitles, hardware decoding
   |
FFmpeg -------- libavformat (containers, protocols) and libavcodec (decoders)

FFmpegInfo ---- queries the FFmpeg libraries directly (decoders, demuxers, protocols)
CodecDialog --- presents those queries
HwProbe ------- tests each hardware decoder in layers for the hardware decode report
               (HwProbe.cpp on Linux, HwProbeWin.cpp on Windows; HwProbeShared holds the common checks and the text output)
EqualizerDialog - the equalizer window, its settings, and the filter chain they produce
VideoSettings -- the mpv options that were changed, and the free-form lines, kept in the settings file
VideoSettingsDialog - the window for those options; it reads every value from mpv
MprisService -- the MPRIS 2 service on the session bus, driven by the same mpv properties (Linux)
MediaKeys ----- the Play/Pause, Stop, Next, and Previous keys through RegisterHotKey (Windows)
PlaylistView -- the playlist panel; reports drags and drops, and changes nothing itself
PlaylistMoves - turns "these rows to this gap" into mpv's playlist-move commands
PlaylistFile -- writes saved playlists as M3U8 files and finds the saved ones
ResumeStore --- the saved position of each file, in a JSON file in the user's data folder
CoverArt ------- finds or extracts a cover picture for MprisService (libavformat; Linux)
IdleInhibitor -- asks the system to keep the screen awake while video plays: D-Bus, then Wayland on
               Linux (IdleInhibitor.cpp), SetThreadExecutionState on Windows (IdleInhibitorWin.cpp)
WaylandBridge -- idle-inhibit and xdg-activation requests on Qt's Wayland connection (Linux)
SingleInstance - hands a later launch's files to the running copy (local socket, or a named pipe on Windows)
```

Everything the UI shows comes from mpv properties (`time-pos`, `duration`, `track-list`, `chapter-list`, `playlist`, and so on) that `MpvWidget` observes. The UI never parses media files itself, with one exception: `CoverArt` opens a local file with libavformat to extract an embedded picture. `MprisService` observes the same properties as the window and turns them into D-Bus signals, and it turns incoming calls into mpv commands. `MainWindow` decides when the screen should stay awake from the same properties (`pause`, `idle-active`, and `track-list`) and tells `IdleInhibitor`, which asks over D-Bus and falls back to `WaylandBridge`. `WaylandBridge` shares Qt's connection to the compositor through an event queue of its own, binds `zwp_idle_inhibit_manager_v1` and `xdg_activation_v1`, and follows the main window's surface. `MainWindow` gives it the launcher's token when a second launch hands over. It carries out the moves, removals, and insertions that `PlaylistView` reports by sending mpv's playlist commands, and it rebuilds the panel from mpv's `playlist` afterwards. It also tracks the file that plays for `ResumeStore`, using `time-pos`, `duration`, `path`, and the reason mpv gives when a file ends. `VideoSettingsDialog` reads each option back from mpv with `option-info` and `get_property` and changes it with `set_property`, and `MpvWidget` gives the saved options to mpv before it starts, where it can check them and report the ones that mpv refuses.

## Platform split

One source tree builds on both systems. `CMakeLists.txt` picks the platform files, and the shared classes (`MainWindow`, `MpvWidget`, `SingleInstance`, `HwReport`) hold a few `#ifdef Q_OS_WIN` blocks where the platforms differ.

| Area | Linux | Windows |
| --- | --- | --- |
| Desktop integration | `MprisService`, `CoverArt`, Qt D-Bus | `MediaKeys` |
| Keeping the screen awake | `IdleInhibitor.cpp` (D-Bus, `WaylandBridge`) | `IdleInhibitorWin.cpp` (`SetThreadExecutionState`) |
| Hardware report | `HwProbe.cpp` (VA-API, VDPAU, `/sys`) | `HwProbeWin.cpp` (DXGI, Direct3D 11 video decode, `nvcuda.dll`) |
| Single instance socket | Unix socket in `$XDG_RUNTIME_DIR` | Named pipe `spool-<tag>` |
| Settings | INI file in `~/.config/Spool` | Registry, `HKEY_CURRENT_USER\Software\Spool` |
| Windowing code in `MpvWidget` | X11 and Wayland display handles for hardware interop | None. mpv uses the OpenGL context's own handles. |

The `HwProbe::Report` and its text output are the same on both, so the dialog and `--hw-report` do not change. The Windows executable is a GUI-subsystem program, which `main.cpp` compensates for by attaching to the parent console for `--version`, `--help`, and `--hw-report`. `packaging/windows/console.c` builds `spool.com`, a small console program that starts `spool.exe` and waits for it.

## Windows packaging

`packaging/windows/` holds everything that is specific to the Windows package:

| File | Purpose |
| --- | --- |
| `build-windows.sh` | Builds, collects the libraries, and makes the zip and the installer. Runs in an MSYS2 UCRT64 shell. |
| `collect-dlls.py` | Reads the import tables of the program and the Qt plugins, and copies every DLL they need from MSYS2. |
| `make-file-lists.py` | Writes the install and uninstall lists for the installer from the program folder. |
| `spool.nsi` | The NSIS installer script. |
| `spool.rc.in`, `spool.manifest`, `spool.ico` | The icon, version information, and manifest of `spool.exe`. |
| `console.c` | The `spool.com` console wrapper. |
| `NOTICE.txt` | License notice that goes into the package. |

`.github/workflows/windows.yml` runs `build-windows.sh` on a Windows runner, tests the program folder and the installer, uploads the two files as artifacts, and attaches them to a release when a `v*` tag is pushed.

## Build options

| CMake option | Default | Effect |
| --- | --- | --- |
| `CMAKE_BUILD_TYPE` | none | Use `Release` for normal builds |
| `CMAKE_INSTALL_PREFIX` | `/usr/local` | Where `cmake --install` puts the binary, the desktop entry, and the icons |
| `SPOOL_WAYLAND` | `ON` | Linux only. Builds Wayland idle inhibition and window activation when Qt 6.5 or newer with its private headers, `libwayland-client`, `wayland-scanner`, and `wayland-protocols` are found. CMake prints a warning that names whatever is missing and builds without the two features. `OFF` leaves them out on purpose. |

Qt's private headers can change with a minor Qt release, so rebuild Spool after a Qt update.
