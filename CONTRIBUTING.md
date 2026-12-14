# Contributing to Spool

Bug reports, patches, documentation fixes, and reports from distributions the installers have not run on are all welcome. This page covers how to build Spool, how to report a bug in a way that can be acted on, and what a pull request should contain.

## Reporting a bug

Open an issue with the bug report form. The form asks for the details below, and an issue that has them can usually be diagnosed without a round of questions.

- The Spool version (`spool --version`), the distribution and release, and how Spool was installed.
- The Qt, libmpv, and FFmpeg versions (the form lists the commands).
- The graphics card and driver, and whether the session runs on Wayland or X11 (on Windows, the Windows version and the graphics driver version).
- The output of `spool --hw-report` for anything involving hardware decoding (`spool.com --hw-report` on Windows).
- For a playback problem, the terminal output from `SPOOL_MPV_LOG=v spool file.mkv`, and the file's details from `ffprobe -hide_banner file.mkv` or `mediainfo`. Attach a short sample file if the file is small and you may share it.
- For an installer failure, the full output of the installer, which `./install.sh 2>&1 | tee install.log` saves.

Check [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md) first. It covers the most common problems.

## Building

[docs/INSTALL.md](docs/INSTALL.md) lists the dependencies for each distribution. For development, build without installing:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS="-Wall -Wextra"
cmake --build build -j"$(nproc)"
./build/spool path/to/video.mkv
```

On Windows, build in an MSYS2 UCRT64 shell. [docs/INSTALL.md](docs/INSTALL.md#building-on-windows) lists the packages, and `bash packaging/windows/build-windows.sh` makes the same zip and installer as the release workflow. Windows-only code sits in files whose names end in `Win` or in `#ifdef Q_OS_WIN` blocks, and a change to shared code should build on both systems.

The code builds without warnings under `-Wall -Wextra`, and a pull request should keep it that way. On NixOS, `nix develop` provides the build dependencies. [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) describes the source layout.

## Pull requests

- Keep each pull request to one change. A bug fix and an unrelated cleanup belong in separate pull requests.
- Follow the style of the surrounding code. The project has no automatic formatter, so match the existing indentation, naming, and brace placement.
- The repository has no automated test suite. Describe in the pull request how you tested the change, for example the file types, the distribution, and the display server. A change that touches playback, the renderer, or the desktop integration needs a run on a real display.
- Update the documentation in `docs/` when behavior changes.
- Do not add codec or container code. Spool delegates decoding to FFmpeg through libmpv, and a format that does not play is a matter for FFmpeg or mpv. A new setting should map to an mpv option or property when one exists.
- Discuss a new dependency in an issue before adding it.

### Changes to the installers

The installers (`install.sh`, `install-*.sh`, and `scripts/installer-common.sh`) change the system they run on, so they get extra care.

- Run `shellcheck -x install.sh install-*.sh scripts/installer-common.sh` and fix what it reports.
- Run the installer with `--dry-run` and read the commands it prints.
- Test a real run in a clean container or virtual machine of the target distribution when you can, and say in the pull request which release you used.
- Package names change between releases. When you change one, name the release where you checked it.

### Changes to the Windows package

The files in `packaging/windows/` and `.github/workflows/windows.yml` make the installer, so a change there needs a real run.

- Run `shellcheck -x packaging/windows/build-windows.sh`.
- Run `bash packaging/windows/build-windows.sh` in an MSYS2 UCRT64 shell, and install, update, and uninstall with the resulting installer on a Windows 10 or 11 machine. The Windows workflow does the same on a runner, and says which steps it covers.
- State in the pull request which Windows version and which GPU you tried.

## License

Spool is licensed under the GNU General Public License, version 3 or later. By submitting a contribution you agree that it is licensed under the same terms.
