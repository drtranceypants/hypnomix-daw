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
#   --source-ref REF     source ref/tag label written into SOURCE.txt (optional)
#   --check-kit DIR      only verify an existing x86_64 kit (lipo/file + fix_bundle.py + layout)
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
SOURCE_REF=""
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
    --source-ref)    SOURCE_REF="$2"; shift 2 ;;
    --check-kit)     CHECK_KIT="$2"; shift 2 ;;
    --dry-run)       DRY_RUN=1; shift ;;
    -h|--help)
      sed -n '2,23p' "$0" | sed 's/^# \{0,1\}//'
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
  echo "==> Verifying x86_64 architecture, self-containment, and app kit layout: $kit"
  run_cmd python3 "$REPO_ROOT/hypnomix/fix_bundle.py" --check-kit "$kit" --arch x86_64 --max-minos 11.0
  if [ "$DRY_RUN" -eq 1 ]; then
    echo "[dry-run] check otool -L (no /opt/local or /opt/homebrew), minos 11.0, backends, share/scripts, COPYING, SOURCE.txt, symlinks, home paths"
    return 0
  fi

  file "$kit/lib/hypnomix-engine"
  lipo -info "$kit/lib/hypnomix-engine"

  python3 - "$kit" <<'PY'
import os, re, subprocess, sys
from pathlib import Path

kit = Path(sys.argv[1]).resolve()
errors = []

# 1. Required entrypoints, licence, source notice
for rel in ("bin/hypnomix-engine", "lib/hypnomix-engine"):
    p = kit / rel
    if not (p.is_file() and not p.is_symlink() and os.access(p, os.X_OK)):
        errors.append(f"missing executable {rel}")

copying = kit / "COPYING"
if not copying.is_file() or "GNU GENERAL PUBLIC LICENSE" not in copying.read_text(encoding="utf-8", errors="ignore"):
    errors.append("missing or invalid COPYING at kit root")

src_txt = kit / "SOURCE.txt"
stext = src_txt.read_text(encoding="utf-8", errors="ignore") if src_txt.is_file() else ""
notice_tests = (
    re.compile(r"general public licen[sc]e", re.I),
    re.compile(r"version 2|v2|gpl-?2|2 or later", re.I),
    re.compile(r"source", re.I),
    re.compile(r"https?://", re.I),
    re.compile(r"(version|commit|revision|built from)[^A-Za-z0-9\n]+[A-Za-z0-9._-]*[0-9a-f.]{4,}", re.I),
)
if not stext.strip() or not all(t.search(stext) for t in notice_tests):
    errors.append("missing or incomplete SOURCE.txt at kit root")

# 2. CoreAudio and Dummy backends
backends_dir = kit / "lib" / "backends"
backends = [p.name for p in backends_dir.iterdir()] if backends_dir.is_dir() else []
if not any("coreaudio" in b.lower() for b in backends):
    errors.append(f"CoreAudio backend missing in lib/backends (found: {backends})")
if not any("dummy" in b.lower() for b in backends):
    errors.append(f"Dummy backend missing in lib/backends (found: {backends})")

# 3. Lua scripts in share/scripts
scripts_dir = kit / "share" / "scripts"
lua_files = list(scripts_dir.glob("*.lua")) if scripts_dir.is_dir() else []
if not lua_files:
    errors.append("no Lua scripts found in share/scripts")

# 4. No symlinks anywhere in kit (required by engine_addon.kit_problems)
links = [str(p.relative_to(kit)) for p in kit.rglob("*") if p.is_symlink()]
if links:
    errors.append(f"symlinks present in kit: {links[:5]}")

