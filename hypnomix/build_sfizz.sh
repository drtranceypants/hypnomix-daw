#!/usr/bin/env bash
# Build the pinned sfizz LV2 plug-in (including LV2 editor UI) on macOS (ARCH, default arm64; macOS 13.0+)
# or Windows and copy sfizz.lv2 into the HypnoMix Studio engine kit's lib/LV2 directory.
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

CMAKE_BIN="$(command -v cmake || true)"
if [[ -z "$CMAKE_BIN" && -x /opt/homebrew/bin/cmake ]]; then
    CMAKE_BIN="/opt/homebrew/bin/cmake"
fi
if [[ -z "$CMAKE_BIN" ]]; then
    echo "ERROR: cmake not found in PATH or /opt/homebrew/bin/cmake" >&2
    exit 1
fi

# 1. Licence check MUST pass before any build starts.
# Owner-approved named exceptions (rbj_filters.dsp, hiir, wavpack/xmms) are built into
# check_sfizz_licences.py; exclude unused VST_SDK since PLUGIN_VST3=OFF.
echo "== Checking sfizz licences in $SRC"
python3 "$TOP/hypnomix/check_sfizz_licences.py" "$SRC" \
    --exclude-dir plugins/vst/external/VST_SDK

# 2. Prepare scratch build directory.
if [[ -z "$BUILD_DIR" ]]; then
    BUILD_DIR="$(mktemp -d "${TMPDIR:-/tmp}/sfizz-build.XXXXXX")"
fi
mkdir -p "$BUILD_DIR"

# 3. Configure and build LV2 + LV2 UI targets (Release).
UNAME_S="$(uname -s)"
CMAKE_ARGS=(
    -S "$SRC"
    -B "$BUILD_DIR"
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5
    -DCMAKE_BUILD_TYPE=Release
    -DPLUGIN_LV2=ON
    -DPLUGIN_LV2_UI=ON
    -DPLUGIN_VST3=OFF
    -DPLUGIN_VST2=OFF
    -DPLUGIN_AU=OFF
    -DPLUGIN_PUREDATA=OFF
    -DSFIZZ_JACK=OFF
    -DSFIZZ_RENDER=OFF
    -DSFIZZ_TESTS=OFF
    -DSFIZZ_BENCHMARKS=OFF
    -DSFIZZ_SHARED=OFF
    -DSFIZZ_USE_SNDFILE=OFF
)

case "$UNAME_S" in
    Darwin)
        PREFIX_FLAGS="-ffile-prefix-map=$HOME=/build -ffile-prefix-map=$TOP=/src -ffile-prefix-map=$BUILD_DIR=/build"
        CXX_COMPAT_FLAGS="-Wno-missing-template-arg-list-after-template-kw"
        # ARCH (default arm64) and MACOSX_DEPLOYMENT_TARGET (default 13.0): the kit's architecture and minimum macOS
        SF_ARCH="${ARCH:-arm64}"
        CMAKE_ARGS+=(
            -DCMAKE_OSX_ARCHITECTURES="$SF_ARCH"
            -DCMAKE_OSX_DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-13.0}"
            -DPROJECT_SYSTEM_PROCESSOR="$([[ "$SF_ARCH" == arm64 ]] && echo aarch64 || echo x86_64)"
            "-DCMAKE_C_FLAGS=$PREFIX_FLAGS"
            "-DCMAKE_CXX_FLAGS=$PREFIX_FLAGS $CXX_COMPAT_FLAGS"
        )
        ;;
    MINGW*|MSYS*|CYGWIN*)
        # Windows build path (not tested on macOS host)
        CMAKE_ARGS+=(-A x64)
        ;;
    *)
        echo "ERROR: unsupported host OS '$UNAME_S' (0.4.3 ships for macOS and Windows only)" >&2
        exit 1
        ;;
esac

"$CMAKE_BIN" "${CMAKE_ARGS[@]}"
"$CMAKE_BIN" --build "$BUILD_DIR" --config Release --target plugins_lv2 plugins_lv2_ui -j "$JOBS"

# 4. Locate built sfizz.lv2 bundle.
BUNDLE="$(find "$BUILD_DIR" -maxdepth 5 -type d -name 'sfizz.lv2' | head -n 1)"
if [[ -z "$BUNDLE" || ! -d "$BUNDLE" ]]; then
    echo "ERROR: sfizz.lv2 bundle not found under $BUILD_DIR" >&2
    exit 1
fi

# 5. Copy sfizz.lv2 (including LV2 UI) into the kit's lib/LV2.
if [[ -d "$KIT/Contents/lib" ]]; then
    DEST_LV2="$KIT/Contents/lib/LV2"
else
    DEST_LV2="$KIT/lib/LV2"
fi
mkdir -p "$DEST_LV2"
rm -rf "$DEST_LV2/sfizz.lv2"
cp -R "$BUNDLE" "$DEST_LV2/sfizz.lv2"

# 6. Report size and sha256.
if [[ "$UNAME_S" == "Darwin" ]]; then
    SIZE_BYTES="$(find "$DEST_LV2/sfizz.lv2" -type f -exec stat -f%z {} + 2>/dev/null | awk '{s+=$1} END {print s+0}')"
else
    SIZE_BYTES="$(find "$DEST_LV2/sfizz.lv2" -type f -exec stat -c%s {} + 2>/dev/null | awk '{s+=$1} END {print s+0}')"
fi
echo "Installed: $DEST_LV2/sfizz.lv2 ($SIZE_BYTES bytes)"
while IFS= read -r BIN; do
    [[ -z "$BIN" ]] && continue
    if command -v shasum >/dev/null 2>&1; then
        shasum -a 256 "$BIN"
    else
        sha256sum "$BIN"
    fi
done < <(find "$DEST_LV2/sfizz.lv2" -type f \( -name '*.dylib' -o -name '*.so' -o -name '*.dll' \) | sort)
