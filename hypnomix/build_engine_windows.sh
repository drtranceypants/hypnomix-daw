#!/usr/bin/env bash
# Build and package the headless Hypnomix Engine kit for Windows x64 (native MSYS2 UCRT64).
#
# Runs natively on Windows (e.g. windows-latest in GitHub Actions) inside an MSYS2 UCRT64 shell.
# Produces a self-contained kit directory and zip archive matching hypnomix/app/engine_addon.py:
#   <kit>/
#     COPYING                   GNU General Public License v2+
#     SOURCE.txt                GPL source notice with repo URL and commit SHA
#     bin/
#       hypnomix-engine.exe     Headless engine PE64 executable (auto-sets kit env vars)
#       hypnomix-engine.cmd     Convenience launcher setting ARDOUR_*, VAMP_PATH, LV2_PATH, PATH
#       *.dll                   Engine DLLs + complete transitive UCRT64 runtime DLL closure
#     lib/
#       surfaces/               Control surface DLLs (ardour_mcp_http.dll, etc.)
#       panners/                Panner DLLs
#       backends/               Audio backend DLLs (dummy, portaudio — NO ASIO)
#       LV2/                    Built-in LV2 bundles (ACE + hx-* + LV2 core specs)
#       vamp/                   Vamp analysis plugins (if built)
#     share/                    Engine data, Lua scripts (share/scripts), export formats, etc.
#
# Archive layout: files are zipped at the archive root (bin/, lib/, share/, COPYING, SOURCE.txt)
# so hypnomix/app/engine_addon.py unpack() + kit_problems() accept the archive directly.
#
# Usage:
#   hypnomix/build_engine_windows.sh [options]
#
# Options:
#   --output-dir DIR    Kit staging directory (default: tools/x-win/HypnomixEngine)
#   --archive FILE      Output zip path (default: HypnomixEngine-windows-x64.zip; "" to skip)
#   --source-ref REF    Source ref label written into SOURCE.txt
#   --jobs N            Parallel waf build jobs (default: nproc)
#   --backends LIST     Comma-separated waf backends (default: dummy,portaudio)
#   --skip-configure    Reuse existing build/ configuration
#   --skip-build        Package from existing build/ without rebuilding
#   --check-kit DIR     Verify an existing Windows kit directory and exit
#   -h, --help          Show this help
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
TOP="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD_DIR="$TOP/build"

OUTPUT_DIR="$TOP/tools/x-win/HypnomixEngine"
ARCHIVE="$TOP/HypnomixEngine-windows-x64.zip"
SOURCE_REF=""
JOBS="$(nproc 2>/dev/null || echo 4)"
BACKENDS="dummy,portaudio"
SKIP_CONFIGURE=0
SKIP_BUILD=0
CHECK_KIT_DIR=""

usage() {
	sed -n '2,36p' "$0" | sed 's/^# \{0,1\}//'
}

while [ $# -gt 0 ]; do
	case "$1" in
		--output-dir)     OUTPUT_DIR="$2"; shift 2 ;;
		--archive)        ARCHIVE="$2"; shift 2 ;;
		--source-ref)     SOURCE_REF="$2"; shift 2 ;;
		--jobs|-j)        JOBS="$2"; shift 2 ;;
		--backends)       BACKENDS="$2"; shift 2 ;;
		--skip-configure) SKIP_CONFIGURE=1; shift ;;
		--skip-build)     SKIP_BUILD=1; shift ;;
		--check-kit)      CHECK_KIT_DIR="$2"; shift 2 ;;
		-h|--help)        usage; exit 0 ;;
		*)                echo "Unknown option: $1" >&2; usage >&2; exit 2 ;;
	esac
done

