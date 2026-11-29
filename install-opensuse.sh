#!/usr/bin/env bash
#
# Spool installer for openSUSE Tumbleweed, Slowroll, and Leap 16 or newer.
#
# What it does, in order:
#   1. Adds the Packman repository and switches the multimedia packages to its
#      builds. openSUSE's own FFmpeg leaves out the patent-encumbered codecs
#      (H.264, HEVC, AAC), and Packman supplies a full build. Packman has
#      announced that it ends on 31 December 2026. When the repository cannot be
#      reached, the installer continues with openSUSE's own FFmpeg and says so.
#      --skip-packman leaves this step out.
#   2. Installs the hardware video decode packages for the GPUs found on this
#      machine (AMD UVD and VCN through VA-API, Intel Quick Sync, NVIDIA NVDEC).
#   3. Installs the build dependencies and the Qt runtime plugins, then builds and
#      installs Spool.
#   4. Prints the hardware decode report for this machine.
#
# Spool installs under /usr/local, outside the package manager's records, so it
# never collides with a package from the repositories. Remove it with
# 'sudo xargs rm < build/install_manifest.txt'.
#
# Usage: ./install-opensuse.sh [--yes] [--prefix DIR] [--skip-gpu-drivers] [--skip-packman] [--dry-run]

set -euo pipefail

SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=scripts/installer-common.sh
. "$SRC_DIR/scripts/installer-common.sh"

PACKMAN_MIRROR="${PACKMAN_MIRROR:-https://ftp.gwdg.de/pub/linux/misc/packman}"
SKIP_PACKMAN=0
PACKMAN_DIR=""

FFMPEG_HINT="openSUSE's own FFmpeg omits H.264, HEVC, and AAC. The Packman repository (https://packman.links2linux.de) supplies a full build, and it has announced that it ends on 31 December 2026. See docs/INSTALL.md for the choices after that."

usage() {
    cat <<'EOF'
Usage: install-opensuse.sh [options]

Options:
  --yes, -y             Answer yes to every zypper prompt (--non-interactive).
  --prefix DIR          Install Spool under DIR (default: /usr/local).
  --skip-gpu-drivers    Install ffmpeg and Spool, but no GPU driver packages.
  --skip-packman        Do not add Packman or switch packages to its builds. Spool then
                        plays what openSUSE's own FFmpeg can decode.
  --dry-run             Print the privileged commands instead of running them.
  -h, --help            Show this help.

Environment:
  PACKMAN_MIRROR        Base URL of a Packman mirror
                        (default: https://ftp.gwdg.de/pub/linux/misc/packman).
EOF
}

extra_flag() {
    case "$1" in
    --skip-packman)
        SKIP_PACKMAN=1
        return 0
        ;;
    esac
    return 1
}

is_installed() { rpm -q "$1" >/dev/null 2>&1; }

# True when a package can be installed from the enabled repositories.
pkg_available() {
    if [ "$DRY_RUN" -eq 1 ]; then
        return 0
    fi
    as_root zypper --non-interactive info "$1" >/dev/null 2>&1
}

# Runs zypper as root. With --yes it also answers prompts and imports repository keys.
zypper_root() {
    if [ "$ASSUME_YES" -eq 1 ]; then
        as_root zypper --non-interactive --gpg-auto-import-keys "$@"
    else
        as_root zypper "$@"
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
        zypper_root install "${found[@]}"
    fi
}

check_system() {
    read_os_release
    if ! id_matches suse; then
        die "this installer is for openSUSE (found '${OS_ID:-unknown}'). Run ./install.sh to pick the installer for your distribution."
    fi
    command -v zypper >/dev/null 2>&1 || die "zypper not found"
    case "$OS_ID" in
    opensuse-tumbleweed) PACKMAN_DIR="openSUSE_Tumbleweed" ;;
    opensuse-slowroll) PACKMAN_DIR="openSUSE_Slowroll" ;;
    opensuse-leap)
        version_ge "$OS_VERSION_ID" 16 ||
            die "Leap $OS_VERSION_ID ships Qt and mpv releases older than Spool needs. Leap 16.0, Slowroll, and Tumbleweed qualify."
        PACKMAN_DIR="openSUSE_Leap_${OS_VERSION_ID}"
        ;;
    *)
        die "unsupported openSUSE variant '${OS_ID:-unknown}'. This installer supports Tumbleweed, Slowroll, and Leap 16 or newer. Transactional systems (MicroOS, Aeon, Kalpa) cannot install packages this way; see docs/INSTALL.md."
        ;;
    esac
    require_privileges
    note "$OS_NAME"
}

packman_configured() {
    local repos
    repos="$(zypper --non-interactive repos --uri 2>/dev/null || true)"
    grep -i packman <<<"$repos" >/dev/null
}

