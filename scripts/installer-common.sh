# shellcheck shell=bash
# shellcheck disable=SC2034  # variables set here are read by the sourcing installer
#
# Helpers shared by install-debian.sh, install-arch.sh, and install-opensuse.sh.
# Source this file from an installer; do not run it.
#
# The sourcing script sets SRC_DIR (the repository root) and SCRIPT_NAME first,
# defines usage(), and calls the functions below in its own order.

PREFIX=/usr/local
ASSUME_YES=0
DRY_RUN=0
SKIP_GPU=0

OS_RELEASE_FILE=/etc/os-release
PCI_SYSFS=/sys/bus/pci/devices
LDCONFIG=/sbin/ldconfig

# Oldest releases Spool is built and run against. mpv.pc reports the libmpv client
# API version, which is 2.2 for mpv 0.37.
MIN_QT=6.4
MIN_MPV_API=2.2

BUILD_DIR="${SRC_DIR}/build"

log() { printf '\n==> %s\n' "$*"; }
note() { printf '    %s\n' "$*"; }
warn() { printf 'warning: %s\n' "$*" >&2; }
die() {
    printf 'error: %s\n' "$*" >&2
    exit 1
}

# Runs a command as root, through sudo when needed.
as_root() {
    if [ "$DRY_RUN" -eq 1 ]; then
        printf '    [dry-run] sudo %s\n' "$*"
        return 0
    fi
    if [ "$(id -u)" -eq 0 ]; then
        "$@"
    else
        sudo "$@"
    fi
}

# Runs a command as the current user (the build).
as_user() {
    if [ "$DRY_RUN" -eq 1 ]; then
        printf '    [dry-run] %s\n' "$*"
        return 0
    fi
    "$@"
}

parse_args() {
    while [ "$#" -gt 0 ]; do
        case "$1" in
        --yes | -y) ASSUME_YES=1 ;;
        --dry-run) DRY_RUN=1 ;;
        --skip-gpu-drivers) SKIP_GPU=1 ;;
        --prefix)
            [ "$#" -ge 2 ] || die "--prefix needs a directory"
            PREFIX="$2"
            shift
            ;;
        -h | --help)
            usage
            exit 0
            ;;
        *)
            # An installer can accept extra flags by defining extra_flag, which
            # returns success for a flag it handles.
            if declare -F extra_flag >/dev/null && extra_flag "$1"; then
                :
            else
                usage >&2
                die "unknown option: $1"
            fi
            ;;
        esac
        shift
    done
}

# Sets OS_ID, OS_LIKE, OS_VERSION_ID, and OS_NAME from /etc/os-release.
read_os_release() {
    [ -r "$OS_RELEASE_FILE" ] || die "cannot read $OS_RELEASE_FILE"
    # shellcheck source=/dev/null
    OS_ID="$(. "$OS_RELEASE_FILE" && printf '%s' "${ID:-}")"
    # shellcheck source=/dev/null
    OS_LIKE="$(. "$OS_RELEASE_FILE" && printf '%s' "${ID_LIKE:-}")"
    # shellcheck source=/dev/null
    OS_VERSION_ID="$(. "$OS_RELEASE_FILE" && printf '%s' "${VERSION_ID:-}")"
    # shellcheck source=/dev/null
    OS_NAME="$(. "$OS_RELEASE_FILE" && printf '%s' "${PRETTY_NAME:-${NAME:-unknown}}")"
}

# True when the distribution is, or declares itself derived from, the given ID.
id_matches() {
    case " $OS_ID $OS_LIKE " in
    *" $1 "*) return 0 ;;
    esac
    return 1
}

require_privileges() {
    if [ "$(id -u)" -ne 0 ] && [ "$DRY_RUN" -eq 0 ]; then
        command -v sudo >/dev/null 2>&1 || die "sudo not found; run as root or install sudo"
    fi
}

# True when $1 is at least $2, comparing dotted version numbers.
version_ge() {
    [ "$(printf '%s\n%s\n' "$1" "$2" | sort -V | sed -n '1p')" = "$2" ]
}

# Checks the Qt and libmpv that the build will use, after the dependencies are installed.
check_build_requirements() {
    log "Checking the installed Qt and libmpv"
    if [ "$DRY_RUN" -eq 1 ]; then
        note "[dry-run] skipped."
        return 0
    fi
    local qt api
    qt="$(pkg-config --modversion Qt6Core 2>/dev/null || true)"
    api="$(pkg-config --modversion mpv 2>/dev/null || true)"
    [ -n "$qt" ] || die "pkg-config does not find the Qt 6 development files (Qt6Core). Check that the Qt 6 base development package installed."
    [ -n "$api" ] || die "pkg-config does not find the libmpv development files (mpv). Check that the mpv development package installed."
    version_ge "$qt" "$MIN_QT" || die "Qt $qt is older than the $MIN_QT that Spool needs."
    version_ge "$api" "$MIN_MPV_API" || die "libmpv client API $api belongs to an mpv older than 0.37, which Spool does not support."
    note "Qt $qt, libmpv client API $api."
}