# Windows system DLLs that must never be bundled (provided by Windows OS).
is_windows_system_dll() {
	local lower
	lower="$(printf '%s' "$1" | tr '[:upper:]' '[:lower:]')"
	case "$lower" in
		advapi32.dll|avrt.dll|bcrypt.dll|bcryptprimitives.dll|cfgmgr32.dll|comctl32.dll|comdlg32.dll|\
		crypt32.dll|dbghelp.dll|dnsapi.dll|dsound.dll|dwmapi.dll|dwrite.dll|gdi32.dll|\
		gdiplus.dll|imm32.dll|iphlpapi.dll|kernel32.dll|kernelbase.dll|ksuser.dll|\
		mmdevapi.dll|mpr.dll|msimg32.dll|msvcrt.dll|ncrypt.dll|netapi32.dll|ntdll.dll|\
		ole32.dll|oleaut32.dll|opengl32.dll|powrprof.dll|propsys.dll|psapi.dll|\
		rpcrt4.dll|secur32.dll|setupapi.dll|shell32.dll|shlwapi.dll|ucrtbase.dll|\
		user32.dll|userenv.dll|usp10.dll|uxtheme.dll|version.dll|winhttp.dll|\
		wininet.dll|winmm.dll|winspool.drv|wldap32.dll|ws2_32.dll|wsock32.dll|xmllite.dll|\
		api-ms-win-*.dll|ext-ms-win-*.dll)
			return 0 ;;
		*)
			return 1 ;;
	esac
}

# GUI-only share/ entries omitted from the headless engine kit.
is_gui_only_share() {
	case "$1" in
		themes|icons|pixmaps|splash*|*.ui|*.menus|*.keys|*.colors|*.rc|clearlooks*)
			return 0 ;;
		*)
			return 1 ;;
	esac
}

