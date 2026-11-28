#!/usr/bin/env bash
# Build the pinned sfizz LV2 plug-in (headless, no GUI) and copy sfizz.lv2 into
# the HypnoMix Studio engine kit's lib/LV2 directory.
#
# Usage:
#   hypnomix/build_sfizz.sh --kit <kit_or_bundle_dir> [--platform mac|windows]
#                           [--src third_party/sfizz] [--build-dir <dir>] [--jobs 4]
#
# Note: Only the macOS (arm64) path has been run and verified; the Windows path
# is provided as a scaffold for when the Windows engine kit exists.
set -euo pipefail

TOP="$(cd "$(dirname "$0")/.." && pwd)"
PLATFORM="mac"
SRC="$TOP/third_party/sfizz"
KIT=""
BUILD_DIR=""
JOBS=4

while [[ $# -gt 0 ]]; do
    case "$1" in
        --platform)  PLATFORM="$2"; shift 2 ;;
        --src)       SRC="$2"; shift 2 ;;
        --kit|--out) KIT="$2"; shift 2 ;;
        --build-dir) BUILD_DIR="$2"; shift 2 ;;
        --jobs|-j)   JOBS="$2"; shift 2 ;;
        -h|--help)
            sed -n '2,11p' "$0"
            exit 0
            ;;
        *)
            echo "Unknown argument: $1" >&2
            exit 2
            ;;
    esac
done

if [[ "$PLATFORM" != "mac" && "$PLATFORM" != "windows" ]]; then
    echo "ERROR: unsupported --platform '$PLATFORM' (expected mac or windows)" >&2
    exit 2
fi

if [[ -z "$KIT" ]]; then
    echo "ERROR: --kit <kit_or_bundle_dir> is required" >&2
    exit 2
fi

if [[ ! -f "$SRC/CMakeLists.txt" ]]; then
    echo "ERROR: pinned sfizz source not found at $SRC (CMakeLists.txt missing)." >&2
    echo "       Fetch the pinned submodule first (requires owner approval)." >&2
    exit 1
fi

# 1. Licence check MUST pass before any build starts.
echo "== Checking sfizz licences in $SRC"
python3 "$TOP/hypnomix/check_sfizz_licences.py" "$SRC"

# 2. Prepare scratch build directory.
if [[ -z "$BUILD_DIR" ]]; then
    BUILD_DIR="$(mktemp -d "${TMPDIR:-/tmp}/sfizz-build.XXXXXX")"
fi
mkdir -p "$BUILD_DIR"

# 3. Configure and build LV2 target only (no UI, no VST, no PureData, no standalone).
# NOTE: Verify exact CMake option names against the pinned tag's CMakeLists.txt once fetched.
CMAKE_COMMON_ARGS=(
    -S "$SRC"
    -B "$BUILD_DIR"
    -DCMAKE_BUILD_TYPE=Release
    -DSFIZZ_LV2=ON
    -DSFIZZ_LV2_UI=OFF
    -DSFIZZ_VST=OFF
    -DSFIZZ_AU=OFF
    -DSFIZZ_PUREDATA=OFF
    -DSFIZZ_JACK=OFF
    -DSFIZZ_RENDER=OFF
    -DSFIZZ_TESTS=OFF
    -DSFIZZ_BENCHMARKS=OFF
    -DSFIZZ_SHARED=OFF
)

if [[ "$PLATFORM" == "mac" ]]; then
    # Neutral prefix map so no builder home path is embedded in the binary.
    PREFIX_FLAGS="-ffile-prefix-map=$HOME=/build -ffile-prefix-map=$TOP=/src -ffile-prefix-map=$BUILD_DIR=/build"
    cmake "${CMAKE_COMMON_ARGS[@]}" \
        -DCMAKE_OSX_ARCHITECTURES=arm64 \
        -DCMAKE_C_FLAGS="$PREFIX_FLAGS" \
        -DCMAKE_CXX_FLAGS="$PREFIX_FLAGS"
    cmake --build "$BUILD_DIR" --config Release -j "$JOBS"
elif [[ "$PLATFORM" == "windows" ]]; then
    # Windows scaffold (not yet verified on a Windows engine kit).
    cmake "${CMAKE_COMMON_ARGS[@]}"
    cmake --build "$BUILD_DIR" --config Release -j "$JOBS"
fi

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
find "$DEST_LV2/sfizz.lv2" -maxdepth 2 -name '*_ui.*' -delete

# 6. Report size and sha256.
SIZE_BYTES="$(find "$DEST_LV2/sfizz.lv2" -type f -exec stat -f%z {} + 2>/dev/null | awk '{s+=$1} END {print s+0}')"
echo "Installed: $DEST_LV2/sfizz.lv2 ($SIZE_BYTES bytes)"
BIN="$(find "$DEST_LV2/sfizz.lv2" -type f \( -name '*.dylib' -o -name '*.so' -o -name '*.dll' \) | head -n 1)"
if [[ -n "$BIN" ]]; then
    shasum -a 256 "$BIN"
fi