# 5. No /opt/local or /opt/homebrew in any Mach-O otool -L
bad_deps = []
for p in kit.rglob("*"):
    if not p.is_file() or p.is_symlink():
        continue
    try:
        head = p.read_bytes()[:4]
    except OSError:
        continue
    if head not in (b"\xcf\xfa\xed\xfe", b"\xfe\xed\xfa\xcf", b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca"):
        continue
    out = subprocess.run(["otool", "-L", str(p)], capture_output=True, text=True).stdout
    for line in out.splitlines()[1:]:
        dep = line.strip().split(" (")[0]
        if dep.startswith("/opt/local") or dep.startswith("/opt/homebrew"):
            bad_deps.append(f"{p.relative_to(kit)} -> {dep}")
if bad_deps:
    errors.append(f"forbidden /opt/local or /opt/homebrew refs: {bad_deps[:5]}")

# 6. Minimum macOS deployment target <= 11.0 on EVERY Mach-O in the kit
minos_counts = {}
bad_minos = []
highest_minos = None
for p in sorted(kit.rglob("*")):
    if not p.is_file() or p.is_symlink():
        continue
    try:
        head = p.read_bytes()[:4]
    except OSError:
        continue
    if head not in (b"\xcf\xfa\xed\xfe", b"\xfe\xed\xfa\xcf", b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca"):
        continue
    otool_l = subprocess.run(["otool", "-l", str(p)], capture_output=True, text=True).stdout
    m_minos = re.search(r"LC_BUILD_VERSION[\s\S]{0,200}?minos\s+(\d+)\.(\d+)", otool_l)
    if not m_minos:
        m_minos = re.search(r"cmd LC_VERSION_MIN_MACOSX[\s\S]{0,120}?version\s+(\d+)\.(\d+)", otool_l)
    if m_minos:
        ver = (int(m_minos.group(1)), int(m_minos.group(2)))
        ver_s = f"{ver[0]}.{ver[1]}"
        minos_counts[ver_s] = minos_counts.get(ver_s, 0) + 1
        if highest_minos is None or ver > highest_minos:
            highest_minos = ver
        if ver > (11, 0):
            bad_minos.append(f"{p.relative_to(kit)} ({ver_s})")
    else:
        bad_minos.append(f"{p.relative_to(kit)} (unknown)")
if highest_minos is not None:
    print(f"Kit min macOS distribution: {sorted(minos_counts.items())}, highest: {highest_minos[0]}.{highest_minos[1]}")
if bad_minos:
    errors.append(f"Mach-Os with min macOS > 11.0 ({len(bad_minos)}): {bad_minos[:10]}")

# 7. No /Users/<name>/ home paths in any file (required by engine_addon.kit_problems)
home_rx = re.compile(rb"/Users/(?!Shared/)[A-Za-z0-9._-]+/")
home_hits = []
for p in kit.rglob("*"):
    if not p.is_file() or p.is_symlink():
        continue
    try:
        data = p.read_bytes()
    except OSError:
        continue
    if home_rx.search(data):
        home_hits.append(str(p.relative_to(kit)))
if home_hits:
    errors.append(f"builder home path (/Users/...) found in: {home_hits[:5]}")

if errors:
    for e in errors:
        print(f"KIT CHECK FAIL: {e}", file=sys.stderr)
    sys.exit(1)

print(f"Kit layout OK: {len(backends)} backends ({', '.join(sorted(backends))}), {len(lua_files)} Lua scripts, COPYING, SOURCE.txt, 0 symlinks, 0 /opt/* refs, 0 /Users/* paths")
PY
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

PREFIX_MAP="-ffile-prefix-map=$REPO_ROOT=/src -ffile-prefix-map=$HOME=/build"
ARCH_FLAGS="-arch x86_64 -mmacosx-version-min=11.0 -DDISABLE_VISIBILITY $PREFIX_MAP"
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

# waf embeds CFLAGS/CXXFLAGS (which include -ffile-prefix-map=$REPO_ROOT=...) into
# libs/ardour/config_text.cc; strip builder home/repo paths so libardour.dylib stays clean.
if [ "$DRY_RUN" -eq 0 ] && [ -f "$REPO_ROOT/libs/ardour/config_text.cc" ]; then
  python3 - "$REPO_ROOT/libs/ardour/config_text.cc" "$REPO_ROOT" "$HOME" <<'PY'
import re, sys
p, repo, home = sys.argv[1], sys.argv[2], sys.argv[3]
s = open(p, "r", encoding="utf-8").read()
s = s.replace(repo, "/src")
if home and home != "/":
    s = s.replace(home, "/build")
s = re.sub(r"/Users/(?!Shared/)[A-Za-z0-9._-]+/", "/build/", s)
open(p, "w", encoding="utf-8").write(s)
PY
fi

run_cmd ./waf build -j "$JOBS"

# 2. Package app bundle and extract the self-contained HypnomixEngine kit
# Pass --nodmg so osx_build leaves the staged .app bundle in place instead of
# packing it into a DMG and deleting it.
run_cmd bash -c "cd '$REPO_ROOT/tools/osx_packaging' && (./osx_build --hypnomix --public --nodmg || true)"

APP_BUNDLE=""
for candidate in \
  "$REPO_ROOT/tools/osx_packaging/Hypnomix.app" \
  "$REPO_ROOT/tools/osx_packaging/Ardour9.app" \
  "$REPO_ROOT/tools/osx_packaging"/*/Hypnomix.app \
  "$REPO_ROOT/tools/osx_packaging"/*/Ardour9.app; do
  if [ -d "$candidate/Contents" ]; then
    APP_BUNDLE="$candidate"
    break
  fi
done
if [ -z "$APP_BUNDLE" ] && [ "$DRY_RUN" -eq 0 ]; then
  echo "ERROR: could not find packaged .app bundle under $REPO_ROOT/tools/osx_packaging" >&2
  exit 1
fi
run_cmd python3 "$REPO_ROOT/hypnomix/fix_bundle.py" "${APP_BUNDLE:-$REPO_ROOT/tools/osx_packaging/Hypnomix.app}" --engine-kit "$OUTPUT_DIR"

# 3. Copy any externally built x86_64 LV2 bundles (dragonfly, sfizz) into kit lib/LV2
if [ -n "$EXTRA_LV2_DIR" ] && [ -d "$EXTRA_LV2_DIR" ]; then
  echo "==> Copying extra x86_64 LV2 bundles from $EXTRA_LV2_DIR"
  for bundle in "$EXTRA_LV2_DIR"/*.lv2; do
    [ -d "$bundle" ] || continue
    run_cmd rm -rf "$OUTPUT_DIR/lib/LV2/$(basename "$bundle")"
    run_cmd cp -R "$bundle" "$OUTPUT_DIR/lib/LV2/"
  done
fi

# 4. Add GPL licence and SOURCE.txt required by hypnomix/app/engine_addon.py
echo "==> Writing COPYING and SOURCE.txt into $OUTPUT_DIR"
if [ "$DRY_RUN" -eq 1 ]; then
  echo "[dry-run] cp $REPO_ROOT/COPYING $OUTPUT_DIR/COPYING && write $OUTPUT_DIR/SOURCE.txt"
else
  cp "$REPO_ROOT/COPYING" "$OUTPUT_DIR/COPYING"
  GIT_SHA="$(git -C "$REPO_ROOT" rev-parse --short=12 HEAD 2>/dev/null || echo unknown)"
  REF_LABEL="${SOURCE_REF:-$(git -C "$REPO_ROOT" describe --tags --exact-match 2>/dev/null || git -C "$REPO_ROOT" rev-parse --abbrev-ref HEAD 2>/dev/null || echo unknown)}"
  cat > "$OUTPUT_DIR/SOURCE.txt" <<EOF
HypnoMix Studio Engine (macOS x86_64)
Licence: GNU General Public License, version 2 or later (see COPYING).
Source code: https://github.com/drtranceypants/hypnomix-daw
Built from commit: ${GIT_SHA} (ref: ${REF_LABEL})
EOF
fi

# 5. Dereference any symlinks in the kit (engine_addon.kit_problems refuses symlinks)
echo "==> Dereferencing any symlinks in $OUTPUT_DIR"
if [ "$DRY_RUN" -eq 1 ]; then
  echo "[dry-run] replace symlinks inside $OUTPUT_DIR with regular copies"
else
  python3 - "$OUTPUT_DIR" <<'PY'
import os, shutil, sys
from pathlib import Path

kit = Path(sys.argv[1]).resolve()
count = 0
for p in sorted(kit.rglob("*")):
    if p.is_symlink():
        target = p.resolve(strict=True)
        p.unlink()
        if target.is_dir():
            shutil.copytree(target, p, symlinks=False)
        else:
            shutil.copy2(target, p)
        count += 1
print(f"Dereferenced {count} symlinks in {kit}")
PY
fi

# 6. Sign every Mach-O binary in the kit with hardened runtime + disable-library-validation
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
n = fix_bundle.sign_all(kit, identity=sign_id, entitlements=ent)
print(f"Signed {n} Mach-O files with hardened runtime + {ent.name}")
PY
fi

# 7. Verify architecture (x86_64), self-containment, signatures, and app kit layout
verify_kit_x86_64 "$OUTPUT_DIR"

# 8. Create tarball (kit root contents directly at archive root, matching engine_addon.py) and record sha256
run_cmd tar -czf "$TARBALL" -C "$OUTPUT_DIR" bin lib share COPYING SOURCE.txt
if [ "$DRY_RUN" -eq 0 ]; then
  (cd "$(dirname "$TARBALL")" && shasum -a 256 "$(basename "$TARBALL")") | tee "${TARBALL}.sha256"
  ls -lh "$TARBALL"
else
  echo "[dry-run] shasum -a 256 $TARBALL > ${TARBALL}.sha256"
fi