check_kit() {
	local kit="$1"
	local fails=0
	echo "==> Checking Windows engine kit: $kit"

	# 1. Exact parity with hypnomix/app/engine_addon.py:kit_problems()
	python3 - "$kit" <<'PY' || fails=$((fails + 1))
import os, re, sys, unicodedata
from pathlib import Path

kit = Path(sys.argv[1])
bad = []

if not kit.is_dir() or kit.is_symlink():
    bad.append(f"no engine kit folder: {kit}")
else:
    exe = kit / "bin" / "hypnomix-engine.exe"
    if not (exe.is_file() and not exe.is_symlink()):
        bad.append("missing bin/hypnomix-engine.exe")
    cmd = kit / "bin" / "hypnomix-engine.cmd"
    if not (cmd.is_file() and not cmd.is_symlink()):
        bad.append("missing bin/hypnomix-engine.cmd")

    lic = kit / "COPYING"
    if lic.is_symlink() or not lic.is_file() or lic.stat().st_size == 0 or "GNU GENERAL PUBLIC LICENSE" not in lic.read_text(encoding="utf-8", errors="ignore"):
        bad.append("COPYING missing or lacks GNU GENERAL PUBLIC LICENSE")

    src = kit / "SOURCE.txt"
    notice_tests = (
        re.compile(r"general public licen[sc]e", re.I),
        re.compile(r"version 2|v2|gpl-?2|2 or later", re.I),
        re.compile(r"source", re.I),
        re.compile(r"https?://", re.I),
        re.compile(r"(version|commit|revision|built from)[^A-Za-z0-9\n]+[A-Za-z0-9._-]*[0-9a-f.]{4,}", re.I),
    )
    text = src.read_text(encoding="utf-8", errors="ignore") if src.is_file() and not src.is_symlink() else ""
    if not text.strip() or not all(t.search(text) for t in notice_tests):
        bad.append("SOURCE.txt missing or fails notice checks")

    # Match engine_addon.py HOME_PATH plus private Windows developer home paths
    # (allow Public and public CI/MSYS2 buildbot names like runneradmin/Administrator
    # embedded in upstream Rust-built MSYS2 DLLs such as librsvg/librav1e).
    home_pats = (
        re.compile(rb"/Users/(?!Shared/)[A-Za-z0-9._-]+/"),
        re.compile(rb"[A-Za-z]:[/\\]Users[/\\](?!Public[/\\]|runneradmin[/\\]|Administrator[/\\])[A-Za-z0-9._-]+[/\\]"),
    )
    symlinks = []
    odd_names = []
    home_hits = []
    for dirpath, dirs, files in os.walk(kit):
        for n in sorted(dirs) + sorted(files):
            p = Path(dirpath) / n
            rel = p.relative_to(kit).as_posix()
            if p.is_symlink():
                symlinks.append(rel)
                continue
            if any(unicodedata.category(ch) in ("Cc", "Cf") for ch in n):
                odd_names.append(rel)
            if p.is_file():
                data = p.read_bytes()
                if any(pat.search(data) for pat in home_pats):
                    home_hits.append(rel)
    if symlinks:
        bad.append(f"symlinks present: {symlinks[:5]}")
    if odd_names:
        bad.append(f"control/invisible chars in names: {odd_names[:5]}")
    if home_hits:
        bad.append(f"builder home path found in: {home_hits[:5]}")

    # Backends: dummy + portaudio present, NO ASIO
    backends_dir = kit / "lib" / "backends"
    backend_dlls = sorted(p.name.lower() for p in backends_dir.glob("*.dll")) if backends_dir.is_dir() else []
    if not any("dummy" in n for n in backend_dlls):
        bad.append(f"dummy backend DLL missing (found: {backend_dlls})")
    if not any("portaudio" in n for n in backend_dlls):
        bad.append(f"portaudio backend DLL missing (found: {backend_dlls})")
    if any("asio" in n for n in backend_dlls):
        bad.append(f"ASIO backend DLL must not be bundled: {backend_dlls}")

    # Surfaces: MCP HTTP present
    surfaces_dir = kit / "lib" / "surfaces"
    surface_dlls = sorted(p.name.lower() for p in surfaces_dir.glob("*.dll")) if surfaces_dir.is_dir() else []
    if not any("mcp_http" in n for n in surface_dlls):
        bad.append(f"mcp_http surface DLL missing (found: {surface_dlls})")

    # LV2: ACE and hx-* bundles present
    lv2_dir = kit / "lib" / "LV2"
    lv2_bundles = sorted(p.name for p in lv2_dir.glob("*.lv2")) if lv2_dir.is_dir() else []
    if not any(b.startswith("a-") for b in lv2_bundles):
        bad.append("no ACE (a-*.lv2) bundles in lib/LV2")
    hx_bundles = [b for b in lv2_bundles if b.startswith("hx-")]
    if not hx_bundles:
        bad.append("no HypnoMix (hx-*.lv2) bundles in lib/LV2")
    else:
        print(f"ok   - LV2 bundles: {len(lv2_bundles)} total ({len(hx_bundles)} hx-*)")

    # Lua scripts in share/scripts
    scripts_dir = kit / "share" / "scripts"
    lua_scripts = sorted(p.name for p in scripts_dir.glob("*.lua")) if scripts_dir.is_dir() else []
    if not lua_scripts:
        bad.append("no Lua scripts in share/scripts")
    else:
        print(f"ok   - share/scripts: {len(lua_scripts)} Lua scripts")

if bad:
    for item in bad:
        print(f"FAIL - {item}", file=sys.stderr)
    sys.exit(1)
print("ok   - engine_addon.py kit_problems() parity checks passed")
PY

	# 2. PE64 DLL closure check via Python + objdump (one objdump call per PE file)
	if command -v objdump >/dev/null 2>&1; then
		python3 - "$kit" <<'PY' || fails=$((fails + 1))
import fnmatch, os, re, subprocess, sys
from pathlib import Path

kit = Path(sys.argv[1])
kbin = kit / "bin"
SYS_DLLS = {
    "advapi32.dll", "avrt.dll", "bcrypt.dll", "bcryptprimitives.dll", "cfgmgr32.dll",
    "comctl32.dll", "comdlg32.dll", "crypt32.dll", "cryptbase.dll", "d2d1.dll",
    "d3d11.dll", "dbghelp.dll", "dnsapi.dll", "dsound.dll", "dwmapi.dll", "dwrite.dll",
    "dxgi.dll", "gdi32.dll", "gdiplus.dll", "imm32.dll", "iphlpapi.dll", "kernel32.dll",
    "kernelbase.dll", "ksuser.dll", "mmdevapi.dll", "mpr.dll", "msimg32.dll",
    "msvcrt.dll", "mswsock.dll", "ncrypt.dll", "netapi32.dll", "normaliz.dll",
    "ntdll.dll", "ole32.dll", "oleacc.dll", "oleaut32.dll", "opengl32.dll", "pdh.dll",
    "powrprof.dll", "propsys.dll", "psapi.dll", "rpcrt4.dll", "secur32.dll",
    "setupapi.dll", "shell32.dll", "shlwapi.dll", "ucrtbase.dll", "user32.dll",
    "userenv.dll", "usp10.dll", "uxtheme.dll", "version.dll", "winhttp.dll",
    "wininet.dll", "winmm.dll", "winspool.drv", "wintrust.dll", "wldap32.dll",
    "ws2_32.dll", "wsock32.dll", "xmllite.dll",
}

def is_sys(name: str) -> bool:
    lo = name.lower()
    return lo in SYS_DLLS or fnmatch.fnmatch(lo, "api-ms-win-*.dll") or fnmatch.fnmatch(lo, "ext-ms-win-*.dll")

have = {p.name.lower() for p in kbin.iterdir() if p.is_file()}
dll_re = re.compile(r"DLL Name:\s+(\S+)")
missing = []
pe_count = 0
for root in (kbin, kit / "lib"):
    if not root.is_dir():
        continue
    for p in root.rglob("*"):
        if not p.is_file() or p.suffix.lower() not in (".exe", ".dll"):
            continue
        pe_count += 1
        out = subprocess.run(["objdump", "-p", str(p)], capture_output=True, text=True, errors="replace").stdout
        for dll in dll_re.findall(out):
            if not is_sys(dll) and dll.lower() not in have:
                missing.append((dll, p.relative_to(kit).as_posix()))

if missing:
    for dll, rel in missing[:30]:
        print(f"FAIL - missing DLL '{dll}' required by {rel}", file=sys.stderr)
    sys.exit(1)
print(f"ok   - PE64 DLL closure complete ({pe_count} PE files checked, 0 unresolved non-system DLLs)")
PY
	fi

	if [ "$fails" -gt 0 ]; then
		echo "ERROR: kit verification failed ($fails check(s) failed)" >&2
		return 1
	fi
	echo "==> Kit check passed: $kit"
}

