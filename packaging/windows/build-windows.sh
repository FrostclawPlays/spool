#!/usr/bin/env bash
#
# Builds Spool for Windows and packs it as a portable zip and an installer.
#
# Run it in an MSYS2 UCRT64 shell (https://www.msys2.org), from any folder:
#
#   pacman -S --needed git \
#       mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja \
#       mingw-w64-ucrt-x86_64-pkgconf mingw-w64-ucrt-x86_64-qt6-base mingw-w64-ucrt-x86_64-qt6-tools \
#       mingw-w64-ucrt-x86_64-mpv mingw-w64-ucrt-x86_64-ffmpeg mingw-w64-ucrt-x86_64-python
#   packaging/windows/build-windows.sh
#
# The installer needs NSIS (https://nsis.sourceforge.io) with makensis on the PATH,
# or in "C:\Program Files (x86)\NSIS". Without it the script still makes the zip.
#
# Results, in dist/ (or $SPOOL_OUT):
#   Spool/                               the program folder, ready to run
#   Spool-<version>-windows-x64-portable.zip
#   Spool-<version>-windows-x64-setup.exe
#
# Settings through the environment:
#   SPOOL_OUT=<folder>        where the results go (default: dist, beside CMakeLists.txt)
#   SPOOL_BUILD=<folder>      the CMake build folder (default: build-windows)
#   SPOOL_SKIP_INSTALLER=1    make the folder and the zip only
#   SPOOL_REQUIRE_INSTALLER=1 stop with an error when makensis is missing

set -euo pipefail

die() { printf 'build-windows.sh: %s\n' "$*" >&2; exit 1; }
say() { printf '\n== %s\n' "$*"; }

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../.." && pwd)"
out="${SPOOL_OUT:-$root/dist}"
build="${SPOOL_BUILD:-$root/build-windows}"
stage="$out/Spool"

[[ "${MSYSTEM:-}" == "UCRT64" ]] || die "run this in an MSYS2 UCRT64 shell (MSYSTEM is '${MSYSTEM:-unset}')"
prefix="${MINGW_PREFIX:-/ucrt64}"
py="$(command -v python3 || command -v python)" || die "Python is missing: pacman -S mingw-w64-ucrt-x86_64-python"

# The version comes from project(Spool VERSION x.y ...) in CMakeLists.txt.
version="$(sed -n 's/^project(Spool VERSION \([0-9][0-9.]*\).*/\1/p' "$root/CMakeLists.txt")"
[[ -n "$version" ]] || die "cannot read the version from CMakeLists.txt"
IFS=. read -r v1 v2 v3 v4 <<<"$version"
version4="${v1:-0}.${v2:-0}.${v3:-0}.${v4:-0}"

zip_file="$out/Spool-$version-windows-x64-portable.zip"
setup_file="$out/Spool-$version-windows-x64-setup.exe"

# ------------------------------------------------------------------ build ----

say "Building Spool $version"
for tool in cmake ninja g++ pkg-config; do
    command -v "$tool" >/dev/null || die "$tool is missing; see the pacman line at the top of this script"
done
pkg-config --exists mpv || die "libmpv was not found by pkg-config (pacman -S mingw-w64-ucrt-x86_64-mpv)"
pkg-config --exists libavcodec || die "FFmpeg was not found by pkg-config (pacman -S mingw-w64-ucrt-x86_64-ffmpeg)"

cmake -S "$root" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXE_LINKER_FLAGS=-s
cmake --build "$build"

# ------------------------------------------------------------------ stage ----

say "Collecting the program folder"
[[ -n "$out" && "$out" != "/" && -n "$stage" ]] || die "bad output folder"
rm -rf -- "$stage"
mkdir -p -- "$out"
cmake --install "$build" --prefix "$stage"
[[ -f "$stage/spool.exe" ]] || die "the build made no spool.exe"

# Qt's plugins (the window system, the style) and the Qt libraries they need.
say "Deploying Qt"
deploy_qt_by_hand() {
    local plugins="$prefix/share/qt6/plugins"
    [[ -d "$plugins/platforms" ]] || plugins="$(dirname "$(find "$prefix" -path '*plugins/platforms/qwindows.dll' | head -n 1)")/.."
    [[ -f "$plugins/platforms/qwindows.dll" ]] || die "cannot find Qt's qwindows.dll plugin under $prefix"
    local kind
    for kind in platforms styles imageformats iconengines generic tls networkinformation; do
        if [[ -d "$plugins/$kind" ]]; then
            mkdir -p "$stage/$kind"
            cp -- "$plugins/$kind/"*.dll "$stage/$kind/"
        fi
    done
    cp -- "$prefix"/bin/Qt6{Core,Gui,Widgets,OpenGL,OpenGLWidgets,Network}.dll "$stage/"
}
if windeployqt6 --no-translations --no-opengl-sw --no-system-d3d-compiler --no-compiler-runtime \
        "$stage/spool.exe"; then
    :
