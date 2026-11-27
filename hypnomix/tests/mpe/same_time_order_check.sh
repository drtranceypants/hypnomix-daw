#!/bin/bash
# Build and run same_time_order_check.cc against this tree's built libraries (MPE plan B4(c)).
#   hypnomix/tests/mpe/same_time_order_check.sh [OUTDIR]     exit status 0 when every check passes
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
TOP="$(cd "$HERE/../../.." && pwd)"
OUT="${1:-${TMPDIR:-/tmp}/hypnomix-same-time-order-check}"
mkdir -p "$OUT"
[ -f "$TOP/build/libs/ardour/libardour.dylib" ] || { echo "SKIP: libardour not built"; exit 0; }
[ -f "$TOP/hypnomix/env.sh" ] && source "$TOP/hypnomix/env.sh" >/dev/null 2>&1 || true
INC=()
for d in "$TOP"/libs/*/ "$TOP"/build/libs/*/; do INC+=("-I$d"); done
LIBS=()
for l in ardour pbd evoral temporal midi++2 lua; do
	d="$TOP/build/libs/$l"; [ "$l" = midi++2 ] && d="$TOP/build/libs/midi++2"
	LIBS+=("-L$d" "-Wl,-rpath,$d")
done
clang++ -std=c++17 -O1 -DNDEBUG -DCOMPILER_INT128_SUPPORT -D__STDC_LIMIT_MACROS -D__STDC_FORMAT_MACROS \
	"${INC[@]}" -I/opt/homebrew/include $(pkg-config --cflags glibmm-2.4 sigc++-2.0 libxml-2.0) \
	"$HERE/same_time_order_check.cc" -o "$OUT/same_time_order_check" \
	"${LIBS[@]}" -lardour -levoral -ltemporal -lpbd $(pkg-config --libs glibmm-2.4 sigc++-2.0) -w
"$OUT/same_time_order_check"