# Adds Packman and switches packages to its builds. Sets FFMPEG_STRICT=0 when
# Packman is not in use, so a restricted FFmpeg produces a warning, not an error.
enable_packman() {
    FFMPEG_STRICT=0
    if [ "$SKIP_PACKMAN" -eq 1 ]; then
        log "Skipping Packman (--skip-packman)"
        return 0
    fi
    log "Enabling the Packman repository (a full FFmpeg for openSUSE)"
    if packman_configured; then
        note "A Packman repository is already configured."
    else
        local url="${PACKMAN_MIRROR}/suse/${PACKMAN_DIR}/"
        if ! zypper_root addrepo --check --refresh --priority 70 "$url" packman; then
            warn "could not add the Packman repository at $url."
            note "Packman has announced that it ends on 31 December 2026, and its mirrors may already be gone."
            note "Continuing with openSUSE's own FFmpeg. See docs/INSTALL.md for the choices."
            return 0
        fi
    fi
    if ! zypper_root refresh packman; then
        warn "could not refresh the Packman repository; continuing with openSUSE's own FFmpeg."
        return 0
    fi
    # Moves every installed package that Packman also builds to the Packman build.
    # Packman's FFmpeg and Mesa builds include the codecs that openSUSE's leave out.
    zypper_root dist-upgrade --from packman --allow-downgrade --allow-vendor-change
    zypper_root install --from packman --allow-vendor-change ffmpeg libavcodec-full
    FFMPEG_STRICT=1
}

install_amd_drivers() {
    log "AMD GPU found: installing Mesa's VA-API driver (UVD and VCN decode)"
    install_available Mesa-libva
}

install_intel_drivers() {
    log "Intel GPU found: installing the iHD VA-API driver and the Quick Sync runtime"
    install_available intel-media-driver
    # libvpl2 is the oneVPL dispatcher, libmfx-gen1_2 the GPU runtime (Tiger Lake and newer).
    install_available libvpl2 libmfx-gen1_2
    note "GPUs older than Broadwell need libva-intel-driver instead; this script does not install it."
}

install_nvidia_support() {
    log "NVIDIA GPU found: checking NVDEC support"
    if have_nvcuvid; then
        note "libnvcuvid.so.1 (the NVDEC library) is present."
        return 0
    fi
    # NVIDIA's repository names its packages after the driver generation: G06, G07, and so on.
    local generation
    generation="$(rpm -qa --qf '%{NAME}\n' 'nvidia-gl-G*' 2>/dev/null | sed -n 's/^nvidia-gl-\(G[0-9][0-9]\)$/\1/p' | sed -n '1p')"
    if [ -z "$generation" ]; then
        warn "no NVIDIA driver from NVIDIA's openSUSE repository is installed, so NVDEC cannot work yet."
        note "Install the driver per https://en.opensuse.org/SDB:NVIDIA_drivers, reboot, and run this script again."
        return 0
    fi
    install_available "nvidia-video-$generation"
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

# Installs the FFmpeg development packages that match the FFmpeg libmpv links against.
# openSUSE names them after the FFmpeg major version, and several majors coexist.
install_ffmpeg_devel() {
    log "Installing the FFmpeg development packages that match libmpv"
    local mpv_library soname major=""
    if [ "$DRY_RUN" -eq 0 ]; then
        mpv_library="$("$LDCONFIG" -p 2>/dev/null | awk '/libmpv\.so\.2 /{print $NF; exit}')"
        if [ -n "$mpv_library" ]; then
            soname="$(ldd "$mpv_library" 2>/dev/null | sed -n 's/.*libavcodec\.so\.\([0-9]*\).*/\1/p' | sed -n '1p')"
            # libavcodec 58 is FFmpeg 4, 59 is 5, and so on.
            if [ -n "$soname" ]; then
                major=$((soname - 54))
            fi
        fi
    else
        major="N"
    fi
    if [ -n "$major" ] && pkg_available "ffmpeg-${major}-libavcodec-devel"; then
        zypper_root install "ffmpeg-${major}-libavcodec-devel" "ffmpeg-${major}-libavformat-devel" "ffmpeg-${major}-libavutil-devel"
    else
        note "Could not match the FFmpeg major version; asking zypper for any provider."
        zypper_root install 'pkgconfig(libavcodec)' 'pkgconfig(libavformat)' 'pkgconfig(libavutil)'
    fi
}

install_build_dependencies() {
    log "Installing build dependencies and Qt runtime plugins"
    # qt6-svg-devel brings in the Qt SVG library and its icon plugin. wayland-devel,
    # wayland-protocols-devel, and qt6-gui-private-devel are optional: without them
    # the build leaves out Wayland idle inhibition and window activation.
    zypper_root install cmake gcc-c++ pkgconf-pkg-config desktop-file-utils mpv-devel libva-devel \
        qt6-base-common-devel qt6-core-devel qt6-gui-devel qt6-widgets-devel qt6-opengl-devel \
        qt6-openglwidgets-devel qt6-dbus-devel qt6-network-devel qt6-svg-devel qt6-wayland
    install_ffmpeg_devel
    zypper_root install qt6-gui-private-devel wayland-devel wayland-protocols-devel ||
        warn "Could not install the Wayland build packages, so Spool is built without Wayland idle inhibition and window activation."
}

main() {
    parse_args "$@"
    check_system
    enable_packman
    verify_full_ffmpeg
    install_gpu_drivers
    install_build_dependencies
    check_build_requirements
    build_and_install_spool
    final_report
}

main "$@"
