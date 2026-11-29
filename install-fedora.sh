#!/usr/bin/env bash
#
# Spool installer for Fedora.
#
# What it does, in order:
#   1. Enables the RPM Fusion free and nonfree repositories.
#   2. Replaces Fedora's reduced ffmpeg-free with RPM Fusion's full ffmpeg, and
#      refuses to continue if the result is not a full FFmpeg build.
#   3. Installs the hardware video decode drivers for the GPUs found on this
#      machine (AMD UVD and VCN through VA-API, Intel Quick Sync, NVIDIA NVDEC).
#   4. Installs the build dependencies, then builds and installs Spool.
#   5. Prints the hardware decode report for this machine.
#
# Usage: ./install-fedora.sh [--yes] [--prefix DIR] [--skip-gpu-drivers] [--dry-run]

set -euo pipefail

PREFIX=/usr/local
ASSUME_YES=0
DRY_RUN=0
SKIP_GPU=0

OS_RELEASE_FILE=/etc/os-release
PCI_SYSFS=/sys/bus/pci/devices

SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${SRC_DIR}/build"

YES=()

usage() {
    cat <<'EOF'
Usage: install-fedora.sh [options]

Options:
  --yes, -y             Answer yes to every dnf prompt (including GPG key imports).
  --prefix DIR          Install Spool under DIR (default: /usr/local).
  --skip-gpu-drivers    Install RPM Fusion's ffmpeg and Spool, but no GPU driver packages.
  --dry-run             Print the privileged commands instead of running them.
  -h, --help            Show this help.
EOF
}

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

is_installed() { rpm -q "$1" >/dev/null 2>&1; }

# Runs a dnf transaction that involves RPM Fusion's ffmpeg. When it fails, looks
# for the known cause (a library missing from the stable repositories) and
# explains it before exiting with dnf's own exit status.
run_ffmpeg_dnf() {
    local status=0
    as_root dnf "$@" || status=$?
    if [ "$status" -ne 0 ]; then
        diagnose_dnf_failure "$@"
        exit "$status"
    fi
}

# Repeats the failed transaction with --assumeno, which changes nothing, to read
# dnf's dependency error, then prints what it means and what to do about it.
diagnose_dnf_failure() {
    if [ "$DRY_RUN" -eq 1 ]; then
        return 0
    fi
    local probe missing provider
    probe="$(as_root dnf "$@" --assumeno 2>&1 || true)"
    missing="$(sed -n 's/.*nothing provides \([^ ]*\) needed by ffmpeg[^ ]*.*/\1/p' <<<"$probe" | sed -n '1p')"
    if [ -z "$missing" ]; then
        return 0
    fi

    printf '\n' >&2
    warn "dnf cannot install RPM Fusion's ffmpeg because a library it needs is missing: $missing"
    {
        note "RPM Fusion built ffmpeg-libs against a newer library than the stable Fedora"
        note "repositories carry so far. Fedora usually ships the newer build in updates-testing"
        note "first, and the gap closes when that build reaches stable. It says nothing about"
        note "the health of this system."
        printf '\n'
        note "Choose one:"
        note "  1. Wait a few days and run this installer again."
        note "  2. Take the library from updates-testing now."
    } >&2

    case "$missing" in
    liboapv.so.*) provider="openapv-libs" ;;
    *) provider="" ;;
    esac

    if [ -z "$provider" ]; then
        note "     Find the package that provides it with:" >&2
        note "       dnf repoquery --enablerepo=updates-testing --whatprovides '$missing'" >&2
        provider="<that package>"
    fi

    {
        if is_installed ffmpeg; then
            note "       sudo dnf upgrade --refresh --enablerepo=updates-testing $provider ffmpeg ffmpeg-libs"
        else
            note "       sudo dnf swap --refresh --enablerepo=updates-testing ffmpeg-free ffmpeg --allowerasing"
            note "     (that command lets dnf take any package in the transaction from updates-testing)"
        fi
        note "     Read the transaction before accepting it. If it wants to remove or replace"
        note "     anything other than $provider, ffmpeg, and ffmpeg-libs, answer no."
        note "     Then run this installer again."
    } >&2
}

# True when a package can be installed from the enabled repositories.
pkg_available() {
    local found
    found="$(dnf -q repoquery --available "$1" 2>/dev/null || true)"
    [ -n "$found" ]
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
            usage >&2
            die "unknown option: $1"
            ;;
        esac
        shift
    done
    if [ "$ASSUME_YES" -eq 1 ]; then
        YES=(-y)
    fi
}

