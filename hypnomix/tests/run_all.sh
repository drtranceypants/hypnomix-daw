#!/bin/bash
# Every Hypnomix fork test, on the build in this tree. Each test gets its own port and scratch folder.
#   hypnomix/tests/run_all.sh [SCRATCH_DIR]
# Prints one summary line per suite and exits with the number of failed suites.
cd "$(dirname "$0")/../.." || exit 1
TOP=$(pwd)
PY=${PY:-$HOME/hypnomix/.venv/bin/python}
SCR=${1:-$(mktemp -d)}
mkdir -p "$SCR"
fails=0
summary=()

run () {   # name, command...
	local name=$1; shift
	local log="$SCR/$name.log"
	echo "== $name"
	if "$@" > "$log" 2>&1; then
		summary+=("PASS $name")
	else
		summary+=("FAIL $name (see $log)")
		fails=$((fails + 1))
	fi
	tail -3 "$log" | sed 's/^/   /'
}

run engine_smoke env PORT=4921 TMPDIR="$SCR/smoke" bash -c 'mkdir -p "$TMPDIR" && bash hypnomix/tests/engine_smoke.sh'
run mastering_plugins "$PY" hypnomix/tests/test_mastering_plugins.py
run lua_meters "$PY" hypnomix/tests/test_lua_meters.py
# ACE EQ's cuts, ACE Compressor's Range / Auto Release / Mix, Hypnomix Saturator: offline (old sessions bit for bit
# against the plug-ins before the change), then in the engine (catalog, latency, the chain over MCP, an old session)
run eq_comp_saturator "$PY" hypnomix/tests/test_eq_comp_saturator.py
run devices3_engine "$PY" hypnomix/tests/devices3_engine_test.py --engine hypnomix/engine/engine-dev --port 4967 --scratch "$SCR/devices3"
# the mastering chain in this tree's own Lua interpreter and plug-ins (Warmth, the glue's Range and Auto Release)
if test -x build/luasession/luasession; then
	run lua_meters_build env HM_LUA=build "$PY" hypnomix/tests/test_lua_meters.py
else
	summary+=("SKIP lua_meters_build (no build/luasession)")
fi
run warp "$PY" hypnomix/tests/warp/warp_test.py --engine hypnomix/engine/engine-dev --port 4923 --session "$SCR/warp"
run takes "$PY" hypnomix/tests/takes/takes_test.py --engine hypnomix/engine/engine-dev --port 4931 --session "$SCR/takes/Demo" --record
# sidechains and group tracks over MCP, on a clone of a real session (GROUPS_SOURCE, default the e2e Demo copy)
GSRC=${GROUPS_SOURCE:-$HOME/hypnomix-daw/test-sessions/e2e/Demo}
if test -f "$GSRC/$(basename "$GSRC").ardour"; then
	run groups "$PY" hypnomix/tests/groups_test.py --engine hypnomix/engine/engine-dev --port 4933 --source "$GSRC" --session "$SCR/groups"
else
	summary+=("SKIP groups (no session at $GSRC: set GROUPS_SOURCE to a session with Bass and Drums tracks)")