if [ -n "$CHECK_KIT_DIR" ]; then
	check_kit "$CHECK_KIT_DIR"
	exit 0
fi

cd "$TOP"

export PATH="/ucrt64/bin:$PATH"
UCRT_WIN="$(cygpath -m /ucrt64)"

# Refuse ASIO: Steinberg ASIO SDK licence is not accepted.
if [ -f "/ucrt64/include/pa_asio.h" ]; then
	echo "ERROR: /ucrt64/include/pa_asio.h is present; Steinberg ASIO SDK must not be used." >&2
	exit 1
fi
case ",$BACKENDS," in
	*,asio,*)
		echo "ERROR: ASIO backend is forbidden (Steinberg ASIO SDK licence not accepted)." >&2
		exit 1
		;;
esac

export CC="$(cygpath -m /ucrt64/bin/gcc.exe)"
export CXX="$(cygpath -m /ucrt64/bin/g++.exe)"
export AR="$(cygpath -m /ucrt64/bin/ar.exe)"
export RANLIB="$(cygpath -m /ucrt64/bin/ranlib.exe)"
export STRIP="$(cygpath -m /ucrt64/bin/strip.exe)"
export WINRC="$(cygpath -m /ucrt64/bin/windres.exe)"

if [ -x /ucrt64/bin/ccache.exe ]; then
	CCACHE_BIN="$TOP/.ccache-bin"
	mkdir -p "$CCACHE_BIN"
	cp -f /ucrt64/bin/ccache.exe "$CCACHE_BIN/gcc.exe"
	cp -f /ucrt64/bin/ccache.exe "$CCACHE_BIN/g++.exe"
	export CC="$(cygpath -m "$CCACHE_BIN/gcc.exe")"
	export CXX="$(cygpath -m "$CCACHE_BIN/g++.exe")"
	ccache -z || true
fi

