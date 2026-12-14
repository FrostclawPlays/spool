# Codec and format coverage

Spool delegates all decoding to FFmpeg, so its coverage equals the coverage of the FFmpeg libraries on your system. Three points follow from that.

1. The royalty-free formats (AV1, VP8, VP9, Theora, Opus, Vorbis, FLAC, and similar) are in every normal FFmpeg build. The "Open formats" tab in the codec dialog verifies this on your machine.
2. Patent-encumbered formats such as H.264, H.265, and AAC also have open-source implementations in FFmpeg, but some distributions ship a reduced build without them. The "Decoders" tab shows exactly what is present.
3. No player can promise literally every format, because some containers and codecs are proprietary and undocumented. FFmpeg's coverage is the practical upper bound for open-source software.

The dialog (Help > Codec and Format Support) reads the FFmpeg libraries Spool is linked against. Distribution builds of libmpv load those same shared libraries. A libmpv with a statically linked FFmpeg (some Flatpak and AppImage builds) can differ from what the dialog reports. On Windows, libmpv and Spool load the same FFmpeg DLLs from the program folder, so the dialog is accurate there.

## Where each distribution's FFmpeg stands

| Distribution | FFmpeg in the default repositories | What the installer does |
| --- | --- | --- |
| Debian, Ubuntu | Full, with H.264, HEVC, and AAC | Installs `ffmpeg` |
| Arch, Manjaro | Full | Installs `ffmpeg` |
| Fedora | `ffmpeg-free`, without H.264, HEVC, and some others | Enables RPM Fusion and swaps in its full `ffmpeg` |
| openSUSE | Reduced, without H.264, HEVC, and AAC | Adds the Packman repository and installs its full `ffmpeg` (Packman ends on 31 December 2026, see [INSTALL.md](INSTALL.md#opensuse)) |
| Windows | Not applicable. The installer and the zip carry the full FFmpeg libraries that the MSYS2 project builds, with H.264, HEVC, and AAC | Nothing to do. `COMPONENTS.txt` in the program folder lists the FFmpeg version |
| NixOS | The package builds against `ffmpeg-full`, nixpkgs' FFmpeg with its optional dependencies enabled, including libx264, libx265, and libvpl | Nothing to do |

Every installer checks that the installed `ffmpeg` has `libx264`, which only a full build has, and stops (or warns, on openSUSE) when it does not.
