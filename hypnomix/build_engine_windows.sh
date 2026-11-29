#!/usr/bin/env bash
# Build and package the headless Hypnomix Engine kit for Windows x86-64 (MinGW-w64 cross-build).
#
# Runs on a Linux host (e.g. Ubuntu 22.04 in GitHub Actions) using Ardour's
# MinGW-w64 cross-compilation model (tools/x-win/compile.sh & tools/x-win/package.sh)
# against a prebuilt mingw64 dependency stack (win-stack-w64).
#
# Produces a self-contained Windows x64 kit directory (zipped into
# HypnomixEngine-windows-x86_64.zip by CI):
#   HypnomixEngine/
#     bin/
#       hypnomix-engine.cmd     Launcher setting ARDOUR_*, VAMP_PATH, LV2_PATH, PATH
#       hypnomix-engine.exe     Headless engine PE64 executable
#       *.dll                   Engine DLLs, depstack DLLs, MinGW runtime DLLs
#     lib/
#       surfaces/               Control surface DLLs (MCP HTTP, WebSockets, etc.)
#       panners/                Panner DLLs
#       backends/               Audio backend DLLs (dummy, portaudio)
#       LV2/                    Built-in LV2 bundles (ACE + hx-* + LV2 core specs)
#       ladspa/                 LADSPA plugins (if any)
#       vamp/                   Vamp analysis plugins
#     share/                    Engine data & config (GUI-only assets omitted)
#
# Audio backend notes:
#   Default backend list is "dummy,portaudio" (ASIO-free: WASAPI / DirectSound / MME
#   via PortAudio, plus Dummy for headless/CI). To enable ASIO, build PortAudio in
#   the mingw64 dependency stack with the Steinberg ASIO SDK so that
#   ${PREFIX}/include/pa_asio.h is present; Ardour's portaudio backend automatically
#   enables ASIO support when pa_asio.h is available in the depstack.
#
# Usage:
#   hypnomix/build_engine_windows.sh [options]
#
# Options:
#   --prefix DIR        MinGW-w64 dependency stack root (default: $PREFIX or /opt/win-stack-w64)
#   --output-dir DIR    Kit destination directory (default: tools/x-win/HypnomixEngine)
#   --jobs N            Parallel waf build jobs (default: nproc or 4)
#   --backends LIST     Comma-separated waf backends (default: dummy,portaudio)
#   --skip-configure    Reuse existing build/ configuration
#   --skip-build        Package from existing build/ without rebuilding
#   --dry-run           Print planned commands and kit layout without executing
#   --check-kit DIR     Verify an existing Windows kit directory and exit
#   -h, --help          Show this help
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
TOP="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD_DIR="$TOP/build"

XPREFIX="${XPREFIX:-x86_64-w64-mingw32}"
PREFIX="${PREFIX:-/opt/win-stack-w64}"
OUTPUT_DIR="$TOP/tools/x-win/HypnomixEngine"
JOBS="$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)"
BACKENDS="dummy,portaudio"
SKIP_CONFIGURE=0
SKIP_BUILD=0
DRY_RUN=0
CHECK_KIT_DIR=""

usage() {
	sed -n '2,42p' "$0" | sed 's/^# \{0,1\}//'
}

