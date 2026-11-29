#!/usr/bin/env bash
#
# Picks the Spool installer for this distribution and passes its arguments on.
#
#   Fedora                          install-fedora.sh
#   Debian, Ubuntu, and derivatives install-debian.sh
#   Arch, Manjaro, and derivatives  install-arch.sh
#   openSUSE                        install-opensuse.sh
#   NixOS                           no installer; see docs/INSTALL.md
#
# Usage: ./install.sh [--yes] [--prefix DIR] [--skip-gpu-drivers] [--dry-run]
# Run './install.sh --help' for the options of the installer it picks.

set -euo pipefail

SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=scripts/installer-common.sh
. "$SRC_DIR/scripts/installer-common.sh"

read_os_release

if [ "$OS_ID" = "nixos" ]; then
    cat <<'MSG'
NixOS has no installer script. Build and install Spool with Nix instead:

  nix profile install .          # into your user profile
  nix run .                      # or run it without installing

Hardware decoding on NixOS comes from your system configuration. See the NixOS
section of docs/INSTALL.md.
MSG
    exit 0
fi

if id_matches fedora; then
    target=install-fedora.sh
elif id_matches suse; then
    target=install-opensuse.sh
elif id_matches arch; then
    target=install-arch.sh
elif id_matches debian || id_matches ubuntu; then
    target=install-debian.sh
else
    printf 'error: no installer for %s (ID=%s).\n' "$OS_NAME" "${OS_ID:-unknown}" >&2
    printf 'Install the build requirements by hand and build with CMake. See docs/INSTALL.md.\n' >&2
    exit 1
fi

printf 'Detected %s; running %s\n' "$OS_NAME" "$target"
exec "$SRC_DIR/$target" "$@"
