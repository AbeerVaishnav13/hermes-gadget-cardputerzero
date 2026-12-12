#!/usr/bin/env bash
# Cross-builds hermes-gadget for the CardputerZero (Debian 13 trixie arm64)
# in a trixie container and packages out/hermes-gadget_<version>_arm64.deb.
#
#   tools/build-arm64.sh                 app: build/arm64 (tests off) + out/*.deb
#   tools/build-arm64.sh --smoke         toolchain smoke test instead of the app:
#                                        packaging/toolchain-smoke -> build/arm64-smoke/
#   tools/build-arm64.sh --image-only    only make sure the cross image exists
#   tools/build-arm64.sh --rebuild-image rebuild the image even if it exists
#   tools/build-arm64.sh --clean         remove the build tree first
#   -j N                                 parallel jobs (default: nproc, at most 8)
#   extra CMake arguments: CZ_CMAKE_ARGS="-DCZ_WITH_TLS=OFF" tools/build-arm64.sh
#   Debian package version override: CZ_DEB_VERSION="0.1.0+rocky1" tools/build-arm64.sh
#
# The image (packaging/docker/Dockerfile.cross) is built once; apt is the only
# step that needs the network. The build container has no network, runs as
# the caller's UID/GID with no capabilities, sees the project read-only and
# may write only its build directory and out/.
set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
source "$ROOT/packaging/docker/image.sh"

mode=app clean=0 image_only=0
jobs=$(nproc); (( jobs > 8 )) && jobs=8
while (( $# )); do
  case "$1" in
    --smoke) mode=smoke ;;
    --image-only) image_only=1 ;;
    --rebuild-image) export CZ_REBUILD_IMAGE=1 ;;
    --clean) clean=1 ;;
    -j) jobs=${2:?-j needs a number}; shift ;;
    -h|--help) sed -n '2,18p' "$0"; exit 0 ;;
    *) echo "unknown argument: $1" >&2; exit 2 ;;
  esac
  shift
done

cz_ensure_image
echo "image: $CZ_IMAGE"
(( image_only )) && exit 0

if [[ ! -f "$ROOT/third_party/hermes-gadget-sdk/firmware/core/CMakeLists.txt" ]]; then
  echo "the SDK submodule is missing: git submodule update --init" >&2
  exit 1
fi

case "$mode" in
  app)   build=$ROOT/build/arm64;       out=$ROOT/out ;;
  smoke) build=$ROOT/build/arm64-smoke; out=$build ;;
esac
(( clean )) && rm -rf "$build"
mkdir -p "$build" "$out"

# Provenance for the copyright file and reproducible archive timestamps.
sdk_rev=$(git -C "$ROOT/third_party/hermes-gadget-sdk" rev-parse HEAD 2>/dev/null || echo unknown)
epoch=$(git -C "$ROOT" log -1 --format=%ct 2>/dev/null || true)
[[ -n "$epoch" ]] || epoch=$(git -C "$ROOT/third_party/hermes-gadget-sdk" log -1 --format=%ct 2>/dev/null || date +%s)

mounts=(-v "$ROOT:/work:ro" -v "$build:/work/${build#"$ROOT"/}")
[[ "$mode" == app ]] && mounts+=(-v "$out:/work/out")

docker run "${cz_docker_run_flags[@]}" --network none "${mounts[@]}" \
  -e CZ_JOBS="$jobs" -e CZ_SDK_REVISION="$sdk_rev" -e SOURCE_DATE_EPOCH="$epoch" \
  -e CZ_CMAKE_ARGS="${CZ_CMAKE_ARGS:-}" \
  -e CZ_DEB_VERSION="${CZ_DEB_VERSION:-}" \
  "$CZ_IMAGE" bash /work/packaging/container-build.sh "$mode"
