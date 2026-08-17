#!/usr/bin/env bash
#
# Copy the built summerpractice package into the directory Scopy actually reads
# packages from, so the accel plugin and the ad5592r-accel emulator entry show
# up in the application.
#
# Why this is needed: "cmake --build --target scopy-accel" only writes into
# <build>/packages/summerpractice/. A normal (non-SCOPY_DEV_MODE) Scopy build
# never looks there - it scans the system package directory and the per-user one
# from Preferences -> "Packages location". This script installs into the latter,
# which needs no root and takes precedence for iterating.
#
# Usage:
#     packages/summerpractice/tools/install_package.sh [build-dir] [packages-dir]
#
# Defaults: build-dir    = <repo root>/build
#           packages-dir = $HOME/.config/ADI/Scopy-v2/packages
#
# Run it after every rebuild, then restart Scopy - the package list is read once
# at startup.

set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"

build_dir="${1:-$repo_root/build}"
packages_dir="${2:-$HOME/.config/ADI/Scopy-v2/packages}"

src="$build_dir/packages/summerpractice"
dst="$packages_dir/summerpractice"

if [[ ! -f "$src/MANIFEST.json" ]]; then
	echo "error: $src does not look like a built package." >&2
	echo "       Configure with -DENABLE_PACKAGE_SUMMERPRACTICE=ON and build" >&2
	echo "       the scopy-accel target first." >&2
	exit 1
fi

if [[ ! -d "$packages_dir" ]]; then
	echo "error: $packages_dir does not exist." >&2
	echo "       Start Scopy once to create it, or check Preferences ->" >&2
	echo "       \"Packages location\" and pass that path as the second argument." >&2
	exit 1
fi

# Only the three things Scopy consumes - not the CMake bookkeeping that also
# lives under $src.
#
# Note that copying emu-xml/ unconditionally also restores accel_data.bin, which
# iio-emu destroys as it plays it back (see the README section "The emulator eats
# its own recording"). Re-running this script is therefore also how you rewind
# the emulated motion.
mkdir -p "$dst/emu-xml" "$dst/plugins"
cp "$src/MANIFEST.json" "$dst/"
cp "$src/emu-xml/"* "$dst/emu-xml/"
cp "$src"/plugins/*.so "$dst/plugins/"

echo "installed -> $dst"
echo "restart Scopy; the emulator entry is called 'ad5592r-accel'"