while [ $# -gt 0 ]; do
	case "$1" in
		--prefix)         PREFIX="$2"; shift 2 ;;
		--output-dir)     OUTPUT_DIR="$2"; shift 2 ;;
		--jobs|-j)        JOBS="$2"; shift 2 ;;
		--backends)       BACKENDS="$2"; shift 2 ;;
		--skip-configure) SKIP_CONFIGURE=1; shift ;;
		--skip-build)     SKIP_BUILD=1; shift ;;
		--dry-run)        DRY_RUN=1; shift ;;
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

	for req in \
		"bin/hypnomix-engine.cmd" \
		"bin/hypnomix-engine.exe" \
		"lib/surfaces" \
		"lib/panners" \
		"lib/backends" \
		"lib/LV2" \
		"share"
	do
		if [ ! -e "$kit/$req" ]; then
			echo "FAIL: missing $req" >&2
			fails=$((fails + 1))
		fi
	done

	if ! find "$kit/lib/backends" -maxdepth 1 -name '*dummy*.dll' | grep -q .; then
		echo "FAIL: missing Dummy backend DLL in lib/backends/" >&2
		fails=$((fails + 1))
	fi
	if ! find "$kit/lib/surfaces" -maxdepth 1 -name '*mcp_http*.dll' | grep -q .; then
		echo "FAIL: missing MCP HTTP surface DLL in lib/surfaces/" >&2
		fails=$((fails + 1))
	fi
	if [ ! -d "$kit/lib/LV2/a-comp.lv2" ]; then
		echo "FAIL: missing a-comp.lv2 in lib/LV2/" >&2
		fails=$((fails + 1))
	fi

	# If objdump is available, verify PE64 imports resolve to kit bin/ or Windows system DLLs.
	local objdump=""
	if command -v "${XPREFIX}-objdump" >/dev/null 2>&1; then
		objdump="${XPREFIX}-objdump"
	elif command -v objdump >/dev/null 2>&1; then
		objdump="objdump"
	fi

	if [ -n "$objdump" ]; then
		local bin_lower
		bin_lower="$(ls -1 "$kit/bin" 2>/dev/null | tr '[:upper:]' '[:lower:]')"
		while IFS= read -r -d '' pe; do
			while IFS= read -r dll; do
				[ -z "$dll" ] && continue
				if is_windows_system_dll "$dll"; then
					continue
				fi
				local dl
				dl="$(printf '%s' "$dll" | tr '[:upper:]' '[:lower:]')"
				if ! printf '%s\n' "$bin_lower" | grep -qxF "$dl"; then
					echo "FAIL: unresolved DLL import '$dll' required by ${pe#"$kit/"}" >&2
					fails=$((fails + 1))
				fi
			done < <("$objdump" -p "$pe" 2>/dev/null | awk '/DLL Name:/ {print $3}')
		done < <(find "$kit/bin" "$kit/lib/surfaces" "$kit/lib/panners" "$kit/lib/backends" -type f \( -name '*.exe' -o -name '*.dll' \) -print0)
	fi

	if [ "$fails" -ne 0 ]; then
		echo "==> Kit check FAILED ($fails problem(s))" >&2
		return 1
	fi
	echo "==> Kit check PASSED"
}

if [ -n "$CHECK_KIT_DIR" ]; then
	if [ "$DRY_RUN" -eq 1 ]; then
		echo "[dry-run] check_kit $CHECK_KIT_DIR"
		exit 0
	fi
	check_kit "$CHECK_KIT_DIR"
	exit 0
fi

WAF_CONFIGURE_ARGS=(
	--keepflags
	--dist-target=mingw
	--no-dr-mingw
	--also-include="${PREFIX}/include"
	--prefix="${PREFIX}"
	--libdir="${PREFIX}/lib"
	--with-backends="${BACKENDS}"
	--optimize
	--cxx17
	--no-phone-home
	--ptformat
)

if [ "$DRY_RUN" -eq 1 ]; then
	echo "[dry-run] top:        $TOP"
	echo "[dry-run] xprefix:    $XPREFIX"
	echo "[dry-run] prefix:     $PREFIX"
	echo "[dry-run] output-dir: $OUTPUT_DIR"
	echo "[dry-run] jobs:       $JOBS"
	echo "[dry-run] backends:   $BACKENDS"
	echo "[dry-run] step 1: ./waf configure ${WAF_CONFIGURE_ARGS[*]}"
	echo "[dry-run] step 2: ./waf build -j$JOBS"
	echo "[dry-run] step 3: stage Windows x64 kit into $OUTPUT_DIR:"
	echo "  $OUTPUT_DIR/bin/hypnomix-engine.cmd"
	echo "  $OUTPUT_DIR/bin/hypnomix-engine.exe + core/depstack/MinGW DLLs"
	echo "  $OUTPUT_DIR/lib/{surfaces,panners,backends,LV2,ladspa,vamp}/"
	echo "  $OUTPUT_DIR/share/ (engine config, export formats, templates, scripts, patchfiles, midi_maps, web_surfaces, mcp, osc, rdf)"
	echo "[dry-run] step 4: resolve PE64 DLL closure via ${XPREFIX}-objdump -p"
	echo "[dry-run] step 5: check_kit $OUTPUT_DIR"
	exit 0
fi

cd "$TOP"
if [ ! -f hypnomix/engine/wscript ]; then
	echo "ERROR: expected hypnomix/engine/wscript in $TOP" >&2
	exit 1
fi
if [ ! -d "$PREFIX/lib/pkgconfig" ]; then
	echo "ERROR: mingw64 dependency stack not found at $PREFIX (missing lib/pkgconfig)" >&2
	exit 1
fi

# Cross-compilation environment (mirrors tools/x-win/compile.sh)
unset PKG_CONFIG_PATH
export PKG_CONFIG_PATH="${PREFIX}/lib/pkgconfig"
export CC="${XPREFIX}-gcc"
export CXX="${XPREFIX}-g++"
export CPP="${XPREFIX}-cpp"
export AR="${XPREFIX}-ar"
export LD="${XPREFIX}-ld"
export NM="${XPREFIX}-nm"
export AS="${XPREFIX}-as"
export STRIP="${XPREFIX}-strip"
export WINRC="${XPREFIX}-windres"
export RANLIB="${XPREFIX}-ranlib"
export DLLTOOL="${XPREFIX}-dlltool"
export DEPSTACK_ROOT="${PREFIX}"