export PKG_CONFIG_PATH="${UCRT_WIN}/lib/pkgconfig;${UCRT_WIN}/share/pkgconfig"
export CPPFLAGS="-I${UCRT_WIN}/include"
export LDFLAGS="-L${UCRT_WIN}/lib"

if [ "$SKIP_CONFIGURE" -eq 0 ] && [ "$SKIP_BUILD" -eq 0 ]; then
	echo "==> Configuring Ardour/Hypnomix engine (backends: $BACKENDS)"
	python3 ./waf configure \
		--program-name=Hypnomix \
		--check-c-compiler=gcc \
		--check-cxx-compiler=g++ \
		--keepflags \
		--dist-target=mingw \
		--no-dr-mingw \
		--also-include="${UCRT_WIN}/include" \
		--prefix="${UCRT_WIN}" \
		--libdir="${UCRT_WIN}/lib" \
		--configdir="${UCRT_WIN}/etc" \
		--optimize \
		--cxx17 \
		--no-phone-home \
		--ptformat \
		--with-backends="$BACKENDS"
fi

if [ "$SKIP_BUILD" -eq 0 ]; then
	echo "==> Building with -j$JOBS"
	python3 ./waf build -j"$JOBS"
fi

echo "==> Staging self-contained Windows x64 engine kit at $OUTPUT_DIR"
rm -rf "$OUTPUT_DIR"
KBIN="$OUTPUT_DIR/bin"
KLIB="$OUTPUT_DIR/lib"
KSHARE="$OUTPUT_DIR/share"
mkdir -p "$KBIN" "$KLIB/surfaces" "$KLIB/panners" "$KLIB/backends" "$KLIB/LV2" "$KLIB/vamp" "$KSHARE"

# 1. Licence & source notice (required by engine_addon.py:kit_problems())
cp -p "$TOP/COPYING" "$OUTPUT_DIR/COPYING"
COMMIT_SHA="$(git -C "$TOP" rev-parse HEAD 2>/dev/null || echo unknown)"
REF_LABEL="${SOURCE_REF:-$(git -C "$TOP" rev-parse --abbrev-ref HEAD 2>/dev/null || echo unknown)}"
cat > "$OUTPUT_DIR/SOURCE.txt" <<EOF
HypnoMix Studio Engine (based on Ardour)
Licence: GNU General Public License, version 2 or later (see COPYING).
Source: https://github.com/drtranceypants/hypnomix-daw
Built from commit: ${COMMIT_SHA} (${REF_LABEL})
Platform: windows-x64 (MSYS2 UCRT64, backends: ${BACKENDS}, no ASIO)
EOF

# 2. Headless engine executable + out-of-process plugin scanners (if built)
cp -p "$BUILD_DIR/hypnomix/engine/hypnomix-engine.exe" "$KBIN/hypnomix-engine.exe"
for scanner in ardour-vst3-scanner.exe ardour-vst-scanner.exe; do
	if [ -f "$BUILD_DIR/hypnomix/engine/$scanner" ]; then
		cp -p "$BUILD_DIR/hypnomix/engine/$scanner" "$KBIN/$scanner"
	fi
done

# 3. Core engine DLLs from build/libs/ into bin/ (Windows DLL search order)
find "$BUILD_DIR/libs" -maxdepth 4 -name '*.dll' -exec cp -p {} "$KBIN/" \;

# 4. Surfaces, panners, requested backends only
find "$BUILD_DIR/libs/surfaces" -maxdepth 2 -name '*.dll' -exec cp -p {} "$KLIB/surfaces/" \;
find "$BUILD_DIR/libs/panners" -maxdepth 2 -name '*.dll' -exec cp -p {} "$KLIB/panners/" \;
IFS=',' read -r -a BACKEND_LIST <<< "$BACKENDS"
for b in "${BACKEND_LIST[@]}"; do
	if [ -d "$BUILD_DIR/libs/backends/$b" ]; then
		find "$BUILD_DIR/libs/backends/$b" -maxdepth 2 -name '*.dll' -exec cp -p {} "$KLIB/backends/" \;
	fi
done

