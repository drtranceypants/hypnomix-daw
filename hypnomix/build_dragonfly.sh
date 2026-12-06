#!/bin/bash
# Build Dragonfly Reverb (Hall, Room, Plate, Early Reflections) as headless macOS LV2 (ARCH, default arm64)
# DSP-only bundles (no UI, no other formats) and install them into <kit>/lib/LV2/.
#
# Usage:
#   hypnomix/build_dragonfly.sh <kit-dir>
#   hypnomix/build_dragonfly.sh --lv2-dir <lv2-dir>
#
# Environment:
#   DRAGONFLY_SRC   Optional path to an existing dragonfly-reverb 3.2.10 checkout (with submodules).
#                   If unset, clones tag 3.2.10 into a temporary directory.
set -euo pipefail

DRAGONFLY_URL="https://github.com/michaelwillis/dragonfly-reverb.git"
DRAGONFLY_TAG="3.2.10"
DRAGONFLY_COMMIT="772cb2a7e6244aef7cd68188392ef6924a479dcc"

PLUGINS=(
  "dragonfly-hall-reverb:DragonflyHallReverb"
  "dragonfly-room-reverb:DragonflyRoomReverb"
  "dragonfly-plate-reverb:DragonflyPlateReverb"
  "dragonfly-early-reflections:DragonflyEarlyReflections"
)

if [[ "$(uname -s)" != "Darwin" ]]; then
  echo "build_dragonfly.sh: macOS only" >&2
  exit 1
fi

LV2_DEST=""
if [[ "${1:-}" == "--lv2-dir" && -n "${2:-}" ]]; then
  LV2_DEST="$2"
elif [[ -n "${1:-}" ]]; then
  LV2_DEST="$1/lib/LV2"
else
  echo "Usage: $0 <kit-dir> | --lv2-dir <lv2-dir>" >&2
  exit 2
fi

CLEANUP_DIR=""
if [[ -n "${DRAGONFLY_SRC:-}" ]]; then
  SRC_DIR="$DRAGONFLY_SRC"
else
  CLEANUP_DIR=$(mktemp -d "${TMPDIR:-/tmp}/dragonfly-build.XXXXXX")
  trap 'rm -rf "$CLEANUP_DIR"' EXIT
  SRC_DIR="$CLEANUP_DIR/dragonfly-reverb"
  echo "Cloning $DRAGONFLY_URL at tag $DRAGONFLY_TAG..."
  git clone --depth 1 --branch "$DRAGONFLY_TAG" --recurse-submodules --shallow-submodules \
    "$DRAGONFLY_URL" "$SRC_DIR"
fi

ACTUAL_COMMIT=$(git -C "$SRC_DIR" rev-parse HEAD)
if [[ "$ACTUAL_COMMIT" != "$DRAGONFLY_COMMIT" ]]; then
  echo "Expected commit $DRAGONFLY_COMMIT for tag $DRAGONFLY_TAG, got $ACTUAL_COMMIT" >&2
  exit 1
fi

PREFIX_MAP="-ffile-prefix-map=$SRC_DIR=. -ffile-prefix-map=$HOME=/build"
JOBS=${JOBS:-4}
# ARCH (default arm64) and MACOSX_DEPLOYMENT_TARGET (default 13.0): the kit's architecture and minimum macOS.
ARCH=${ARCH:-arm64}
MIN_MACOS=${MACOSX_DEPLOYMENT_TARGET:-13.0}
export MACOSX_DEPLOYMENT_TARGET="$MIN_MACOS"
TARGET_FLAGS="-arch $ARCH -mmacosx-version-min=$MIN_MACOS"

for entry in "${PLUGINS[@]}"; do
  dir="${entry%%:*}"
  echo "Building $dir (headless $ARCH LV2 DSP, macOS $MIN_MACOS+)..."
  make -j"$JOBS" -C "$SRC_DIR/plugins/$dir" lv2_dsp \
    HAVE_DGL=false \
    CFLAGS="$PREFIX_MAP $TARGET_FLAGS" \
    CXXFLAGS="$PREFIX_MAP $TARGET_FLAGS" \
    LDFLAGS="$TARGET_FLAGS"
done

echo "Generating LV2 TTL manifests..."
make -j"$JOBS" -C "$SRC_DIR/dpf/utils/lv2-ttl-generator"
(cd "$SRC_DIR" && ./dpf/utils/generate-ttl.sh)

