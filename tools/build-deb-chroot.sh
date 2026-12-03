#!/usr/bin/env bash
# Build the imagestore .deb inside a fresh, unprivileged Debian chroot
# (mmdebstrap --mode=unshare; no root needed). The package's Depends: then
# matches the chosen suite's *current* libraries instead of whatever happens
# to be installed on the build host.
#
#   tools/build-deb-chroot.sh [SUITE] [OUTDIR]
#     SUITE   Debian suite to build for (default: testing), e.g. trixie, sid
#     OUTDIR  where the .deb is written (default: <repo>/dist)
#
# Builds the committed HEAD (git archive), not the working tree. Needs network
# access (Debian mirror for the chroot, GitHub for the FetchContent deps) and
# subuid/subgid ranges for the current user.
#
# Uses g++ (not the project's default clang++): libraw.pc passes -fopenmp, which
# clang resolves to LLVM libomp while libraw itself uses GCC libgomp; g++ keeps
# a single OpenMP runtime in the process.
set -euo pipefail

suite=${1:-testing}
repo=$(cd "$(dirname "$0")/.." && pwd)
out=$(realpath -m "${2:-$repo/dist}")
mkdir -p "$out"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir "$work/phto"
git -C "$repo" archive --format=tar HEAD | tar -x -C "$work/phto"

deps=(
    build-essential cmake pkgconf git ca-certificates file dpkg-dev
    libsqlite3-dev libjpeg-dev libpng-dev libssl-dev libheif-dev libraw-dev
    libavformat-dev libavcodec-dev libavutil-dev
    libasio-dev libcpp-jwt-dev nlohmann-json3-dev
)

build='set -e
cd /phto
export CXX=g++
cmake --preset package
cmake --build --preset package -j"$(nproc)"
cpack --preset package
mkdir -p /phto/dist
cp build-package/*.deb /phto/dist/
# Smoke test: install the package with apt in this clean chroot and import.
apt-get install -y /phto/dist/*.deb
mkdir -p /tmp/smoke/store
printf "[[targets]]\\nroot = \"/tmp/smoke/store\"\\ndatabase = \"/tmp/smoke/imager.db\"\\n" > /tmp/smoke/c.toml
ls validations/jpeg/test/testimg.jpg validations/heic/test/fixtures/valid.heic validations/mov/test/fixtures/valid.mov | imagestore -c /tmp/smoke/c.toml -v
dpkg-deb -f /phto/dist/*.deb Depends'

mmdebstrap --mode=unshare --variant=apt \
    --include="$(IFS=,; echo "${deps[*]}")" \
    --customize-hook="copy-in '$work/phto' /" \
    --customize-hook="chroot \"\$1\" sh -c '$build'" \
    --customize-hook="sync-out /phto/dist '$out'" \
    "$suite" /dev/null

ls -l "$out"/*.deb
