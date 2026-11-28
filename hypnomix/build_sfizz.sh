#!/usr/bin/env bash
# Build the pinned sfizz LV2 plug-in (headless, no GUI) on macOS arm64 and copy
# sfizz.lv2 into the HypnoMix Studio engine kit's lib/LV2 directory.
#
# Usage:
#   hypnomix/build_sfizz.sh --kit <kit_or_bundle_dir> [--src third_party/sfizz-ui]
#                           [--build-dir <dir>] [--jobs 4]
set -euo pipefail

TOP="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$TOP/third_party/sfizz-ui"
KIT=""
BUILD_DIR=""
JOBS=4

while [[ $# -gt 0 ]]; do
    case "$1" in
        --src)       SRC="$2"; shift 2 ;;
        --kit|--out) KIT="$2"; shift 2 ;;
        --build-dir) BUILD_DIR="$2"; shift 2 ;;
        --jobs|-j)   JOBS="$2"; shift 2 ;;
        -h|--help)
            sed -n '2,8p' "$0"
            exit 0
            ;;
        *)
            echo "Unknown argument: $1" >&2
            exit 2
            ;;
    esac
done

if [[ -z "$KIT" ]]; then
    echo "ERROR: --kit <kit_or_bundle_dir> is required" >&2
    exit 2
fi

if [[ ! -f "$SRC/CMakeLists.txt" ]]; then
    echo "ERROR: pinned sfizz-ui source not found at $SRC (CMakeLists.txt missing)." >&2
    exit 1
fi

# 1. Licence check MUST pass before any build starts.
# Owner-approved exceptions (2026-11-28):
#   - LGPL-2.1 (with GRAME FAUST special exception on rbj_filters.dsp)
#   - WTFPL (hiir)
#   - Exclude unused wavpack/xmms (GPL-2.0) and unused VST3_SDK (PLUGIN_VST3=OFF)
echo "== Checking sfizz licences in $SRC"
python3 "$TOP/hypnomix/check_sfizz_licences.py" "$SRC" \
    --allow-exception LGPL-2.1 \
    --allow-exception WTFPL \
    --exclude-dir library/external/st_audiofile/thirdparty/wavpack/xmms \
    --exclude-dir plugins/vst/external/VST_SDK

# 2. Prepare scratch build directory.
if [[ -z "$BUILD_DIR" ]]; then
    BUILD_DIR="$(mktemp -d "${TMPDIR:-/tmp}/sfizz-build.XXXXXX")"
fi
mkdir -p "$BUILD_DIR"

# 3. Configure and build headless LV2 target only (macOS arm64, Release).
PREFIX_FLAGS="-ffile-prefix-map=$HOME=/build -ffile-prefix-map=$TOP=/src -ffile-prefix-map=$BUILD_DIR=/build"
cmake \
    -S "$SRC" \
    -B "$BUILD_DIR" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES=arm64 \
    -DCMAKE_C_FLAGS="$PREFIX_FLAGS" \
    -DCMAKE_CXX_FLAGS="$PREFIX_FLAGS" \
    -DPLUGIN_LV2=ON \
    -DPLUGIN_LV2_UI=OFF \
    -DPLUGIN_VST3=OFF \
    -DPLUGIN_VST2=OFF \
    -DPLUGIN_AU=OFF \
    -DPLUGIN_PUREDATA=OFF \
    -DSFIZZ_JACK=OFF \
    -DSFIZZ_RENDER=OFF \
    -DSFIZZ_TESTS=OFF \
    -DSFIZZ_BENCHMARKS=OFF \
    -DSFIZZ_SHARED=OFF \
    -DSFIZZ_USE_SNDFILE=OFF

cmake --build "$BUILD_DIR" --config Release --target plugins_lv2 -j "$JOBS"

# 4. Locate built sfizz.lv2 bundle.
BUNDLE="$(find "$BUILD_DIR" -maxdepth 4 -type d -name 'sfizz.lv2' | head -n 1)"
if [[ -z "$BUNDLE" || ! -d "$BUNDLE" ]]; then
    echo "ERROR: sfizz.lv2 bundle not found under $BUILD_DIR" >&2
    exit 1
fi

# 5. Copy only sfizz.lv2 (no UI binary/bundle) into the kit's lib/LV2.
if [[ -d "$KIT/Contents/lib" ]]; then
    DEST_LV2="$KIT/Contents/lib/LV2"
else
    DEST_LV2="$KIT/lib/LV2"
fi
mkdir -p "$DEST_LV2"
rm -rf "$DEST_LV2/sfizz.lv2"
cp -R "$BUNDLE" "$DEST_LV2/sfizz.lv2"

# Strip any accidental UI binary if CMake produced one.
find "$DEST_LV2/sfizz.lv2" -maxdepth 3 -name '*_ui.*' -delete

# 6. Report size and sha256.
SIZE_BYTES="$(find "$DEST_LV2/sfizz.lv2" -type f -exec stat -f%z {} + 2>/dev/null | awk '{s+=$1} END {print s+0}')"
echo "Installed: $DEST_LV2/sfizz.lv2 ($SIZE_BYTES bytes)"
BIN="$(find "$DEST_LV2/sfizz.lv2" -type f \( -name '*.dylib' -o -name '*.so' \) | head -n 1)"
if [[ -n "$BIN" ]]; then
    shasum -a 256 "$BIN"
fi
