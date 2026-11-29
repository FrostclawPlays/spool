#!/usr/bin/env bash
#
# Spool installer for Debian, Ubuntu, and distributions derived from them
# (Linux Mint, Pop!_OS, elementary OS, Zorin OS, and similar).
#
# What it does, in order:
#   1. Refreshes the package lists and checks that the release carries Qt 6.4 or
#      newer and libmpv 0.37 or newer (Debian 13 and Ubuntu 24.04 or newer do).
#   2. Installs ffmpeg. Debian and Ubuntu build it with the GPL codecs (H.264,
#      HEVC, and others), so no extra repository is needed. It refuses to
#      continue if the result has no libx264.
#   3. Installs the hardware video decode packages for the GPUs found on this
#      machine (AMD UVD and VCN through VA-API, Intel Quick Sync, NVIDIA NVDEC).
#   4. Installs the build dependencies and the Qt runtime plugins, then builds and
#      installs Spool.
#   5. Prints the hardware decode report for this machine.
#
# Usage: ./install-debian.sh [--yes] [--prefix DIR] [--skip-gpu-drivers] [--dry-run]

set -euo pipefail

SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=scripts/installer-common.sh
. "$SRC_DIR/scripts/installer-common.sh"

FFMPEG_HINT="Another ffmpeg may come first in PATH ('which -a ffmpeg' lists them). Otherwise reinstall the distribution package: sudo apt install --reinstall ffmpeg"

usage() {
    cat <<'EOF'
Usage: install-debian.sh [options]

Options:
  --yes, -y             Answer yes to every apt prompt.
  --prefix DIR          Install Spool under DIR (default: /usr/local).
  --skip-gpu-drivers    Install ffmpeg and Spool, but no GPU driver packages.
  --dry-run             Print the privileged commands instead of running them.
  -h, --help            Show this help.
EOF
}

is_installed() {
    case "$(dpkg-query -W -f='${db:Status-Abbrev}' "$1" 2>/dev/null || true)" in
    ii*) return 0 ;;
    esac
    return 1
}

# Prints the version apt would install for a package, or nothing.
candidate_version() {
    local version
    version="$(apt-cache policy "$1" 2>/dev/null | sed -n 's/^ *Candidate: *//p' | sed -n '1p')"
    if [ "$version" != "(none)" ]; then
        printf '%s' "$version"
    fi
}

# True when a package can be installed from the enabled repositories.
pkg_available() {
    [ -n "$(candidate_version "$1")" ]
}

apt_install() {
    if [ "$ASSUME_YES" -eq 1 ]; then
        as_root env DEBIAN_FRONTEND=noninteractive apt-get install -y "$@"
    else
        as_root apt-get install "$@"
    fi
}

# Installs whichever of the given packages exist in the enabled repositories.
install_available() {
    local found=() pkg
    for pkg in "$@"; do
        if is_installed "$pkg"; then
            note "$pkg is already installed."
        elif pkg_available "$pkg"; then
            found+=("$pkg")
        else
            warn "$pkg is not available in the enabled repositories; skipping it."
        fi
    done
    if [ "${#found[@]}" -gt 0 ]; then
        apt_install "${found[@]}"
    fi
}

check_system() {
    read_os_release
    if ! id_matches debian && ! id_matches ubuntu; then
        die "this installer is for Debian, Ubuntu, and their derivatives (found '${OS_ID:-unknown}'). Run ./install.sh to pick the installer for your distribution."
    fi
    command -v apt-get >/dev/null 2>&1 || die "apt-get not found"
    require_privileges
    note "$OS_NAME"
}

refresh_package_lists() {
    log "Refreshing the package lists"
    as_root apt-get update
}

# Stops before anything large is installed when the release is too old.
check_release() {
    log "Checking that this release carries Qt $MIN_QT and libmpv 0.37 or newer"
    local mpv qt
    mpv="$(candidate_version libmpv-dev)"
    qt="$(candidate_version qt6-base-dev)"
    if [ -z "$mpv" ] || [ -z "$qt" ]; then
        if [ "$DRY_RUN" -eq 1 ]; then
            warn "libmpv-dev or qt6-base-dev has no candidate in the current package lists; skipping the version check."
            return 0
        fi
        die "libmpv-dev or qt6-base-dev is not available from the enabled repositories. On Ubuntu, enable the universe component ('sudo add-apt-repository universe', then 'sudo apt update') and run this installer again."
    fi
    dpkg --compare-versions "$qt" ge "$MIN_QT" ||
        die "this release has Qt $qt, and Spool needs Qt $MIN_QT or newer. Debian 13 and Ubuntu 24.04 are the oldest releases that qualify. Build on a newer release, or see docs/INSTALL.md."
    dpkg --compare-versions "$mpv" ge 0.37 ||
        die "this release has libmpv $mpv, and Spool needs libmpv 0.37 or newer. Debian 13 and Ubuntu 24.04 are the oldest releases that qualify. Build on a newer release, or see docs/INSTALL.md."
    note "Qt $qt, libmpv $mpv."
}