check_system() {
    [ -r "$OS_RELEASE_FILE" ] || die "cannot read $OS_RELEASE_FILE"
    local id version
    # shellcheck source=/dev/null
    id="$(. "$OS_RELEASE_FILE" && printf '%s' "${ID:-}")"
    # shellcheck source=/dev/null
    version="$(. "$OS_RELEASE_FILE" && printf '%s' "${VERSION_ID:-}")"
    [ "$id" = "fedora" ] || die "this installer is for Fedora (found '${id:-unknown}'). RPM Fusion exists only for Fedora and its derivatives. Run ./install.sh to pick the installer for your distribution."
    FEDORA_VERSION="$version"
    case "$version" in
    '' | *[!0-9]*) die "unexpected Fedora version '$version'" ;;
    esac
    if [ "$version" -lt 42 ]; then
        warn "Fedora $version is older than the releases this was written for (42 and newer). Continuing."
    fi
    command -v dnf >/dev/null 2>&1 || die "dnf not found"
    if [ "$(id -u)" -ne 0 ] && [ "$DRY_RUN" -eq 0 ]; then
        command -v sudo >/dev/null 2>&1 || die "sudo not found; run as root or install sudo"
    fi
}

enable_rpmfusion() {
    log "Enabling RPM Fusion free and nonfree"
    local urls=() repo
    for repo in free nonfree; do
        if is_installed "rpmfusion-${repo}-release"; then
            note "rpmfusion-${repo}-release is already installed."
        else
            urls+=("https://mirrors.rpmfusion.org/${repo}/fedora/rpmfusion-${repo}-release-${FEDORA_VERSION}.noarch.rpm")
        fi
    done
    if [ "${#urls[@]}" -gt 0 ]; then
        as_root dnf install "${YES[@]}" "${urls[@]}"
    fi
}

install_full_ffmpeg() {
    log "Installing RPM Fusion's full ffmpeg"
    if is_installed ffmpeg; then
        note "ffmpeg (full) is already installed."
    elif is_installed ffmpeg-free; then
        run_ffmpeg_dnf swap "${YES[@]}" ffmpeg-free ffmpeg --allowerasing
    else
        # No ffmpeg-free command-line package, but libavcodec-free is usually present.
        # --allowerasing lets ffmpeg's libraries replace it.
        run_ffmpeg_dnf install "${YES[@]}" ffmpeg --allowerasing
    fi
}

