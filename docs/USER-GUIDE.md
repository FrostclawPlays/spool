# User guide

How to use Spool: the command line, the keyboard, and each group of controls. For installation see [INSTALL.md](INSTALL.md). For the integration with the desktop (media keys, screen saver, single window), see [DESKTOP-INTEGRATION.md](DESKTOP-INTEGRATION.md).

## Starting Spool

`spool [media...]` accepts files, folders, and URLs. Three options change what a launch does:

- `--enqueue` adds the files to the playlist of the running Spool instead of replacing it.
- `--shuffle` turns Shuffle on before the files open.
- `--new-instance` starts a separate copy and does not hand anything to a running one.

`spool --hw-report` prints the hardware decode report, and `spool --version` prints the version.

On Windows, start these from Command Prompt or PowerShell with `spool.com` in place of `spool`, for example `spool.com --hw-report`. `spool.exe` is a window program, and a terminal does not wait for it or show its text. Opening a file works with either one, and so does the Start menu, the Open with menu in the file manager, and a double-click once Spool is the default player for that type. The installer does not put the program folder on the `PATH`. Add `C:\Program Files\Spool` to it if you want to type `spool` in a terminal.

## Keyboard shortcuts

| Key | Action |
| --- | --- |
| Space | Play or pause |
| Left, Right | Seek 5 seconds |
| Shift+Left, Shift+Right | Seek 30 seconds |
| . and , | Next frame and previous frame |
| L | A-B loop: mark the start, mark the end, then clear |
| Shift+L | Cancel the A-B loop |
| Ctrl+S | Save a screenshot |
| Ctrl+Shift+S | Save a screenshot without subtitles |
| Ctrl+Left, Ctrl+Right | Previous or next playlist entry |
| Ctrl+Home | Restart the file from the beginning |
| Alt+Up, Alt+Down | Move the selected playlist rows up or down one place (the playlist has focus) |
| Delete | Remove the selected playlist rows (the playlist has focus) |
| PgUp, PgDown | Previous or next chapter |
| Up, Down, mouse wheel | Volume |
| M | Mute |
| [ and ] | Slower and faster by 0.25x |
| Backspace | Normal speed |
| A | Cycle audio track |
| J | Cycle subtitle track |
| Ctrl+-, Ctrl++ | Audio 0.1 s earlier, audio 0.1 s later (Ctrl+= also works for later) |
| Z, X | Subtitles 0.1 s earlier, subtitles 0.1 s later |
| Ctrl+E | Open the equalizer |
| Ctrl+Shift+E | Turn the equalizer on or off |
| Ctrl+, | Video Settings |
| F, F11, double-click | Fullscreen (Esc leaves it) |
| S | Stop (also clears the playlist) |
| Ctrl+O | Open files |
| Ctrl+Shift+O | Add files to the playlist |
| Ctrl+U | Open URL |
| Ctrl+H | Shuffle on or off |
| Ctrl+L | Show or hide the playlist |
| Ctrl+Shift+C | Show or hide the chapter list |
| Ctrl+I | Codec and Format Support |
| Ctrl+Q | Quit |
| Play, Pause, Play/Pause, Stop, Next, and Previous media keys | The matching action while a Spool window has focus. See [Desktop integration](DESKTOP-INTEGRATION.md#mpris-media-keys-and-the-desktop-entry) for keys handled by the desktop. |

While the playlist or the chapter list has keyboard focus (after you click in it), Up, Down, Home, and End move its selection instead of changing the volume. Click the video to give those keys back to the volume.

## Chapters

Spool shows whatever chapters mpv reports for the file. Files without chapters leave the Chapters menu empty and the chapter keys do nothing.

- **Chapter list.** View > Chapter List (Ctrl+Shift+C) opens a panel with each chapter's start time and title, sharing a tab bar with the playlist. Double-click a chapter, or select it and press Enter, to jump to it. The current chapter is shown in bold and follows playback.
- **Chapters menu.** Previous Chapter, Next Chapter, and the first 25 chapters with a check mark on the current one. The chapter list has the full set.
- **Seek bar.** A thin tick marks the start of each chapter that begins after the first half second.
- **Status bar.** "Chapter 3 of 12: Title" appears while a chapter is playing. A chapter without a title is called "Chapter N".
- **Previous Chapter** goes back to the start of the current chapter when playback is more than 3 seconds into it, and to the chapter before when it is not, so pressing it twice in a row moves back one chapter. **Next Chapter** on the last chapter does nothing, so it never skips to the next file in the playlist.
- PgUp is previous and PgDown is next, which is the reverse of mpv's default bindings.
- Times in the list are rounded down to whole seconds, with 0.1 seconds of allowance for the small offset that many files have between the authored chapter time and the first timestamp in the file.

## A-B loop, frame step, and screenshots

**A-B loop.** Press L at the point where the loop should start, press L again where it should end, and playback repeats between the two points. A third press of L clears the loop, and Shift+L cancels it at any stage. The Playback menu entry says what the next press of L does.

- The seek bar shows an amber band between the two points, and the status bar shows their times to a tenth of a second.
- If you mark the end before the start, Spool swaps the two points so the loop covers the stretch between them. An end less than 0.1 seconds after the start is refused.
- With only a start marked, playback continues to the end of the file as usual.
- Loop points belong to one file. They are cleared when another file loads or playback stops.
- Seeking past the end point, for example by clicking the seek bar, does not loop. The loop resumes once playback is back between the points.

**Frame step.** `.` moves one frame forward and `,` one frame back. Playback pauses after a step, so stepping from a playing video freezes it on that frame. Stepping back is done by seeking, so it can be slower than stepping forward on some formats.

**Screenshots.** Ctrl+S saves the current frame as a PNG at the video's own resolution, with subtitles drawn if they are showing. Ctrl+Shift+S saves it without subtitles.

- Files go to a `Spool` folder inside your Pictures folder, for example `~/Pictures/Spool`, and are named `<video name>_<hh-mm-ss.mmm>.png`. A counter is added when the name is already taken, so a screenshot never replaces an earlier one. Playback > Open Screenshot Folder opens the folder in your file manager.
- The status bar confirms each screenshot. In fullscreen, where the status bar is hidden, a short message appears in the top left corner for a couple of seconds. Spool draws it, and it never ends up in a screenshot.
- If a screenshot cannot be written, Spool says so and logs the reason on standard error.
- Spool asks mpv to take the screenshot first. mpv's own function does not apply the color settings from Video Settings.
- Some hardware-decoded frames cannot be converted by mpv's screenshot command. With NVDEC, for example, the frame stays in GPU memory and mpv's log shows `Input image format cuda not supported by libswscale`. When mpv's command fails, Spool captures the frame through the renderer that draws the video on screen, which handles those frames. It remembers which hardware decoder needed this and goes straight to its own capture while that decoder is in use. The renderer capture includes the effect of the target transfer curve, the ICC profile, the output levels, and the target peak brightness from Video Settings.
- If a hardware-decoded screenshot still fails, run Spool from a terminal and read the lines around `Error writing screenshot!`, or switch Playback > Hardware Decoder to Off or to the copy-back variant.

## Equalizer, audio delay, and subtitle delay

**Equalizer.** Audio > Equalizer... (Ctrl+E) opens a window with a preamp and ten band sliders at 31 Hz, 62 Hz, 125 Hz, 250 Hz, 500 Hz, 1 kHz, 2 kHz, 4 kHz, 8 kHz, and 16 kHz. Every slider runs from -12 to +12 dB. Audio > Equalizer On (Ctrl+Shift+E) switches it on and off without opening the window.

- Presets are Flat, Bass boost, Bass reduction, Treble boost, Treble reduction, Voice, Rock, Pop, Classical, and Loudness. The preset box reads Custom when the sliders match none of them. Reset sets the preamp and every band to 0 dB.
- Moving a slider or choosing a preset turns the equalizer on. Changes reach mpv about 80 ms after the last movement, so dragging a slider does not rebuild the filter many times a second.
- Boosting raises the level and can clip. The preamp lowers the level before the bands, and the presets that boost come with a lower preamp. Lower it yourself when you boost bands by hand.
- Each band is one octave wide, as in a typical graphic equalizer. Neighbouring bands overlap, so two adjacent boosts add up to more than either alone.
- The equalizer is a chain of FFmpeg `volume` and `equalizer` filters inside mpv. Spool installs it under the label `spoolEq` and leaves every other audio filter alone, including an `af` passed through `SPOOL_MPV_OPTIONS`.
- FFmpeg rejects bands at or above half the sample rate, so Spool leaves them out. With 8 kHz audio, for example, the 8 kHz and 16 kHz bands do nothing. mpv can log `Invalid frequency and/or width!` at the start of such a file, because the chain from the previous file stays in place until Spool reads the new sample rate. The sound is unaffected.
- The settings are saved when they change and restored at the next start.
- The equalizer processes everything mpv decodes. Audio sent to a receiver as a bitstream (S/PDIF or HDMI passthrough) bypasses it, and Spool does not enable passthrough.

**Audio delay.** A positive value plays the audio later, a negative value earlier. Ctrl+- moves it 0.1 s earlier and Ctrl++ (or Ctrl+=) 0.1 s later. Audio > Audio Delay has the same two steps, Set Delay..., which takes a value to the millisecond, and Reset Delay. The range is -10 to +10 seconds.

**Subtitle delay.** A positive value shows the subtitles later, a negative value earlier. Z moves them 0.1 s earlier and X 0.1 s later. Subtitles > Subtitle Delay has the same steps, Set Delay..., and Reset Delay. The range is -3600 to +3600 seconds, because a subtitle file cut for another edition of a film can be minutes out.

- A delay that is not zero shows in the status bar and in the menu title, for example `Subtitle Delay (+0.3 s)`. In fullscreen, each change appears for a moment in the top left corner.
- Delays belong to one file. mpv would carry them over to the next file in the playlist, so Spool resets both to zero when a file loads.

## Video settings

Playback > Video Settings (Ctrl+,) opens a window with three tabs. It stays open beside the player, so a change can be judged on the picture that plays. Every change goes to mpv at once, which redraws a paused frame too, and is saved for the next start.

**Scaling.** Upscaling, downscaling, and chroma upscaling filters, from `bilinear` and `nearest` up to the `ewa_lanczos` family, with checkboxes for correct downscaling, downscaling in linear light, upscaling with a sigmoid curve, and debanding, and an anti-ringing strength. "Same as upscaling" for the downscaling and chroma filters means an empty value, which makes mpv use the upscaling filter.

**Color.** The primaries, transfer curve, and peak brightness of the screen that the picture is converted for, the output levels (limited or full), the tone mapping method and peak detection for HDR video, the gamut mapping mode, and an ICC profile with a rendering intent. Spool does not read the display's own profile, so a profile file must be chosen by hand, for example one that calibration software wrote. Spool checks that the file carries the `acsp` signature of an ICC profile before it gives it to mpv, and mpv reports any problem it finds inside.

**Advanced.** Any other mpv option, one per line, in the style of `mpv.conf`. The forms `option=value`, `--option=value`, `option` (meaning `yes`), and `no-option` work, a value may be wrapped in double quotes, and a line that starts with `#` is a comment. `profile=high-quality` switches on mpv's quality preset. Apply sends the lines to mpv, and the box below it reports what happened to each line: applied, rejected by mpv with its reason, or saved for the next start because mpv refused the value for now. mpv accepts a few options while it runs and reads them at startup, so a line that the report marks as applied can still need a restart to have an effect. Removing a line puts the option back to the choice on the other tabs, or to mpv's default. A removed `profile` line takes effect at the next start.

- The controls show what mpv has now, read again each time the window opens or a change is made. An option that was set from the Advanced tab or from `SPOOL_MPV_OPTIONS` shows its value on the tabs too.
- The entry that mpv uses by default is marked "(default)". Choosing it removes the saved override, so an option left at the default follows the default of the installed libmpv. That default can differ from the command-line `mpv`, because libmpv does not read `mpv.conf`. For example, libmpv's default upscaling filter is `lanczos` and its default downscaling filter is `hermite`.
- Each of the Scaling and Color tabs has a button that resets its options to mpv's defaults.
- The lists of filters and other choices are checked against the installed libmpv. A value that this libmpv does not know is left out, and a control for an option that it does not have is not shown, so the lists can differ between libmpv versions.
- Spool keeps these options for itself, and a line for one of them on the Advanced tab is reported as not used: `vo`, `wid`, `force-window`, `idle`, `keep-open`, `input-default-bindings`, and `input-vo-keyboard`, because the video surface and the menus rely on them, and `hwdec`, which Playback > Hardware Decoder sets.
- The order at startup is the choices on the Scaling and Color tabs, then the lines on the Advanced tab, then `SPOOL_MPV_OPTIONS`. A later value replaces an earlier one, so the environment variable wins.
- The settings are in Spool's settings file, `~/.config/Spool/Spool.conf` (under `XDG_CONFIG_HOME`), in the `[video]` group. The group is removed when everything is at its default.
- Options that depend on display timing, such as `interpolation` and `video-sync`, have no controls. The Advanced tab takes them.

## Playlist, saved playlists, and resume

**Reordering the playlist.** mpv owns the playlist, and every change goes through its `playlist-move` and `playlist-remove` commands. The panel is rebuilt from mpv afterwards, so it always shows what mpv has.

- Drag a row, or several selected rows (Ctrl-click and Shift-click select more than one), to a new place. A line shows where they will land, and dragging near the top or bottom edge scrolls a long list. The rows keep their order and land next to each other.
- Alt+Up and Alt+Down move the selected rows by one place. Selected rows that were apart come together at the place they move to.
- Right-click offers Play, Move Up, Move Down, Move to Top, Move to Bottom, Remove, and Save Playlist As. Delete removes the selected rows, or the current one when none is selected.
- Files dragged from a file manager into the panel go in at the line. On an empty playlist they start playing, and on the video area they replace the playlist. A folder or a playlist file added to a list that has entries stays one entry until its turn comes, because mpv expands it then.
- The entry that plays keeps playing when it is moved, and its row follows it.
- With Shuffle on, a move you make by hand ends the shuffle that Shuffle off could undo, so turning Shuffle off keeps the order you made.

**Saved playlists.** File > Playlists has Save Playlist As, Open Playlist File, Add Playlist File to Playlist, the playlists saved in Spool's folder (a click replaces the playlist with that one), and Open Playlists Folder. The right-click menu of the playlist also offers Save Playlist As.

- The folder is `~/.local/share/spool/playlists`, or the same place under `XDG_DATA_HOME`. The save dialog starts there, and any other folder works.
- A saved playlist is an M3U8 file: UTF-8 text that starts with `#EXTM3U`, with one file or URL per line and a `#EXTINF` line for an entry that has a title. mpv, VLC, and most other players read it. A file inside the folder of the playlist is written with a relative path, so a folder that holds both the playlist and the media can move as a whole. Other files are written with their full path, and URLs as they are.
- An entry with a newline in its name, or with spaces at either end that a reader would trim, cannot be written. It is left out, and the message after saving gives the count.
- Opening goes through mpv's playlist loader, so `.m3u`, `.m3u8`, and `.pls` files work from the menu, from the command line (`spool list.m3u8`), and by drag and drop. A relative path in the file is looked up from the folder of the file. With Shuffle on, a playlist that replaces the list is shuffled, and one that is added goes to random places after the entry that plays.
- mpv reads any text file as a playlist with one entry per line, so a file that is not a playlist loads as entries that fail to play. A file that mpv cannot read at all gives an error message.

**Resume.** Opening a file again carries on from where it stopped. The status bar says "Resumed at 4:59. Ctrl+Home starts over." and Playback > Restart from Beginning does the same as the key.

- A file is tracked when it is at least 5 minutes long, so songs and short clips always start at the beginning. A position is kept when it is at least 30 seconds in and not in the last 30 seconds or 5 percent of the file, whichever is longer, which is where credits and the end of a recording are. A file that plays to its end is forgotten. The numbers are constants at the top of `src/ResumeStore.h`.
- The position is saved when playback stops, which covers Stop, Next, Previous, opening another file, and closing the window. It is also saved when you pause and every 30 seconds while a file plays, so a crash or a kill loses at most 30 seconds. The position is exact, and playback does not back up a few seconds.
- A file is identified by its path with symbolic links resolved, its size, and its length. Renaming or moving a file loses its position. A file replaced by another of the same name, with a different size or a length that differs by more than 2 seconds, starts at the beginning, and its record is dropped at the next save. A symbolic link and its target share a record. HTTP and HTTPS addresses are tracked by address when the server reports a length. Other protocols and live streams are not tracked. On a network share, the position is saved under the path as mounted.
- The records are in `~/.local/share/spool/resume.json` (under `XDG_DATA_HOME`), readable by your user only, with a limit of 1000 files, after which the oldest records go first. The file holds the paths of what you watched. Playback > Forget Saved Positions removes all of it after a confirmation, and Playback > Resume Where You Left Off turns the feature off, which keeps the records and stops reading and writing them. The setting is saved between runs.
- Two copies of Spool that run at the same time write to the same file and keep each other's records.
- Only the position is remembered. The audio track, subtitle track, and delays are not.

## Shuffle

Turn it on with Playback > Shuffle, Ctrl+H, `spool --shuffle`, or the MPRIS Shuffle property.

- Turning it on shuffles the playlist and puts the entry that is playing first, so the rest of the list follows it. Entries played earlier are part of the random order again.
- Several files opened at once are shuffled before the first one starts, so the file that starts is a random one. A folder or a playlist file is expanded in random order. A single file plays as it is.
- Files added to an existing playlist (Ctrl+Shift+O or `--enqueue`) go to random places after the entry that is playing.
- With Repeat Playlist, mpv shuffles the list again each time it wraps around, so every pass has a new order.
- Turning Shuffle off restores the original order, with the playing entry still playing. That works when the list has not changed since, which means no files were added and Repeat Playlist did not wrap around. Otherwise the current order stays, because mpv keeps the memory of only one shuffle.
- The playlist panel shows the shuffled order. Shuffle is a mode that outlasts Stop, and it is not saved between sessions.
- Spool uses mpv's own `playlist-shuffle`, `playlist-unshuffle`, and `playlist-move` commands and its `shuffle` option. The option is what shuffles folders and playlist files on loading and shuffles again on a repeat wrap-around.

## Environment variables

On Windows, set one for a single run in Command Prompt with `set SPOOL_MPV_LOG=v` and then `spool.com video.mkv`, or in PowerShell with `$env:SPOOL_MPV_LOG = "v"`. To keep one, use Settings > System > About > Advanced system settings > Environment Variables. The variables that name Linux services (`SPOOL_NO_MPRIS`, `SPOOL_NO_WAYLAND`) have no effect there, and the `vaapi-device` example below applies to Linux.

| Variable | Effect |
| --- | --- |
| `SPOOL_MPV_OPTIONS` | Passes mpv options before it starts, separated by semicolons, for example `scale=ewa_lanczos;vaapi-device=/dev/dri/renderD129`. It wins over the Video Settings window. The hardware decoder choice comes from the Playback menu and overrides any `hwdec` set here. |
| `SPOOL_MPV_LOG` | Sets the mpv log level, for example `v` or `debug`, to print mpv and FFmpeg messages to the terminal. The default level is `warn`. |
| `SPOOL_NO_MPRIS` | Keeps the MPRIS service off the bus. |
| `SPOOL_NO_WAYLAND` | Turns off everything Spool does through Wayland's protocols: idle inhibition and the launcher token. `WAYLAND_DEBUG=client spool video.mkv 2>&1 \| grep idle_inhibit` shows the request. |
| `SPOOL_GL_FINISH` | Waits for each frame to finish rendering. It fixes partial or torn frames with a software OpenGL renderer such as llvmpipe and costs performance on real GPUs. |
| `SPOOL_SCREENSHOT_METHOD` | `render` always uses Spool's renderer capture. `mpv` never falls back, so a failure shows mpv's own error. |