mkdir -p "$LV2_DEST"

TOTAL_BYTES=0
for entry in "${PLUGINS[@]}"; do
  name="${entry##*:}"
  bundle="${name}.lv2"
  src_bundle="$SRC_DIR/bin/$bundle"
  dst_bundle="$LV2_DEST/$bundle"

  rm -rf "$dst_bundle"
  mkdir -p "$dst_bundle"

  # Copy DSP binary and manifests only (no UI binary or *_ui.ttl)
  cp "$src_bundle/${name}_dsp.dylib" "$dst_bundle/"
  cp "$src_bundle/${name}_dsp.ttl" "$dst_bundle/"
  cp "$src_bundle/manifest.ttl" "$dst_bundle/"

  # Strip UI references from manifest.ttl and *_dsp.ttl (headless DSP-only bundle)
  python3 - "$dst_bundle/manifest.ttl" "$dst_bundle/${name}_dsp.ttl" <<'PY'
import re, sys
manifest_p, dsp_p = sys.argv[1], sys.argv[2]
m = open(manifest_p, "r", encoding="utf-8").read()
# Remove @prefix ui: and the #DPF_UI stanza (ends with " ." at end of line)
m = re.sub(r"^@prefix ui:.*\n", "", m, flags=re.MULTILINE)
m = re.sub(r"\n*<[^>]+#DPF_UI>[\s\S]*?\s\.\s*(?:\n|$)", "\n", m)
open(manifest_p, "w", encoding="utf-8").write(m.strip() + "\n")

d = open(dsp_p, "r", encoding="utf-8").read()
d = re.sub(r"^@prefix ui:.*\n", "", d, flags=re.MULTILINE)
d = re.sub(r"^\s*ui:ui\s+<[^>]+>\s*;\s*\n", "", d, flags=re.MULTILINE)
open(dsp_p, "w", encoding="utf-8").write(d)
PY

  # Normalize Mach-O install_name so no relative build path remains
  install_name_tool -id "@loader_path/${name}_dsp.dylib" "$dst_bundle/${name}_dsp.dylib"

  # Verify no home path leaked into the binary
  if strings "$dst_bundle/${name}_dsp.dylib" | grep -Fq "$HOME"; then
    echo "ERROR: home path found in $dst_bundle/${name}_dsp.dylib" >&2
    exit 1
  fi

  bundle_bytes=$(find "$dst_bundle" -type f -exec stat -f '%z' {} + | awk '{s+=$1} END {print s}')
  TOTAL_BYTES=$((TOTAL_BYTES + bundle_bytes))
  bundle_sha=$( (cd "$dst_bundle" && find . -type f | LC_ALL=C sort | xargs shasum -a 256 | shasum -a 256 | awk '{print $1}') )
  dylib_sha=$(shasum -a 256 "$dst_bundle/${name}_dsp.dylib" | awk '{print $1}')
  echo "BUNDLE $bundle bytes=$bundle_bytes bundle_sha256=$bundle_sha dylib_sha256=$dylib_sha"
done

# Ship licence text next to the bundles
LIC_OUT="$LV2_DEST/DRAGONFLY-LICENSE.txt"
{
  echo "Dragonfly Reverb $DRAGONFLY_TAG (commit $DRAGONFLY_COMMIT)"
  echo "Source: https://github.com/michaelwillis/dragonfly-reverb (tag $DRAGONFLY_TAG)"
  echo "License: GNU General Public License v3.0 (GPL-3.0)"
  echo "Source offer: Complete corresponding source code for these Dragonfly Reverb binaries"
  echo "is available at https://github.com/michaelwillis/dragonfly-reverb (tag $DRAGONFLY_TAG,"
  echo "commit $DRAGONFLY_COMMIT) and upon written request for at least three years under"
  echo "GPL-3.0 Section 6."
  echo ""
  echo "=== Dragonfly Reverb LICENSE (GPL-3.0) ==="
  cat "$SRC_DIR/LICENSE"
  echo ""
  echo "=== DISTRHO Plugin Framework (DPF) LICENSE (ISC) ==="
  cat "$SRC_DIR/dpf/LICENSE"
} > "$LIC_OUT"

echo "TOTAL_BYTES=$TOTAL_BYTES"