# 5. Built-in LV2 plug-ins (ACE + hx-* + LV2 core specs), dereferencing symlinks
if [ -d "$BUILD_DIR/libs/LV2" ]; then
	cp -rL "$BUILD_DIR/libs/LV2/." "$KLIB/LV2/"
fi
for b in "$BUILD_DIR"/libs/plugins/*.lv2; do
	[ -d "$b" ] && cp -rL "$b" "$KLIB/LV2/"
done
if [ -d "/ucrt64/lib/lv2" ]; then
	for spec in /ucrt64/lib/lv2/*.lv2; do
		[ -d "$spec" ] || continue
		base="$(basename "$spec")"
		if [ ! -d "$KLIB/LV2/$base" ]; then
			cp -rL "$spec" "$KLIB/LV2/"
		fi
	done
fi

# 6. Vamp plugins (if built)
for vamp in \
	"$BUILD_DIR/libs/vamp-plugins/ardourvampplugins.dll" \
	"$BUILD_DIR/libs/vamp-plugins/libardourvampplugins.dll" \
	"$BUILD_DIR/libs/vamp-pyin/ardourvamppyin.dll" \
	"$BUILD_DIR/libs/vamp-pyin/libardourvamppyin.dll"
do
	[ -f "$vamp" ] && cp -p "$vamp" "$KLIB/vamp/"
done

# 7. Share data (engine config, export formats, templates, Lua scripts, etc.), dereferencing symlinks
for sub in export mcp midi_maps osc patchfiles rdf scripts templates web_surfaces; do
	if [ -d "$TOP/share/$sub" ]; then
		cp -rL "$TOP/share/$sub" "$KSHARE/"
	fi
done
# Ardour's example/test Lua (_*.lua, __*.lua) is not installed on the Mac either; one carries a /home/user/ path the
# app's kit check refuses
find "$KSHARE/scripts" -maxdepth 1 -name '_*.lua' -delete 2>/dev/null || true
for f in "$TOP"/share/*; do
	[ -f "$f" ] || continue
	base="$(basename "$f")"
	if ! is_gui_only_share "$base"; then
		cp -pL "$f" "$KSHARE/"
	fi
done

# 8. Resolve complete transitive PE64 DLL closure into bin/ via Python + objdump
UCRT_BIN_WIN="${UCRT_WIN}/bin"
echo "==> Resolving transitive PE64 DLL closure from ${UCRT_BIN_WIN}"
python3 - "$KBIN" "$KLIB" "$BUILD_DIR/libs" "$UCRT_BIN_WIN" <<'PY'
import fnmatch, re, shutil, subprocess, sys
from pathlib import Path

kbin = Path(sys.argv[1])
klib = Path(sys.argv[2])
build_libs = Path(sys.argv[3])
ucrt_bin = Path(sys.argv[4])

if not ucrt_bin.is_dir():
    sys.exit(f"ERROR: UCRT64 bin directory not found: {ucrt_bin}")

SYS_DLLS = {
    "advapi32.dll", "avrt.dll", "bcrypt.dll", "bcryptprimitives.dll", "cfgmgr32.dll",
    "comctl32.dll", "comdlg32.dll", "crypt32.dll", "cryptbase.dll", "d2d1.dll",
    "d3d11.dll", "dbghelp.dll", "dnsapi.dll", "dsound.dll", "dwmapi.dll", "dwrite.dll",
    "dxgi.dll", "gdi32.dll", "gdiplus.dll", "imm32.dll", "iphlpapi.dll", "kernel32.dll",
    "kernelbase.dll", "ksuser.dll", "mmdevapi.dll", "mpr.dll", "msimg32.dll",
    "msvcrt.dll", "mswsock.dll", "ncrypt.dll", "netapi32.dll", "normaliz.dll",
    "ntdll.dll", "ole32.dll", "oleacc.dll", "oleaut32.dll", "opengl32.dll", "pdh.dll",
    "powrprof.dll", "propsys.dll", "psapi.dll", "rpcrt4.dll", "secur32.dll",
    "setupapi.dll", "shell32.dll", "shlwapi.dll", "ucrtbase.dll", "user32.dll",
    "userenv.dll", "usp10.dll", "uxtheme.dll", "version.dll", "winhttp.dll",
    "wininet.dll", "winmm.dll", "winspool.drv", "wintrust.dll", "wldap32.dll",
    "ws2_32.dll", "wsock32.dll", "xmllite.dll",
}

def is_sys(name: str) -> bool:
    lo = name.lower()
    return lo in SYS_DLLS or fnmatch.fnmatch(lo, "api-ms-win-*.dll") or fnmatch.fnmatch(lo, "ext-ms-win-*.dll")

# Index available DLLs once
sources: dict[str, Path] = {}
for p in ucrt_bin.glob("*.dll"):
    if p.is_file():
        sources.setdefault(p.name.lower(), p)
ucrt_count = len(sources)
if build_libs.is_dir():
    for p in build_libs.rglob("*.dll"):
        if p.is_file():
            sources.setdefault(p.name.lower(), p)
if ucrt_count == 0:
    sys.exit(f"ERROR: No DLLs found in UCRT64 bin directory: {ucrt_bin}")

have = {p.name.lower() for p in kbin.iterdir() if p.is_file()}
queue = [
    p for root in (kbin, klib) if root.is_dir()
    for p in root.rglob("*")
    if p.is_file() and p.suffix.lower() in (".exe", ".dll")
]
visited: set[Path] = set()
dll_re = re.compile(r"DLL Name:\s+(\S+)")
copied = 0

while queue:
    pe = queue.pop()
    if pe in visited:
        continue
    visited.add(pe)
    out = subprocess.run(["objdump", "-p", str(pe)], capture_output=True, text=True, errors="replace").stdout
    for dll in dll_re.findall(out):
        lo = dll.lower()
        if is_sys(dll) or lo in have:
            continue
        src = sources.get(lo)
        if src is not None:
            dst = kbin / src.name
            shutil.copy2(src, dst, follow_symlinks=True)
            have.add(lo)
            queue.append(dst)
            copied += 1

print(f"Copied {copied} transitive DLL(s) into {kbin} ({len(visited)} PE files scanned)")
PY

# 9. Convenience Windows launcher script (bin/hypnomix-engine.cmd)
printf '%s\r\n' \
	'@echo off' \
	'setlocal' \
	'set "KIT=%~dp0.."' \
	'set "PATH=%KIT%\bin;%PATH%"' \
	'set "ARDOUR_DATA_PATH=%KIT%\share"' \
	'set "ARDOUR_CONFIG_PATH=%KIT%\share"' \
	'set "ARDOUR_INSTANT_XML_PATH=%KIT%\share"' \
	'set "ARDOUR_DLL_PATH=%KIT%\lib;%KIT%\bin"' \
	'set "ARDOUR_BACKEND_PATH=%KIT%\lib\backends"' \
	'set "ARDOUR_SURFACES_PATH=%KIT%\lib\surfaces"' \
	'set "ARDOUR_PANNER_PATH=%KIT%\lib\panners"' \
	'set "VAMP_PATH=%KIT%\lib\vamp"' \
	'set "LV2_PATH=%KIT%\lib\LV2"' \
	'"%KIT%\bin\hypnomix-engine.exe" %*' > "$KBIN/hypnomix-engine.cmd"

# 10. Verify kit before archiving
check_kit "$OUTPUT_DIR"

# 11. Package zip archive (contents at root of zip for engine_addon.py) + .sha256
if [ -n "$ARCHIVE" ]; then
	case "$ARCHIVE" in
		/*) ARCHIVE_ABS="$ARCHIVE" ;;
		*)  ARCHIVE_ABS="$TOP/$ARCHIVE" ;;
	esac
	rm -f "$ARCHIVE_ABS" "${ARCHIVE_ABS}.sha256"
	(cd "$OUTPUT_DIR" && zip -qr "$ARCHIVE_ABS" .)
	(cd "$(dirname "$ARCHIVE_ABS")" && sha256sum "$(basename "$ARCHIVE_ABS")" | tee "$(basename "$ARCHIVE_ABS").sha256")
	ls -lh "$ARCHIVE_ABS"
fi

echo "==> Windows x64 engine kit ready at $OUTPUT_DIR"
