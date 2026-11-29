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
EqualizerDialog - the equalizer window, its settings, and the filter chain they produce
VideoSettings -- the mpv options that were changed, and the free-form lines, kept in the settings file
VideoSettingsDialog - the window for those options; it reads every value from mpv
MprisService -- the MPRIS 2 service on the session bus, driven by the same mpv properties
PlaylistView -- the playlist panel; reports drags and drops, and changes nothing itself
PlaylistMoves - turns "these rows to this gap" into mpv's playlist-move commands
PlaylistFile -- writes saved playlists as M3U8 files and finds the saved ones
ResumeStore --- the saved position of each file, in a JSON file in the user's data folder
CoverArt ------- finds or extracts a cover picture for MprisService (libavformat)
IdleInhibitor -- asks the desktop to keep the screen awake while video plays (D-Bus, then Wayland)
WaylandBridge -- idle-inhibit and xdg-activation requests on Qt's Wayland connection
SingleInstance - hands a later launch's files to the running copy (local socket)
```

Everything the UI shows comes from mpv properties (`time-pos`, `duration`, `track-list`, `chapter-list`, `playlist`, and so on) that `MpvWidget` observes. The UI never parses media files itself, with one exception: `CoverArt` opens a local file with libavformat to extract an embedded picture. `MprisService` observes the same properties as the window and turns them into D-Bus signals, and it turns incoming calls into mpv commands. `MainWindow` decides when the screen should stay awake from the same properties (`pause`, `idle-active`, and `track-list`) and tells `IdleInhibitor`, which asks over D-Bus and falls back to `WaylandBridge`. `WaylandBridge` shares Qt's connection to the compositor through an event queue of its own, binds `zwp_idle_inhibit_manager_v1` and `xdg_activation_v1`, and follows the main window's surface. `MainWindow` gives it the launcher's token when a second launch hands over. It carries out the moves, removals, and insertions that `PlaylistView` reports by sending mpv's playlist commands, and it rebuilds the panel from mpv's `playlist` afterwards. It also tracks the file that plays for `ResumeStore`, using `time-pos`, `duration`, `path`, and the reason mpv gives when a file ends. `VideoSettingsDialog` reads each option back from mpv with `option-info` and `get_property` and changes it with `set_property`, and `MpvWidget` gives the saved options to mpv before it starts, where it can check them and report the ones that mpv refuses.

## Build options

| CMake option | Default | Effect |
| --- | --- | --- |
| `CMAKE_BUILD_TYPE` | none | Use `Release` for normal builds |
| `CMAKE_INSTALL_PREFIX` | `/usr/local` | Where `cmake --install` puts the binary, the desktop entry, and the icons |
| `SPOOL_WAYLAND` | `ON` | Builds Wayland idle inhibition and window activation when Qt 6.5 or newer with its private headers, `libwayland-client`, `wayland-scanner`, and `wayland-protocols` are found. CMake prints a warning that names whatever is missing and builds without the two features. `OFF` leaves them out on purpose. |

Qt's private headers can change with a minor Qt release, so rebuild Spool after a Qt update.