# Confirms that the installed ffmpeg has libx264, which only a full build includes.
# FFMPEG_HINT says how to fix a failure. FFMPEG_STRICT=0 turns the failure into a warning.
verify_full_ffmpeg() {
    log "Checking that ffmpeg is a full build"
    if [ "$DRY_RUN" -eq 1 ]; then
        note "[dry-run] skipped."
        return 0
    fi
    local ffmpeg_path encoders
    ffmpeg_path="$(command -v ffmpeg || true)"
    if [ -z "$ffmpeg_path" ]; then
        if [ "${FFMPEG_STRICT:-1}" -eq 1 ]; then
            die "ffmpeg is not installed"
        fi
        warn "the ffmpeg command is not installed, so its build could not be checked. ${FFMPEG_HINT:-}"
        return 0
    fi
    # Capture the encoder list before searching it. Piping it into 'grep -q' fails
    # under pipefail: grep exits at the first match and ffmpeg dies of SIGPIPE.
    encoders="$("$ffmpeg_path" -hide_banner -encoders 2>/dev/null || true)"
    if grep libx264 <<<"$encoders" >/dev/null; then
        note "$("$ffmpeg_path" -version 2>/dev/null | sed -n '1p')"
        note "Full build confirmed (libx264 present in $ffmpeg_path)."
        return 0
    fi
    if [ "${FFMPEG_STRICT:-1}" -eq 1 ]; then
        die "the ffmpeg at $ffmpeg_path has no libx264, so it is not a full build. ${FFMPEG_HINT:-}"
    fi
    warn "the ffmpeg at $ffmpeg_path has no libx264, so it is a restricted build. Spool plays what that build can decode, which excludes H.264, HEVC, and AAC. ${FFMPEG_HINT:-}"
}

# Sets HAVE_AMD, HAVE_INTEL, and HAVE_NVIDIA from the PCI display controllers.
detect_gpus() {
    HAVE_AMD=0
    HAVE_INTEL=0
    HAVE_NVIDIA=0
    local dev vendor class
    for dev in "$PCI_SYSFS"/*; do
        if [ ! -r "$dev/class" ] || [ ! -r "$dev/vendor" ]; then
            continue
        fi
        class="$(tr -d '[:space:]' <"$dev/class")"
        # PCI base class 0x03 is display controllers: VGA, 3D, and other.
        case "$class" in 0x03*) ;; *) continue ;; esac
        vendor="$(tr -d '[:space:]' <"$dev/vendor")"
        case "$vendor" in
        0x1002) HAVE_AMD=1 ;;
        0x8086) HAVE_INTEL=1 ;;
        0x10de) HAVE_NVIDIA=1 ;;
        esac
    done
}

# True when the NVDEC library is on the dynamic linker's path.
have_nvcuvid() {
    local libraries
    libraries="$("$LDCONFIG" -p 2>/dev/null || true)"
    grep 'libnvcuvid\.so\.1' <<<"$libraries" >/dev/null
}

# Prints the major version of the loaded proprietary NVIDIA driver, or nothing.
nvidia_driver_major() {
    local line version
    [ -r /proc/driver/nvidia/version ] || return 0
    line="$(sed -n '1p' /proc/driver/nvidia/version)"
    version="$(grep -Eo '[0-9]+\.[0-9]+(\.[0-9]+)?' <<<"$line" | sed -n '1p' || true)"
    printf '%s' "${version%%.*}"
}

build_and_install_spool() {
    log "Building Spool"
    as_user cmake -S "$SRC_DIR" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX"
    as_user cmake --build "$BUILD_DIR" -j "$(nproc)"
    log "Installing Spool to $PREFIX"
    as_root cmake --install "$BUILD_DIR"
    if command -v update-desktop-database >/dev/null 2>&1; then
        as_root update-desktop-database "$PREFIX/share/applications" || true
    fi
    if command -v gtk-update-icon-cache >/dev/null 2>&1 && [ -f "$PREFIX/share/icons/hicolor/index.theme" ]; then
        as_root gtk-update-icon-cache -q -f -t "$PREFIX/share/icons/hicolor" || true
    fi
}

final_report() {
    log "Hardware video decode report"
    if [ "$DRY_RUN" -eq 1 ]; then
        note "[dry-run] would run: $PREFIX/bin/spool --hw-report"
        return 0
    fi
    ffmpeg -hide_banner -hwaccels 2>/dev/null | sed 's/^/    /' || true
    printf '\n'
    "$PREFIX/bin/spool" --hw-report || warn "the hardware report failed to run"
    printf '\nDone. Start Spool from your application menu or with: %s/bin/spool\n' "$PREFIX"
    case ":$PATH:" in
    *":$PREFIX/bin:"*) ;;
    *) note "$PREFIX/bin is not in your PATH; add it, or start Spool by its full path." ;;
    esac
}
