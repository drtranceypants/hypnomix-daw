#!/usr/bin/env bash
# Build and package the standalone x86_64 macOS HypnomixEngine kit.
#
# Uses Ardour's macOS waf build options with -arch x86_64 and packages a
# separate darwin-x86_64 engine kit (not universal2, to avoid nearly doubling
# the ~103 MB kit size for every Apple Silicon and Intel user).
#
# Usage:
#   hypnomix/build_engine_macos_x64.sh [OPTIONS]
#
# Options:
#   --prefix DIR         x86_64 dependency prefix (default: /opt/local if present, else /usr/local)
#   --output-dir DIR     output kit directory (default: tools/osx_packaging/HypnomixEngine-x86_64)
#   --tarball PATH       output .tar.gz path (default: HypnomixEngine-darwin-x86_64.tar.gz)
#   --entitlements FILE  entitlements plist (default: tools/osx_packaging/entitlements.plist)
#   --sign-id ID         codesign identity (default: "-" ad-hoc with hardened runtime)
#   --extra-lv2-dir DIR  optional directory of prebuilt x86_64 LV2 bundles (dragonfly, sfizz) to copy
#   --backends LIST      waf --with-backends value (default: dummy,coreaudio)
#   --jobs N             parallel build jobs (default: sysctl -n hw.ncpu)
#   --check-kit DIR      only verify an existing x86_64 kit (lipo/file + fix_bundle.py --check-kit)
#   --dry-run            print the planned commands without running them

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PREFIX=""
OUTPUT_DIR="$REPO_ROOT/tools/osx_packaging/HypnomixEngine-x86_64"
TARBALL="$REPO_ROOT/HypnomixEngine-darwin-x86_64.tar.gz"
ENTITLEMENTS="$REPO_ROOT/tools/osx_packaging/entitlements.plist"
SIGN_ID="-"
EXTRA_LV2_DIR=""
BACKENDS="dummy,coreaudio"
JOBS="$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"
CHECK_KIT=""
DRY_RUN=0

while [ $# -gt 0 ]; do
  case "$1" in
    --prefix)        PREFIX="$2"; shift 2 ;;
    --output-dir)    OUTPUT_DIR="$2"; shift 2 ;;
    --tarball)       TARBALL="$2"; shift 2 ;;
    --entitlements)  ENTITLEMENTS="$2"; shift 2 ;;
    --sign-id)       SIGN_ID="$2"; shift 2 ;;
    --extra-lv2-dir) EXTRA_LV2_DIR="$2"; shift 2 ;;
    --backends)      BACKENDS="$2"; shift 2 ;;
    --jobs)          JOBS="$2"; shift 2 ;;
    --check-kit)     CHECK_KIT="$2"; shift 2 ;;
    --dry-run)       DRY_RUN=1; shift ;;
    -h|--help)
      sed -n '2,22p' "$0" | sed 's/^# \{0,1\}//'
      exit 0
      ;;
    *)
      echo "Unknown option: $1" >&2
      exit 2
      ;;
  esac
done

if [ -z "$PREFIX" ]; then
  if [ -d /opt/local/lib/pkgconfig ]; then
    PREFIX="/opt/local"
  else
    PREFIX="/usr/local"
  fi
fi

run_cmd() {
  if [ "$DRY_RUN" -eq 1 ]; then
    printf '[dry-run]'
    printf ' %q' "$@"
    printf '\n'
  else
    "$@"
  fi
}

verify_kit_x86_64() {
  local kit="$1"
  echo "==> Verifying x86_64 architecture and self-containment: $kit"
  run_cmd python3 "$REPO_ROOT/hypnomix/fix_bundle.py" --check-kit "$kit" --arch x86_64
  if [ "$DRY_RUN" -eq 0 ]; then
    file "$kit/lib/hypnomix-engine"
    lipo -info "$kit/lib/hypnomix-engine"
  else
    echo "[dry-run] file $kit/lib/hypnomix-engine && lipo -info $kit/lib/hypnomix-engine"
  fi
}

if [ -n "$CHECK_KIT" ]; then
  verify_kit_x86_64 "$CHECK_KIT"
  exit 0
fi

# Build environment targeting x86_64 macOS
export HYPNOMIX_DEP_PREFIX="$PREFIX"
export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig:$PREFIX/share/pkgconfig"
for extra_pc in "$PREFIX"/libexec/*/lib/pkgconfig "$PREFIX"/opt/*/lib/pkgconfig; do
  if [ -d "$extra_pc" ]; then
    PKG_CONFIG_PATH="$PKG_CONFIG_PATH:$extra_pc"
  fi
