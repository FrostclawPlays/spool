#!/usr/bin/env bash
#
# Spool installer for Arch Linux and distributions derived from it (Manjaro,
# EndeavourOS, CachyOS, Garuda, and similar).
#
# What it does, in order:
#   1. Runs a full system upgrade (pacman -Syu). Arch does not support installing
#      packages against a stale package database, so every install starts here.
#   2. Installs ffmpeg. Arch builds it with the GPL codecs (H.264, HEVC, and
#      others). It refuses to continue if the result has no libx264.
#   3. Installs the hardware video decode packages for the GPUs found on this
#      machine (AMD UVD and VCN through VA-API, Intel Quick Sync, NVIDIA NVDEC).
#   4. Installs the build dependencies and the Qt runtime plugins, then builds and
#      installs Spool.
#   5. Prints the hardware decode report for this machine.
#
# Spool installs under /usr/local, outside the package manager's records, so it
# never collides with a package from the repositories. Remove it with
# 'sudo xargs rm < build/install_manifest.txt'.
#
# Usage: ./install-arch.sh [--yes] [--prefix DIR] [--skip-gpu-drivers] [--dry-run]

set -euo pipefail

SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=scripts/installer-common.sh
. "$SRC_DIR/scripts/installer-common.sh"

FFMPEG_HINT="Another ffmpeg may come first in PATH ('which -a ffmpeg' lists them). Otherwise reinstall the repository package: sudo pacman -S ffmpeg"

usage() {
    cat <<'EOF'
Usage: install-arch.sh [options]

Options:
  --yes, -y             Answer yes to every pacman prompt (--noconfirm).
  --prefix DIR          Install Spool under DIR (default: /usr/local).
  --skip-gpu-drivers    Install ffmpeg and Spool, but no GPU driver packages.
  --dry-run             Print the privileged commands instead of running them.
  -h, --help            Show this help.

The installer starts with a full system upgrade (pacman -Syu).
EOF
}

is_installed() { pacman -Q "$1" >/dev/null 2>&1; }

# True when a package can be installed from the synchronized repositories.
pkg_available() { pacman -Si "$1" >/dev/null 2>&1; }

pacman_install() {
    if [ "$ASSUME_YES" -eq 1 ]; then
        as_root pacman -S --needed --noconfirm "$@"
    else
        as_root pacman -S --needed "$@"
    fi
}

# Installs whichever of the given packages exist in the repositories.
install_available() {
    local found=() pkg
    for pkg in "$@"; do
        if is_installed "$pkg"; then
            note "$pkg is already installed."
        elif pkg_available "$pkg"; then
            found+=("$pkg")
        else
            warn "$pkg is not available in the repositories; skipping it."
        fi
    done
    if [ "${#found[@]}" -gt 0 ]; then
        pacman_install "${found[@]}"
    fi
}

check_system() {
    read_os_release
    if ! id_matches arch; then
        die "this installer is for Arch Linux and its derivatives (found '${OS_ID:-unknown}'). Run ./install.sh to pick the installer for your distribution."
    fi
    command -v pacman >/dev/null 2>&1 || die "pacman not found"
    require_privileges
    note "$OS_NAME"
}

upgrade_system() {
    log "Upgrading the system (pacman -Syu)"
    if [ "$ASSUME_YES" -eq 1 ]; then
        as_root pacman -Syu --noconfirm
    else
        as_root pacman -Syu
    fi
}

install_ffmpeg() {
    log "Installing ffmpeg"
    pacman_install ffmpeg
}

install_amd_drivers() {
    log "AMD GPU found: checking Mesa's VA-API driver (UVD and VCN decode)"
    # Mesa carries the VA-API driver itself. The old libva-mesa-driver package is gone.
    pacman_install mesa
}

install_intel_drivers() {
    log "Intel GPU found: installing the iHD VA-API driver and the Quick Sync runtime"
    install_available intel-media-driver
    # libvpl is the oneVPL dispatcher, vpl-gpu-rt the GPU runtime (Tiger Lake and newer).
    install_available libvpl vpl-gpu-rt
    note "GPUs older than Broadwell need libva-intel-driver instead; this script does not install it."
}

install_nvidia_support() {
    log "NVIDIA GPU found: checking NVDEC support"
    if [ -z "$(nvidia_driver_major)" ]; then
        warn "no proprietary NVIDIA driver is loaded, so NVDEC cannot work yet."
        note "Install nvidia-open (Turing and newer) or nvidia with nvidia-utils per https://wiki.archlinux.org/title/NVIDIA, reboot, and run this script again."
        return 0
    fi
    if have_nvcuvid; then
        note "libnvcuvid.so.1 (the NVDEC library) is present."
        return 0
    fi
    warn "the NVIDIA driver is loaded but libnvcuvid.so.1 was not found."
    note "The repository package nvidia-utils provides it. A driver from the AUR or from NVIDIA's installer"
    note "puts it in another place, or leaves it out. Check with: pacman -Ql nvidia-utils | grep nvcuvid"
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
    install_available libva-utils
    if [ "$HAVE_AMD" -eq 1 ]; then install_amd_drivers; fi
    if [ "$HAVE_INTEL" -eq 1 ]; then install_intel_drivers; fi
    if [ "$HAVE_NVIDIA" -eq 1 ]; then install_nvidia_support; fi
    return 0
}

install_build_dependencies() {
    log "Installing build dependencies and Qt runtime plugins"
    # qt6-base ships its private headers, and mpv ships libmpv and its headers.
    # wayland and wayland-protocols are optional: without them the build leaves out
    # Wayland idle inhibition and window activation.
    pacman_install base-devel cmake qt6-base qt6-wayland qt6-svg mpv libva wayland wayland-protocols desktop-file-utils
}

main() {
    parse_args "$@"
    check_system
    upgrade_system
    install_ffmpeg
    verify_full_ffmpeg
    install_gpu_drivers
    install_build_dependencies
    check_build_requirements
    build_and_install_spool
    final_report
}

main "$@"