fi
run meters "$PY" hypnomix/tests/meters_test.py --engine hypnomix/engine/engine-dev --port 4935 --scratch "$SCR/meters"
run cues "$PY" hypnomix/tests/cues_test.py --engine hypnomix/engine/engine-dev --port 4941 --session "$SCR/cues/Demo"
run transport_stop "$PY" hypnomix/tests/transport_stop_test.py --engine hypnomix/engine/engine-dev --port 4943 --session "$SCR/transport/Demo"
# MPE loopback: known MPE defects are expected failures; passes when every scenario matches (hypnomix/MPE.md)
run mpe_loopback "$PY" hypnomix/tests/mpe_loopback.py --engine hypnomix/engine/engine-dev --port 4945 --scratch "$SCR/mpe"
# MIDI input ports, flags, track connections and the per-note monitor on the Dummy MIDI loopback (the CoreMIDI
# part, --coremidi, is not run here: it makes a system-wide virtual MIDI source and uses the audio device)
run mpe_input "$PY" hypnomix/tests/mpe_input_test.py --engine hypnomix/engine/engine-dev --port 4947 --scratch "$SCR/mpe-input"
run mpe_state_tracker bash hypnomix/tests/mpe/state_tracker_check.sh "$SCR/mpe-state"
# Same-timestamp order (B4(c)): a channel's bend, pressure and CC 74 before its note-on (backend sort, MidiBuffer)
run mpe_same_time_order bash hypnomix/tests/mpe/same_time_order_check.sh "$SCR/mpe-same-time"
# Track MPE mode (plan step B3): track_get_mpe / track_set_mpe, setup burst, Discrete takes, refusals
run mpe_track "$PY" hypnomix/tests/mpe_track_test.py --engine hypnomix/engine/engine-dev --port 4946 --scratch "$SCR/mpe-track"
# Automation over MCP (LIVE_GAPS #13): list/get/write/clear/set_state, S-curves, the 7 dB/s check, undo, playback, reopen
run automation "$PY" hypnomix/tests/automation_test.py --engine hypnomix/engine/engine-dev --port 4971 --scratch "$SCR/automation"
# The tempo map over MCP (LIVE_GAPS #15): tempo_get_map, tempo_set_points (ramps), tempo_set_meter, undo, reopen
run tempo "$PY" hypnomix/tests/tempo_test.py --engine hypnomix/engine/engine-dev --port 4973 --scratch "$SCR/tempo"
# Plug-in scanning (r16-eng-plugin-scan): scanner helpers, plugin_rescan, plugin_scan_status, LV2 categories
run plugin_scan "$PY" hypnomix/tests/plugin_scan_test.py --engine hypnomix/engine/engine-dev --port 5071 --scratch "$SCR/plugin-scan"
# Plug-in host isolation (r24-eng-plugin-host-isolation): scan failure guard, crash blocklist, session reopen bypass
run plugin_isolation "$PY" hypnomix/tests/plugin_isolation_test.py --engine hypnomix/engine/engine-dev --port 5160 --scratch "$SCR/plugin-isolation"
# macOS kit hardened runtime + disable-library-validation entitlement (r24-eng-mac-plugin-entitlement)
run kit_entitlements "$PY" hypnomix/tests/kit_entitlements_test.py --port 5161 --scratch "$SCR/kit-entitlements"
# Bundled Dragonfly Reverb LV2 plug-ins (r26-eng-dragonfly-bundle): skipped when bundles aren't built
if test -d build/libs/LV2/DragonflyHallReverb.lv2; then
	run dragonfly "$PY" hypnomix/tests/dragonfly_test.py --engine hypnomix/engine/engine-dev --port 5162 --scratch "$SCR/dragonfly"
else
	summary+=("SKIP dragonfly (no build/libs/LV2/DragonflyHallReverb.lv2: run hypnomix/build_dragonfly.sh)")
fi

# MCP tools smoke: needs a running engine on a throwaway session
mcp_tools () {
	local s="$SCR/mcp"; rm -rf "$s"; mkdir -p "$SCR/mcp-out"
	hypnomix/engine/engine-dev --new --backend "None (Dummy)" --port 4925 --no-websockets --parent-pid $$ "$s" Smoke > "$SCR/mcp-engine.out" 2>&1 &
	local pid=$!
	for _ in $(seq 1 120); do grep -q "HYPNOMIX-ENGINE READY" "$SCR/mcp-engine.out" && break; sleep 0.5; done
	MCP_URL=http://127.0.0.1:4925/mcp bash hypnomix/tests/mcp_tools_smoke.sh $HOME/ai-producer/stems/Hollow "$SCR/mcp-out"
	local rc=$?
	kill $pid 2>/dev/null; wait $pid 2>/dev/null
	return $rc
}
run mcp_tools mcp_tools
run e2e_hollow "$PY" hypnomix/tests/e2e_hollow.py --port 4927 --out "$SCR/e2e" --no-scan
# the engine kit (built by tools/osx_packaging/osx_build --hypnomix): skipped when it has not been built
if test -x tools/osx_packaging/HypnomixEngine/bin/hypnomix-engine; then
	run engine_kit "$PY" hypnomix/tests/engine_kit_test.py tools/osx_packaging/HypnomixEngine --port 4929 --scratch "$SCR/kit"
else
	summary+=("SKIP engine_kit (no tools/osx_packaging/HypnomixEngine: run osx_build --hypnomix)")
fi

echo
printf '%s\n' "${summary[@]}"
echo "# $fails failed suite(s); logs in $SCR"
exit $fails