done

ARCH_FLAGS="-arch x86_64 -mmacosx-version-min=11.0 -DDISABLE_VISIBILITY"
export CPPFLAGS="-I$PREFIX/include"
export CFLAGS="$ARCH_FLAGS -I$PREFIX/include"
export CXXFLAGS="$ARCH_FLAGS -I$PREFIX/include"
export LDFLAGS="-arch x86_64 -mmacosx-version-min=11.0 -L$PREFIX/lib"
export LINKFLAGS="-arch x86_64 -mmacosx-version-min=11.0 -L$PREFIX/lib"

echo "==> Target: darwin-x86_64 (separate kit)"
echo "==> Prefix: $PREFIX"
echo "==> Output: $OUTPUT_DIR"
echo "==> Entitlements: $ENTITLEMENTS"

cd "$REPO_ROOT"

# 1. Configure and build headless engine + bundled LV2 plug-ins (ACE + hx-*)
run_cmd ./waf configure \
  --optimize \
  --cxx17 \
  --no-phone-home \
  --ptformat \
  --with-backends="$BACKENDS" \
  --dist-target=osx \
  --prefix="$PREFIX"

run_cmd ./waf build -j "$JOBS"

# 3. Package app bundle and extract the self-contained HypnomixEngine kit
# Note: osx_build may fail on GUI-only MacPorts dylibs (e.g. librsvg headerpad) after
# staging the bundle; fix_bundle.py --engine-kit extracts only the headless engine closure.
run_cmd bash -c "cd '$REPO_ROOT/tools/osx_packaging' && (./osx_build --hypnomix --public || true)"

APP_BUNDLE="$REPO_ROOT/tools/osx_packaging/Hypnomix.app"
if [ ! -d "$APP_BUNDLE" ] && [ -d "$REPO_ROOT/tools/osx_packaging/Ardour9.app" ]; then
  APP_BUNDLE="$REPO_ROOT/tools/osx_packaging/Ardour9.app"
fi
run_cmd python3 "$REPO_ROOT/hypnomix/fix_bundle.py" "$APP_BUNDLE" --engine-kit "$OUTPUT_DIR"

# 4. Copy any externally built x86_64 LV2 bundles (dragonfly, sfizz) into kit lib/LV2
if [ -n "$EXTRA_LV2_DIR" ] && [ -d "$EXTRA_LV2_DIR" ]; then
  echo "==> Copying extra x86_64 LV2 bundles from $EXTRA_LV2_DIR"
  for bundle in "$EXTRA_LV2_DIR"/*.lv2; do
    [ -d "$bundle" ] || continue
    run_cmd rm -rf "$OUTPUT_DIR/lib/LV2/$(basename "$bundle")"
    run_cmd cp -R "$bundle" "$OUTPUT_DIR/lib/LV2/"
  done
fi

# 5. Sign every Mach-O binary in the kit with hardened runtime + disable-library-validation
echo "==> Signing x86_64 kit with hardened runtime and entitlements ($ENTITLEMENTS)"
if [ "$DRY_RUN" -eq 1 ]; then
  echo "[dry-run] codesign --force --options runtime --entitlements $ENTITLEMENTS --sign $SIGN_ID <all Mach-O files in $OUTPUT_DIR>"
else
  python3 - "$OUTPUT_DIR" "$ENTITLEMENTS" "$SIGN_ID" <<'PY'
import sys
from pathlib import Path
sys.path.insert(0, str(Path("hypnomix").resolve()))
import fix_bundle
kit, ent, sign_id = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3]
n = fix_bundle.sign_all(kit, entitlements=ent, sign_id=sign_id)
print(f"Signed {n} Mach-O files with hardened runtime + {ent.name}")
PY
fi

# 6. Verify architecture (x86_64), self-containment, and signatures
verify_kit_x86_64 "$OUTPUT_DIR"

# 7. Create tarball and record size + sha256
run_cmd tar -czf "$TARBALL" -C "$(dirname "$OUTPUT_DIR")" "$(basename "$OUTPUT_DIR")"
if [ "$DRY_RUN" -eq 0 ]; then
  shasum -a 256 "$TARBALL" | tee "${TARBALL}.sha256"
  ls -lh "$TARBALL"
else
  echo "[dry-run] shasum -a 256 $TARBALL > ${TARBALL}.sha256"
fi
