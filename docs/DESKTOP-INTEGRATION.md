# Desktop integration

How Spool works with the desktop around it: the screen saver, the single window, Wayland launcher tokens, MPRIS and the media keys, and the desktop entry. The sections describe Linux. [Windows](#windows) lists what Spool does there in each area.

## Screen saver and idle inhibition

While a video plays, Spool asks the desktop over D-Bus, or the Wayland compositor directly, not to start the screen saver, blank the screen, or lock it.

- It asks `org.freedesktop.ScreenSaver`, which KDE Plasma, Xfce, Cinnamon, MATE, and LXQt provide, first on `/org/freedesktop/ScreenSaver` and then on the older `/ScreenSaver`. If that service is missing, it asks GNOME's `org.gnome.SessionManager` with the idle flag. If no D-Bus service answers or there is no session bus, Spool uses the compositor's `zwp_idle_inhibit_manager_v1` protocol, which compositors such as sway, Hyprland, river, and labwc offer in place of a D-Bus service. A desktop that answers on D-Bus keeps getting its request there, even when its compositor also offers the protocol.
- The request is active when a video track that is not cover art or a still image is selected, nothing is paused, and playback has not stopped. Audio files, including those with cover pictures, send no request, so the screen blanks as usual. What a request covers beyond the screen saver, such as dimming or suspending the computer, is up to the desktop.
- Spool gives the request back one second after playback stops or pauses, so a short pause or a change from one video to the next does not release it and take it again. It also gives it back when the window closes. Both D-Bus services and the Wayland protocol drop a request when the program disappears, so a crash does not leave the screen awake. If the desktop service restarts, Spool asks again.
- Every call is asynchronous. A desktop service that is slow to answer cannot freeze the window.
- Playback > Keep Screen Awake During Video turns the request off. The choice is saved.
- With a session bus but no service that answers, and no Wayland protocol to fall back on, the status bar says so once. Without a session bus and without the protocol, nothing is said.
- The Wayland protocol ties the request to the window's surface, and by its definition the compositor honors it while the window is visible. A minimized window, or one on a workspace that is not shown, lets the screen idle. A D-Bus request does not depend on that. Qt can replace a window's surface and the platform window behind it. Spool follows both and asks again for the new surface.
- X11 sessions with only `xscreensaver` or `xset` and no desktop service are not covered.

## One window for every launch

The first copy of Spool listens on a socket named `spool-<tag>.sock` in `$XDG_RUNTIME_DIR`. The tag comes from `WAYLAND_DISPLAY` and `DISPLAY`, so a copy on another display is a separate one. A later launch connects, sends its files and options, waits up to three seconds for the running copy to confirm, and exits with status 0.

- The running copy plays the files, replacing the playlist unless `--enqueue` was given, and brings its window forward, restoring it first when it is minimized. A launch without files only brings the window forward.
- Relative paths are resolved against the directory of the launching process, and anything with `://` passes through as a URL.
- Launches at the same moment, as when a file manager starts one copy per file, are serialized by a lock file, so one becomes the copy and the others hand over to it.
- A socket left behind by a copy that crashed is replaced by the next launch. If the running copy does not answer within three seconds, as when it is frozen, the new launch prints a note and opens its own window.
- The socket needs no D-Bus, so this works on a console and with `SPOOL_NO_MPRIS=1`. The runtime directory is private to the user, and the socket accepts only that user. If the path of the runtime directory is longer than about 85 characters, the socket name does not fit, Spool prints a note, and later launches open their own windows.
- `--new-instance` skips all of this.
- On X11 with a window manager, the window is restored and focused. On Wayland, the compositor decides whether a program may take focus when it asks, and without an activation token from the launcher it may only mark the window in the task bar.

## Launcher tokens on Wayland

A launcher that starts a program on Wayland puts a token for the compositor into the `XDG_ACTIVATION_TOKEN` environment variable. The token tells the compositor that the new launch follows something the person just did, such as a click on an icon or in a file manager.

- A later launch of Spool reads the token before Qt starts, because Qt takes it for its own window and removes it. It sends the token to the running copy with the files and options. The running copy hands it to the compositor in an `xdg_activation_v1` `activate` request for its window, and then makes Qt's own request.
- What the compositor does with a valid token is its own policy. Sway marks the window urgent for every request unless `focus_on_window_activation` is `smart` or `focus`. KDE Plasma has focus stealing prevention settings. A token that is missing, invalid, or already used usually gets a mark in the task bar.
- Launchers check the `StartupNotify=true` line in the desktop entry before they make a token, and Spool's entry has it. Whether a given launcher makes one is up to the launcher. Sway's `exec` does.
- The token travels over the private socket from one launch to the other, is never printed, and is not stored. A token longer than 4096 characters is dropped.
- X11's `DESKTOP_STARTUP_ID` is not handled.

## MPRIS, media keys, and the desktop entry

This section describes Linux. Windows has no MPRIS, and its media keys are described under [Windows](#windows).

MPRIS is the D-Bus interface that Linux desktops use to control media players. Spool claims the name `org.mpris.MediaPlayer2.spool` on the session bus. GNOME, KDE Plasma, and most other desktops route the media keys, the lock screen and shell media widgets, and tools such as `playerctl` to a player through that interface, so Spool needs no key-grabbing code of its own for those.

**What other programs can do**

- Control playback: Play, Pause, PlayPause, Stop, Next, Previous, Seek, SetPosition, and OpenUri. Play after the playlist has ended starts it again from the first entry. Stop empties the playlist, the same as the S key.
- Set Volume (0 to 1.3, which is mpv's 130 percent; a muted player reports 0), Rate (0.25 to 4), and LoopStatus (None, Track, or Playlist). LoopStatus and the Playback > Repeat menu are two views of the same mpv setting, so a change on either side shows on the other. Shuffle can be read and written, and it follows Playback > Shuffle.
- Raise the window, quit, and read or set Fullscreen.
- OpenUri accepts `file`, `http`, `https`, `ftp`, `rtsp`, `rtmp`, `mms`, `udp`, `rtp`, and `srt` URIs, plays the target at once, and ignores every other scheme.
- Read PlaybackStatus, Position, the CanGoNext, CanGoPrevious, CanPlay, CanPause, and CanSeek flags, and Metadata: the track id, length, URL, title, artist, album artist, album, track number, genre, and cover art URL. A file without a title tag reports mpv's media title, which is normally the file name.
- Changes arrive as `PropertiesChanged` signals, and changes within 30 ms of each other share one signal, so a track change does not produce a burst of them. Position is not signalled while playing, as the specification asks. A seek emits `Seeked`.
- Spool implements MPRIS 2.2 without the optional TrackList and Playlists interfaces (`HasTrackList` is false).

**Media keys.** Desktops that handle the keys themselves send them to Spool over MPRIS. For keys that reach the window directly, such as on a bare X11 session, Spool also binds Play, Pause, Play/Pause, Stop, Next, and Previous, and they work while any Spool window has focus. A desktop that both sends a media key over MPRIS and delivers it to the focused window could act on it twice.

**Cover art.** Spool uses the picture embedded in the file when there is one, and otherwise an image file next to the media file whose name is `cover`, `folder`, `front`, `albumart`, `album`, `poster`, or `thumb`, or the same as the media file's own name, with a `jpg`, `jpeg`, `png`, or `webp` extension in any capitalization. Embedded pictures are written to `~/.cache/Spool/Spool/mpris-art` (under `$XDG_CACHE_HOME` when that is set) because the interface passes a file URL, and non-JPEG, non-PNG pictures are converted to PNG. Once the folder holds more than 200 pictures, the oldest are removed down to 100. The lookup runs on a worker thread, so a slow disk does not stall playback, and it applies to local files only.

**Desktop entry and icon.** `spool.desktop` carries `Icon=spool`, the list of supported MIME types, and `StartupWMClass=Spool`, so a launcher, a dock, and the shell can match a running window to its entry. `cmake --install` puts a scalable SVG and a 256 pixel PNG in the `hicolor` icon theme, and the Fedora installer refreshes the icon cache. When Spool runs from a build folder, nothing is installed and the window icon comes from a copy built into the program. The icon is an original film reel drawing made for Spool. `SupportedMimeTypes` is read from the installed `spool.desktop`, and a short built-in list covers a build folder.

**Several copies.** A second launch hands its files to the running copy, so there is one player on the bus. A copy started with `--new-instance` takes the name `org.mpris.MediaPlayer2.spool.instance<pid>`, as the specification suggests, and has its own entry in `playerctl -l`.

**Turning it off.** `SPOOL_NO_MPRIS=1` keeps the service off the bus. Without a session bus, which is the case on a bare console or in some containers, Spool starts normally and prints no warning.

Spool cannot be started by a D-Bus call, because its desktop entry has no D-Bus activation. That would need a desktop file name written as a D-Bus name, such as `org.example.Spool.desktop`, which would change the file names, the icon name, and the MPRIS `DesktopEntry` as well.

## Windows

The same four areas exist on Windows with different mechanisms. The Linux sections above do not apply there.

**Screen saver and sleep.** While a video plays, Spool calls `SetThreadExecutionState` with `ES_CONTINUOUS`, `ES_DISPLAY_REQUIRED`, and `ES_SYSTEM_REQUIRED`. Windows then keeps the display on and the computer awake, and the lock screen timer does not start. The conditions are the ones listed under [Screen saver and idle inhibition](#screen-saver-and-idle-inhibition): a video track that is not cover art is selected and nothing is paused or stopped. Spool gives the request back one second after those stop being true and when the window closes. Windows drops the request when the program exits, so a crash does not leave the computer awake. Playback > Keep Screen Awake During Video turns it off. If Windows refuses the call, the status bar says so once. Group policy can override what a program asks for.

**One window for every launch.** The first copy listens on a named pipe that has the form `spool-<tag>`. The tag comes from the user name and the Windows session number, so each person on a shared machine and each remote desktop session has a separate copy. A lock file in the temporary folder serializes launches at the same moment. A later launch connects to the pipe, sends its files and options, and exits. Before it sends them, it allows the running copy to take the foreground, which is what lets the running window come forward when a launch comes from another program. Windows can still decide to flash the task bar button in place of switching, as it does for any program. `--new-instance` skips all of this, and `--enqueue` adds to the running copy's playlist. The handoff works without D-Bus and has no Wayland token. The other rules (relative paths, URLs, three seconds to answer, and the fallback to a new window) match the Linux description.

**Media keys.** Spool registers Play/Pause, Stop, Next Track, and Previous Track with Windows through `RegisterHotKey`, and unregisters them when playback goes idle. Keep these points in mind:

- Windows gives one key to one program. If another player or a browser registered the key first, Windows keeps the key with that program, and Spool's registration of that key fails silently. Close the other program (or turn off its media key handling) and open the file in Spool again, so that Spool registers the key.
- A registered key reaches Spool whichever program is in front, including when Spool is minimized.
- While Spool is idle (no file open) the keys are not registered, so they go to whatever program would normally get them.
- Spool does not publish to the Windows media overlay (the System Media Transport Controls), so the volume flyout and the lock screen do not show the title or the cover art. There is no equivalent of `playerctl` either.

**File types and the Start menu.** The installer adds a Start menu entry and, when you choose the file type groups, registers a `Spool.Media` program ID with an Open and an Enqueue command and lists it under each extension's Open with entries. The Enqueue command is `spool.exe --enqueue "%1"`, which adds a file to the running window's playlist. The installer cannot make Spool the default program, because Windows 10 and 11 reserve that for the person. Settings > Apps > Default apps does it, as does Open with > Choose another app > Always. The installer's last page opens that Settings page. The portable zip registers nothing.

**Icons.** Windows has no icon theme, so the buttons and menus use Qt's built-in set of media icons. The program icon is built into `spool.exe`.
