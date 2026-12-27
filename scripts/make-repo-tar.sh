#!/usr/bin/env bash
# Assemble a compressed repository-import bundle for one distribution:
#   fdroid-repo-tool_<version>_<suffix>.tar.gz
# Each bundle contains all .deb files (both architectures), the matching source
# package (.dsc + source tar), per-architecture .buildinfo files, README.md,
# LICENSE and an internal SHA256SUMS file.
#
# Usage: scripts/make-repo-tar.sh [incoming-dir] [dist-dir] [suffix]
#   suffix defaults to "apt-repo" (e.g. "ubuntu-resolute-repo")
set -euo pipefail

cd "$(dirname "$0")/.."

VERSION=$(sed -n 's/^project(fdroid-repo-tool VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
[ -n "$VERSION" ] || { echo "cannot parse project version from CMakeLists.txt" >&2; exit 1; }
SRC=${1:-incoming}
DIST=${2:-dist}
SUFFIX=${3:-apt-repo}

shopt -s nullglob
debs=("$SRC"/*.deb)
dscs=("$SRC"/*.dsc)
sources=("$SRC"/*.tar.xz)
buildinfos=("$SRC"/*.buildinfo)
[ ${#debs[@]} -gt 0 ] || { echo "no .deb in $SRC" >&2; exit 1; }
[ ${#dscs[@]} -gt 0 ] || { echo "no .dsc in $SRC" >&2; exit 1; }
[ ${#sources[@]} -gt 0 ] || { echo "no source tar in $SRC" >&2; exit 1; }
[ ${#buildinfos[@]} -gt 0 ] || { echo "no .buildinfo in $SRC" >&2; exit 1; }

STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
cp "${debs[@]}" "${dscs[@]}" "${sources[@]}" "${buildinfos[@]}" "$STAGE"/
cp README.md LICENSE "$STAGE"/
(
  cd "$STAGE"
  find . -maxdepth 1 -type f ! -name SHA256SUMS -printf '%P\n' \
    | sort | xargs -r sha256sum > SHA256SUMS
)

mkdir -p "$DIST"
OUT="$DIST/fdroid-repo-tool_${VERSION}_${SUFFIX}.tar.gz"
case "$OUT" in
  /*) ;;
  *) OUT="$(pwd)/$OUT" ;;
esac
( cd "$STAGE" && tar -czf "$OUT" ./* )

echo "==> repo tar: $OUT"
ls -lh "$OUT"