else
    echo "windeployqt6 failed; copying the Qt plugins by hand"
    deploy_qt_by_hand
fi
[[ -f "$stage/platforms/qwindows.dll" ]] || { echo "windeployqt6 left out the window plugin; copying by hand"; deploy_qt_by_hand; }

# Everything else the program, libmpv, FFmpeg, and the Qt plugins load: found from
# their import tables and copied from the toolchain's folder. A name that is in no
# toolchain folder is a Windows system library and stays where Windows has it.
say "Collecting libraries"
"$py" -I "$here/collect-dlls.py" "$stage" "$prefix/bin" --scan-strings --list "$out/collected-dlls.txt"

# Which package each library came from, for the license notice.
say "Writing COMPONENTS.txt"
{
    echo "Libraries in this folder, with the MSYS2 package that each came from."
    echo "The sources of these packages are published by MSYS2:"
    echo "  https://github.com/msys2/MINGW-packages"
    echo "  https://repo.msys2.org/mingw/sources/"
    echo
    (
        cd "$stage"
        find . -name '*.dll' -print | while read -r dll; do
            name="$(basename "$dll")"
            source="$prefix/bin/$name"
            [[ -f "$source" ]] || source="$(find "$prefix/share/qt6/plugins" -name "$name" 2>/dev/null | head -n 1)"
            [[ -n "$source" && -f "$source" ]] || continue
            package="$(pacman -Qqo -- "$source" 2>/dev/null || true)"
            [[ -n "$package" ]] && pacman -Q -- "$package" 2>/dev/null
        done
    ) | sort -u
} > "$stage/COMPONENTS.txt"
wc -l < "$stage/COMPONENTS.txt" | sed 's/^/COMPONENTS.txt lines: /'

# -------------------------------------------------------------------- zip ----

say "Writing the portable zip"
rm -f -- "$zip_file"
"$py" -I - "$stage" "$zip_file" <<'PY'
import os
import sys
import zipfile

stage, target = sys.argv[1], sys.argv[2]
top = os.path.basename(stage.rstrip("/\\"))
with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
    for directory, subdirectories, files in os.walk(stage):
        subdirectories.sort()
        for name in sorted(files):
            path = os.path.join(directory, name)
            archive.write(path, os.path.join(top, os.path.relpath(path, stage)))
print("wrote", target)
PY

# -------------------------------------------------------------- installer ----

find_makensis() {
    command -v makensis && return 0
    local candidate
    for candidate in "/c/Program Files (x86)/NSIS/makensis.exe" "/c/Program Files/NSIS/makensis.exe"; do
        [[ -x "$candidate" ]] && { printf '%s\n' "$candidate"; return 0; }
    done
    return 1
}

if [[ "${SPOOL_SKIP_INSTALLER:-0}" == 1 ]]; then
    say "Skipping the installer (SPOOL_SKIP_INSTALLER=1)"
elif makensis="$(find_makensis)"; then
    say "Building the installer"
    lists="$out/nsis"
    rm -rf -- "$lists"
    "$py" -I "$here/make-file-lists.py" "$stage" "$lists"
    rm -f -- "$setup_file"
    # The paths are Windows paths, and MSYS2 must not rewrite them.
    MSYS2_ARG_CONV_EXCL='*' "$makensis" -V2 \
        "-DVERSION=$version" \
        "-DVERSION4=$version4" \
        "-DSTAGE=$(cygpath -w "$stage")" \
        "-DLISTS=$(cygpath -w "$lists")" \
        "-DICON=$(cygpath -w "$here/spool.ico")" \
        "-DOUTFILE=$(cygpath -w "$setup_file")" \
        "$(cygpath -w "$here/spool.nsi")"
    [[ -f "$setup_file" ]] || die "makensis made no installer"
elif [[ "${SPOOL_REQUIRE_INSTALLER:-0}" == 1 ]]; then
    die "makensis was not found (install NSIS)"
else
    say "makensis was not found: no installer made (install NSIS to make it)"
fi

say "Done"
for file in "$zip_file" "$setup_file"; do
    [[ -f "$file" ]] && ls -l -- "$file"
done
exit 0