install_ffmpeg() {
    log "Installing ffmpeg"
    apt_install ffmpeg
}

install_amd_drivers() {
    log "AMD GPU found: installing Mesa's VA-API driver (UVD and VCN decode)"
    if pkg_available mesa-va-drivers; then
        install_available mesa-va-drivers
    else
        note "On this release Mesa's VA-API driver ships inside mesa-libgallium, which Mesa already pulls in."
    fi
}

install_intel_drivers() {
    log "Intel GPU found: installing the iHD VA-API driver and the Quick Sync runtime"
    # Debian's non-free component carries a build of the iHD driver with more codecs.
    # It conflicts with the main build, so it is used only when it is available.
    if pkg_available intel-media-va-driver-non-free; then
        install_available intel-media-va-driver-non-free
    else
        install_available intel-media-va-driver
    fi
    # libvpl2 is the oneVPL dispatcher, libmfx-gen1.2 the GPU runtime (Tiger Lake and newer).
    install_available libvpl2 libmfx-gen1.2
    note "GPUs older than Broadwell need i965-va-driver instead; this script does not install it."
}

install_nvidia_support() {
    log "NVIDIA GPU found: checking NVDEC support"
    local major
    major="$(nvidia_driver_major)"
    if [ -z "$major" ]; then
        warn "no proprietary NVIDIA driver is loaded, so NVDEC cannot work yet."
        if id_matches ubuntu; then
            note "Install one with 'sudo ubuntu-drivers install', reboot, and run this script again."
        else
            note "Install nvidia-driver from the non-free component (https://wiki.debian.org/NvidiaGraphicsDrivers), reboot, and run this script again."
        fi
        return 0
    fi
    if have_nvcuvid; then
        note "libnvcuvid.so.1 (the NVDEC library) is present."
        return 0
    fi
    note "libnvcuvid.so.1 is missing. The package must match the loaded driver (version $major)."
    # Ubuntu names the package after the driver branch. Debian has one libnvcuvid1.
    if pkg_available "libnvidia-decode-$major"; then
        apt_install "libnvidia-decode-$major"
    elif pkg_available libnvcuvid1; then
        apt_install libnvcuvid1
    else
        warn "found neither libnvidia-decode-$major nor libnvcuvid1; NVDEC will not work until the driver's decode library is installed."
    fi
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
    install_available vainfo
    if [ "$HAVE_AMD" -eq 1 ]; then install_amd_drivers; fi
    if [ "$HAVE_INTEL" -eq 1 ]; then install_intel_drivers; fi
    if [ "$HAVE_NVIDIA" -eq 1 ]; then install_nvidia_support; fi
    return 0
}

install_build_dependencies() {
    log "Installing build dependencies"
    apt_install build-essential cmake pkg-config qt6-base-dev libgl-dev libmpv-dev \
        libavcodec-dev libavformat-dev libavutil-dev libva-dev desktop-file-utils
    # Wayland idle inhibition and window activation are optional. Without these
    # packages the build leaves them out, and the screen saver request and window
    # focus work through D-Bus and Qt alone. They also need Qt 6.5 or newer.
    apt_install qt6-base-private-dev libwayland-dev wayland-protocols ||
        warn "Could not install the Wayland build packages, so Spool is built without Wayland idle inhibition and window activation."
    log "Installing Qt runtime plugins (native Wayland windows, SVG icons, X11 cursors)"
    install_available qt6-wayland libqt6svg6 libxcb-cursor0
}

main() {
    parse_args "$@"
    check_system
    refresh_package_lists
    check_release
    install_ffmpeg
    verify_full_ffmpeg
    install_gpu_drivers
    install_build_dependencies
    check_build_requirements
    build_and_install_spool
    final_report
}

main "$@"