if [ -f "${PREFIX}/include/pa_asio.h" ]; then
	echo "==> Note: pa_asio.h detected in $PREFIX (ASIO enabled in PortAudio)"
else
	echo "==> Note: pa_asio.h not present in $PREFIX (ASIO-free PortAudio: WASAPI/DirectSound/MME + Dummy)"
fi

if [ "$SKIP_CONFIGURE" -eq 0 ] && [ "$SKIP_BUILD" -eq 0 ]; then
	echo "==> Configuring waf for Windows x86-64 (MinGW-w64)"
	CFLAGS="-mstackrealign" \
	CXXFLAGS="-mstackrealign" \
	LDFLAGS="-L${PREFIX}/lib" \
	./waf configure "${WAF_CONFIGURE_ARGS[@]}"
fi

if [ "$SKIP_BUILD" -eq 0 ]; then
	echo "==> Cross-building headless engine, modules, and LV2 plug-ins (-j$JOBS)"
	./waf build -j"$JOBS"
fi

echo "==> Staging Windows x86-64 engine kit into $OUTPUT_DIR"
rm -rf "$OUTPUT_DIR"
KBIN="$OUTPUT_DIR/bin"
KLIB="$OUTPUT_DIR/lib"
KSHARE="$OUTPUT_DIR/share"
mkdir -p "$KBIN" "$KLIB" "$KSHARE" \
	"$KLIB/surfaces" "$KLIB/panners" "$KLIB/backends" "$KLIB/LV2" "$KLIB/ladspa" "$KLIB/vamp"

# 1. Headless engine executable
ENGINE_EXE=""
for cand in \
	"$BUILD_DIR/hypnomix/engine/hypnomix-engine.exe" \
	"$BUILD_DIR/hypnomix/engine/hypnomix-engine"
do
	if [ -f "$cand" ]; then
		ENGINE_EXE="$cand"
		break
	fi
done
if [ -z "$ENGINE_EXE" ]; then
	echo "ERROR: hypnomix-engine.exe not found in $BUILD_DIR/hypnomix/engine/" >&2
	exit 1
fi
cp -p "$ENGINE_EXE" "$KBIN/hypnomix-engine.exe"

# 2. Core engine DLLs from build/libs/ (placed in bin/ for Windows DLL search order)
for pat in \
	"libs/pbd/pbd-*.dll" \
	"libs/midi++2/midipp-*.dll" \
	"libs/evoral/evoral-*.dll" \
	"libs/ardour/ardour-*.dll" \
	"libs/temporal/temporal-*.dll" \
	"libs/aaf/aaf-*.dll" \
	"libs/ptformat/ptformat-*.dll" \
	"libs/audiographer/audiographer-*.dll" \
	"libs/ctrl-interface/control_protocol/ardour*.dll" \
	"libs/ctrl-interface/midi_surface/ardour*.dll" \
	"libs/tk/suil/suil-*.dll"
do
	for f in $BUILD_DIR/$pat; do
		[ -f "$f" ] && cp -p "$f" "$KBIN/"
	done
done

# 3. Surfaces, panners, backends
find "$BUILD_DIR/libs/surfaces" -maxdepth 2 -name '*ardour_*.dll' -exec cp -p {} "$KLIB/surfaces/" \;
find "$BUILD_DIR/libs/panners" -maxdepth 2 -name '*.dll' -exec cp -p {} "$KLIB/panners/" \;
IFS=',' read -r -a BACKEND_LIST <<< "$BACKENDS"
for backend in "${BACKEND_LIST[@]}"; do
	if [ -d "$BUILD_DIR/libs/backends/$backend" ]; then
		find "$BUILD_DIR/libs/backends/$backend" -maxdepth 2 -name '*.dll' -exec cp -p {} "$KLIB/backends/" \;
	fi
done

# 4. Built-in LV2 plug-ins (ACE + hx-* + LV2 core specs)
if [ -d "$BUILD_DIR/libs/LV2" ]; then
	cp -a "$BUILD_DIR/libs/LV2/." "$KLIB/LV2/"