verify_full_ffmpeg() {
    log "Checking that ffmpeg is a full build"
    if [ "$DRY_RUN" -eq 1 ]; then
        note "[dry-run] skipped."
        return 0
    fi
    local ffmpeg_path encoders
    ffmpeg_path="$(command -v ffmpeg || true)"
    [ -n "$ffmpeg_path" ] || die "ffmpeg is not installed after the swap"
    # libx264 is GPL and patent encumbered, so Fedora's ffmpeg-free never has it.
    # Capture the encoder list before searching it. Piping it into 'grep -q' fails
    # under pipefail: grep exits at the first match and ffmpeg dies of SIGPIPE.
    encoders="$("$ffmpeg_path" -hide_banner -encoders 2>/dev/null || true)"
    if ! grep libx264 <<<"$encoders" >/dev/null; then
        die "the ffmpeg at $ffmpeg_path has no libx264, so it is not RPM Fusion's full build. If that path is not /usr/bin/ffmpeg, another ffmpeg comes first in PATH ('which -a ffmpeg' lists them). Otherwise check 'dnf repolist' for rpmfusion-free, then run: sudo dnf swap ffmpeg-free ffmpeg --allowerasing"
    fi
    note "$("$ffmpeg_path" -version 2>/dev/null | sed -n '1p')"
    note "Full build confirmed (libx264 present in $ffmpeg_path)."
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

# Installs whichever of the given packages exist in the enabled repositories.
install_available() {
    local wanted=("$@") found=() pkg
    for pkg in "${wanted[@]}"; do
        if is_installed "$pkg"; then
            note "$pkg is already installed."
        elif pkg_available "$pkg"; then
            found+=("$pkg")
        else
            warn "$pkg is not available in the enabled repositories; skipping it."
        fi
    done
    if [ "${#found[@]}" -gt 0 ]; then
        as_root dnf install "${YES[@]}" "${found[@]}"
    fi
}

install_amd_drivers() {
    log "AMD GPU found: installing RPM Fusion's VA-API driver (UVD and VCN decode)"
    if is_installed mesa-va-drivers-freeworld; then
        note "mesa-va-drivers-freeworld is already installed."
    elif ! pkg_available mesa-va-drivers-freeworld; then
        warn "mesa-va-drivers-freeworld is not available; AMD decode of H.264 and HEVC may be missing."
    elif is_installed mesa-va-drivers; then
        as_root dnf swap "${YES[@]}" mesa-va-drivers mesa-va-drivers-freeworld --allowerasing
    else
        as_root dnf install "${YES[@]}" mesa-va-drivers-freeworld
    fi
}

install_intel_drivers() {
    log "Intel GPU found: installing the iHD VA-API driver and the Quick Sync runtime"
    if is_installed libva-intel-media-driver && ! is_installed intel-media-driver && pkg_available intel-media-driver; then
        # Fedora's own build of this driver omits some codecs.
        as_root dnf swap "${YES[@]}" libva-intel-media-driver intel-media-driver --allowerasing
    else
        install_available intel-media-driver
    fi
    # libvpl is the oneVPL dispatcher, intel-vpl-gpu-rt the GPU runtime (Tiger Lake and newer).
    install_available libvpl intel-vpl-gpu-rt
    note "GPUs older than Broadwell need libva-intel-driver instead; this script does not install it."
}

install_nvidia_support() {
    log "NVIDIA GPU found: checking NVDEC support"
    if ! is_installed xorg-x11-drv-nvidia; then
        warn "no RPM Fusion NVIDIA driver is installed, so NVDEC cannot work yet."
        note "Install it per https://rpmfusion.org/Howto/NVIDIA (akmod-nvidia, xorg-x11-drv-nvidia-cuda), reboot, and run this script again."
        return 0
    fi
    local libraries
    libraries="$(ldconfig -p 2>/dev/null || true)"
    if grep 'libnvcuvid\.so\.1' <<<"$libraries" >/dev/null; then
        note "libnvcuvid.so.1 (the NVDEC library) is present."
        return 0
    fi
    note "libnvcuvid.so.1 is missing. xorg-x11-drv-nvidia-cuda-libs provides it."
    note "That package must match the installed driver version. If your driver is older than the repository's,"
    note "dnf will update the driver too; review the transaction before accepting it."
    as_root dnf install "${YES[@]}" xorg-x11-drv-nvidia-cuda-libs
}

install_gpu_drivers() {
    if [ "$SKIP_GPU" -eq 1 ]; then
        log "Skipping GPU driver packages (--skip-gpu-drivers)"
        return 0
    fi
    detect_gpus
    if [ "$HAVE_AMD" -eq 0 ] && [ "$HAVE_INTEL" -eq 0 ] && [ "$HAVE_NVIDIA" -eq 0 ]; then
        log "No AMD, Intel, or NVIDIA GPU found; skipping GPU driver packages"
        return 0
    fi
    [ "$HAVE_AMD" -eq 1 ] && install_amd_drivers
    [ "$HAVE_INTEL" -eq 1 ] && install_intel_drivers
    [ "$HAVE_NVIDIA" -eq 1 ] && install_nvidia_support
    return 0
}

install_build_dependencies() {
    log "Installing build dependencies"
    as_root dnf install "${YES[@]}" cmake gcc-c++ pkgconf-pkg-config qt6-qtbase-devel mpv-devel libva-devel libva-utils
    # ffmpeg-devel comes from RPM Fusion and must match the installed ffmpeg-libs
    # exactly, so it can pull in a newer ffmpeg-libs and hit the same dependency gap.
    run_ffmpeg_dnf install "${YES[@]}" ffmpeg-devel
    # Wayland idle inhibition and window activation are optional. Without these
    # packages the build leaves them out, and the screen saver request and window
    # focus work as they did before, through D-Bus and Qt alone.
    as_root dnf install "${YES[@]}" qt6-qtbase-private-devel wayland-devel wayland-protocols-devel \
        || warn "Could not install the Wayland build packages, so Spool is built without Wayland idle inhibition and window activation."
    # Qt plugins for native Wayland windows and SVG icons. Fedora's desktop spins
    # install them already; a window manager on a minimal install may not.
    install_available qt6-qtwayland qt6-qtsvg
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
}

main() {
    parse_args "$@"
    check_system
    enable_rpmfusion
    install_full_ffmpeg
    verify_full_ffmpeg
    install_gpu_drivers
    install_build_dependencies
    build_and_install_spool
    final_report
}

main "$@"