fi
for lv2_bundle in "$BUILD_DIR"/libs/plugins/*.lv2; do
	if [ -d "$lv2_bundle" ]; then
		cp -a "$lv2_bundle" "$KLIB/LV2/"
	fi
done
if [ -d "${PREFIX}/lib/lv2" ]; then
	for spec in "$PREFIX"/lib/lv2/*.lv2; do
		[ -d "$spec" ] || continue
		base="$(basename "$spec")"
		if [ ! -d "$KLIB/LV2/$base" ]; then
			cp -a "$spec" "$KLIB/LV2/"
		fi
	done
fi

# 5. Vamp plugins
for vamp in \
	"$BUILD_DIR/libs/vamp-plugins/ardourvampplugins.dll" \
	"$BUILD_DIR/libs/vamp-plugins/libardourvampplugins.dll" \
	"$BUILD_DIR/libs/vamp-pyin/ardourvamppyin.dll" \
	"$BUILD_DIR/libs/vamp-pyin/libardourvamppyin.dll"
do
	[ -f "$vamp" ] && cp -p "$vamp" "$KLIB/vamp/"
done

# 6. Share data (engine config, export formats, templates, scripts, etc.)
for sub in \
	export \
	mcp \
	midi_maps \
	osc \
	patchfiles \
	rdf \
	scripts \
	templates \
	web_surfaces
do
	if [ -d "$TOP/share/$sub" ]; then
		cp -a "$TOP/share/$sub" "$KSHARE/"
	fi
done
for f in "$TOP"/share/*; do
	[ -f "$f" ] || continue
	base="$(basename "$f")"
	if ! is_gui_only_share "$base"; then
		cp -p "$f" "$KSHARE/"
	fi
done

# 7. Resolve PE64 DLL dependency closure into bin/
echo "==> Resolving PE64 DLL dependency closure"
MINGW_GCC_DIR="$(dirname "$("${XPREFIX}-g++" -print-libgcc-file-name)")"
SEARCH_DIRS=(
	"$BUILD_DIR/libs"
	"$PREFIX/bin"
	"$PREFIX/lib"
	"$MINGW_GCC_DIR"
	"/usr/${XPREFIX}/lib"
	"/usr/lib/gcc/${XPREFIX}"
)

find_dll() {
	local wanted="$1"
	local d cand
	for d in "${SEARCH_DIRS[@]}"; do
		[ -d "$d" ] || continue
		if [ -f "$d/$wanted" ]; then
			echo "$d/$wanted"
			return 0
		fi
		cand="$(find "$d" -maxdepth 4 -iname "$wanted" -type f 2>/dev/null | head -n 1 || true)"
		if [ -n "$cand" ]; then
			echo "$cand"
			return 0
		fi
	done
	return 1
}

changed=1
while [ "$changed" -eq 1 ]; do
	changed=0
	while IFS= read -r -d '' pe; do
		while IFS= read -r dll; do
			[ -z "$dll" ] && continue
			if is_windows_system_dll "$dll"; then
				continue
			fi
			if [ -f "$KBIN/$dll" ]; then
				continue
			fi
			if src="$(find_dll "$dll")"; then
				cp -p "$src" "$KBIN/$dll"
				changed=1
			fi
		done < <("${XPREFIX}-objdump" -p "$pe" 2>/dev/null | awk '/DLL Name:/ {print $3}')
	done < <(find "$KBIN" "$KLIB/surfaces" "$KLIB/panners" "$KLIB/backends" "$KLIB/LV2" "$KLIB/vamp" -type f \( -name '*.exe' -o -name '*.dll' \) -print0)
done

# 8. Windows launcher script (bin/hypnomix-engine.cmd)
cat > "$KBIN/hypnomix-engine.cmd" << 'EOF'
@echo off
setlocal
set "BIN_DIR=%~dp0"
for %%I in ("%BIN_DIR%..") do set "KIT_DIR=%%~fI"
set "PATH=%KIT_DIR%\bin;%PATH%"
set "ARDOUR_DATA_PATH=%KIT_DIR%\share"
set "ARDOUR_CONFIG_PATH=%KIT_DIR%\share"
set "ARDOUR_INSTANT_XML_PATH=%KIT_DIR%\share"
set "ARDOUR_DLL_PATH=%KIT_DIR%\lib"
set "VAMP_PATH=%KIT_DIR%\lib\vamp;%KIT_DIR%\lib"
if defined LV2_PATH (
  set "LV2_PATH=%KIT_DIR%\lib\LV2;%LV2_PATH%"
) else (
  set "LV2_PATH=%KIT_DIR%\lib\LV2"
)
"%KIT_DIR%\bin\hypnomix-engine.exe" %*
exit /b %ERRORLEVEL%
EOF

# 9. Verify the kit
check_kit "$OUTPUT_DIR"
echo "==> Windows x86-64 engine kit ready at $OUTPUT_DIR"
