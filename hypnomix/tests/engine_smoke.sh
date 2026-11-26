#!/bin/bash
# Smoke test for hypnomix-engine with the Dummy backend (no audio hardware needed).
#
#   hypnomix/tests/engine_smoke.sh            # uses hypnomix/engine/engine-dev (the build tree)
#   ENGINE=/path/to/launcher hypnomix/tests/engine_smoke.sh
#   PORT=4891 KEEP=1 hypnomix/tests/engine_smoke.sh
#
# It creates a new session, drives it over MCP with curl (tools/list, tracks_add, tracks_list,
# plugin_add_by_plugin_id, transport_play, transport_stop, session_save), stops the engine with SIGTERM, reopens the session
# and checks the tracks persisted, that loading does not roll, that nothing is saved unless asked,
# that --save-on-exit saves, and that the error lines are printed for a missing session and a busy port.
set -u

HERE="$(cd "$(dirname "$0")" && pwd)"
TOP="$(cd "$HERE/../.." && pwd)"
ENGINE="${ENGINE:-$TOP/hypnomix/engine/engine-dev}"
PORT="${PORT:-4891}"
BACKEND="${BACKEND:-None (Dummy)}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/hypnomix-engine-smoke.XXXXXX")"
SESSION="$WORK/Smoke"
URL="http://127.0.0.1:$PORT/mcp"
PID=""
FAILS=0
PASSES=0

cleanup () {
	if [ -n "$PID" ] && kill -0 "$PID" 2>/dev/null; then
		kill -TERM "$PID" 2>/dev/null
		sleep 2
		kill -KILL "$PID" 2>/dev/null
	fi
	if [ -z "${KEEP:-}" ]; then rm -rf "$WORK"; else echo "kept $WORK"; fi
}
trap cleanup EXIT

ok ()   { PASSES=$((PASSES+1)); echo "ok   - $*"; }
bad ()  { FAILS=$((FAILS+1));  echo "FAIL - $*"; }
check () { local what="$1"; shift; if "$@"; then ok "$what"; else bad "$what"; fi; }

# start_engine <logname> <args...>: starts in the background, waits for READY or ERROR
start_engine () {
	local log="$1"; shift
	: > "$WORK/$log.out"
	"$ENGINE" --backend "$BACKEND" --port "$PORT" --no-websockets "$@" > "$WORK/$log.out" 2> "$WORK/$log.err" &
	PID=$!
	local i=0
	while [ $i -lt 1200 ]; do
		if grep -q '^HYPNOMIX-ENGINE READY ' "$WORK/$log.out"; then return 0; fi
		if grep -q '^HYPNOMIX-ENGINE ERROR ' "$WORK/$log.out"; then return 1; fi
		if ! kill -0 "$PID" 2>/dev/null; then return 1; fi
		sleep 0.1; i=$((i+1))
	done
	return 1
}

# stop_engine <logname>: SIGTERM, wait, returns the exit code
stop_engine () {
	local log="$1"
	kill -TERM "$PID"
	local i=0
	while kill -0 "$PID" 2>/dev/null && [ $i -lt 300 ]; do sleep 0.1; i=$((i+1)); done
	if kill -0 "$PID" 2>/dev/null; then
		echo "engine did not stop in 30 s" >&2; kill -KILL "$PID"; PID=""; return 99
	fi
	wait "$PID"; local rc=$?
	PID=""
	return $rc
}

N=0
rpc () { # rpc <method> <params-json>
	N=$((N+1))
	curl -s -m 20 -X POST "$URL" \
		-H 'Content-Type: application/json' -H 'Accept: application/json, text/event-stream' \
		--data-binary "{\"jsonrpc\":\"2.0\",\"id\":$N,\"method\":\"$1\",\"params\":$2}"
}
tool () { local args="${2:-}"; [ -n "$args" ] || args='{}'; rpc tools/call "{\"name\":\"$1\",\"arguments\":$args}"; }

# json <python-expr over d> : reads a JSON-RPC reply on stdin, prints the expression
# (tool results: the first text content is parsed as JSON when it is JSON)
json () {
	python3 -c '
import json, sys
raw = sys.stdin.read()
if raw.startswith("event:") or raw.startswith("data:"):
    raw = "\n".join(l[5:] for l in raw.splitlines() if l.startswith("data:"))
d = json.loads(raw)
r = d.get("result", {})
t = None
try:
    t = json.loads(r["content"][0]["text"])
except Exception:
    t = r.get("structuredContent")
print(eval(sys.argv[1], {"d": d, "r": r, "t": t}))
' "$1"
}

track_names () { tool tracks_list | json '",".join(sorted(x.get("name","") for x in (t.get("tracks", t) if isinstance(t, dict) else t)))'; }

echo "# engine: $ENGINE"
echo "# work:   $WORK"

# --- 1. error lines --------------------------------------------------------------
"$ENGINE" --backend "$BACKEND" --port "$PORT" --no-websockets "$WORK/Missing" > "$WORK/missing.out" 2> "$WORK/missing.err"
rc=$?
check "missing session without --new exits non-zero" [ $rc -ne 0 ]
check "missing session prints HYPNOMIX-ENGINE ERROR" grep -q '^HYPNOMIX-ENGINE ERROR session not found' "$WORK/missing.out"
check "missing session creates nothing" [ ! -e "$WORK/Missing" ]

# a device the backend does not list: a clear ERROR line naming it (not "cannot set sample rate")
"$ENGINE" --backend "$BACKEND" --port "$PORT" --no-websockets --device "No Such Device" --new "$WORK/NoDev" > "$WORK/nodev.out" 2> "$WORK/nodev.err"
rc=$?
check "unknown --device exits non-zero" [ $rc -ne 0 ]
check "unknown --device prints ERROR no audio device named ..." grep -q '^HYPNOMIX-ENGINE ERROR no audio device named "No Such Device" (available: ' "$WORK/nodev.out"

# --- 2. create a new session -------------------------------------------------------
if start_engine new --new "$SESSION"; then ok "new session: READY line"; else
	bad "new session: READY line"; cat "$WORK/new.out" "$WORK/new.err" | tail -40; exit 1; fi
READY="$(grep '^HYPNOMIX-ENGINE READY ' "$WORK/new.out")"
echo "# $READY"
check "READY line has port, new=1 and the session" bash -c "echo '$READY' | grep -q 'port=$PORT .*session=\"$SESSION\" snapshot=\"Smoke\" new=1'"
check "statefile was created" [ -f "$SESSION/Smoke.ardour" ]

# busy port: a second engine on the same port must refuse
"$ENGINE" --backend "$BACKEND" --port "$PORT" --no-websockets --new "$WORK/Second" > "$WORK/busy.out" 2> "$WORK/busy.err"
check "second engine on a busy port prints ERROR ... already in use" grep -q '^HYPNOMIX-ENGINE ERROR MCP port .* already in use' "$WORK/busy.out"

init="$(rpc initialize '{"protocolVersion":"2025-03-26","capabilities":{},"clientInfo":{"name":"engine-smoke","version":"1"}}')"
check "initialize answers" bash -c "echo '$init' | grep -q '\"result\"'"

ntools="$(rpc tools/list '{}' | json 'len(r.get("tools", []))')"
check "tools/list returns tools ($ntools)" [ "${ntools:-0}" -gt 20 ]
has="$(rpc tools/list '{}' | json '",".join(sorted(x["name"] for x in r["tools"] if x["name"] in ("tracks_add","tracks_list","transport_play","transport_stop","session_save")))')"
check "tools/list has the five tools used here" [ "$has" = "session_save,tracks_add,tracks_list,transport_play,transport_stop" ]

roll0="$(tool transport_get_state | json 't.get("rolling", t.get("isRolling"))')"
check "transport is stopped after load (rolling=$roll0)" [ "$roll0" = "False" ]

a="$(tool tracks_add '{"type":"audio","name":"Smoke Audio","count":1}')"
check "tracks_add audio" bash -c "echo '$a' | grep -q '\"result\"' && ! echo '$a' | grep -q '\"isError\":true'"
m="$(tool tracks_add '{"type":"midi","name":"Smoke MIDI","count":1}')"
check "tracks_add midi" bash -c "echo '$m' | grep -q '\"result\"' && ! echo '$m' | grep -q '\"isError\":true'"

names="$(track_names)"
echo "# tracks: $names"
check "tracks_list shows both tracks" bash -c "echo '$names' | grep -q 'Smoke Audio' && echo '$names' | grep -q 'Smoke MIDI'"

# a plug-in built over MCP (on the engine's main loop on macOS); the engine must still exit cleanly with it
aid="$(tool tracks_list | json '[x["id"] for x in t["tracks"] if x["name"]=="Smoke Audio"][0]')"
pl="$(tool plugin_add_by_plugin_id "{\"id\":\"$aid\",\"pluginId\":\"lv2:urn:ardour:a-comp\"}")"
check "plugin_add_by_plugin_id ACE Compressor" bash -c "echo '$pl' | grep -q 'a-comp' && ! echo '$pl' | grep -q '\"isError\":true'"

tool transport_play > /dev/null
sleep 1
roll1="$(tool transport_get_state | json 't.get("rolling", t.get("isRolling"))')"
check "transport_play rolls (rolling=$roll1)" [ "$roll1" = "True" ]
tool transport_stop > /dev/null
sleep 1
roll2="$(tool transport_get_state | json 't.get("rolling", t.get("isRolling"))')"
check "transport_stop stops (rolling=$roll2)" [ "$roll2" = "False" ]

sv="$(tool session_save)"
check "session_save" bash -c "echo '$sv' | grep -q '\"result\"' && ! echo '$sv' | grep -q '\"isError\":true'"
check "statefile has the tracks" grep -q 'Smoke MIDI' "$SESSION/Smoke.ardour"

stop_engine new; rc=$?
check "SIGTERM: exit code 0 (got $rc)" [ $rc -eq 0 ]
check "SIGTERM: STOPPED line" grep -q '^HYPNOMIX-ENGINE STOPPED' "$WORK/new.out"
check "SIGTERM without --save-on-exit: no SAVED line" bash -c "! grep -q '^HYPNOMIX-ENGINE SAVED' '$WORK/new.out'"
check "port is free after exit" bash -c "! curl -s -m 2 -o /dev/null '$URL'"

# --- 3. reopen: tracks persisted; unsaved changes are not saved ---------------------------
if start_engine reopen "$SESSION"; then ok "reopen: READY line"; else
	bad "reopen: READY line"; tail -40 "$WORK/reopen.out" "$WORK/reopen.err"; exit 1; fi
check "reopen: READY says new=0" grep -q 'new=0' "$WORK/reopen.out"
names="$(track_names)"
echo "# tracks after reopen: $names"
check "reopen: both tracks persisted" bash -c "echo '$names' | grep -q 'Smoke Audio' && echo '$names' | grep -q 'Smoke MIDI'"
roll3="$(tool transport_get_state | json 't.get("rolling", t.get("isRolling"))')"
check "reopen: not rolling on load (rolling=$roll3)" [ "$roll3" = "False" ]
before="$(shasum "$SESSION/Smoke.ardour" | cut -d' ' -f1)"
tool tracks_add '{"type":"audio","name":"Unsaved Track"}' > /dev/null
stop_engine reopen; rc=$?
check "reopen: exit code 0 (got $rc)" [ $rc -eq 0 ]
after="$(shasum "$SESSION/Smoke.ardour" | cut -d' ' -f1)"
check "nothing saved unless asked (statefile unchanged)" [ "$before" = "$after" ]

# --- 4. --save-on-exit ---------------------------------------------------------------------
if start_engine saveexit --save-on-exit "$SESSION"; then ok "save-on-exit: READY line"; else
	bad "save-on-exit: READY line"; tail -40 "$WORK/saveexit.out" "$WORK/saveexit.err"; exit 1; fi
names="$(track_names)"
check "unsaved track is gone after reopen" bash -c "! echo '$names' | grep -q 'Unsaved Track'"
tool tracks_add '{"type":"audio","name":"Saved On Exit"}' > /dev/null
stop_engine saveexit; rc=$?
check "save-on-exit: exit code 0 (got $rc)" [ $rc -eq 0 ]
check "save-on-exit: SAVED line" grep -q '^HYPNOMIX-ENGINE SAVED snapshot="Smoke"' "$WORK/saveexit.out"
check "save-on-exit: statefile has the new track" grep -q 'Saved On Exit' "$SESSION/Smoke.ardour"

# --- 5. SIGINT also stops cleanly --------------------------------------------------------------
if start_engine sigint "$SESSION"; then
	kill -INT "$PID"; i=0
	while kill -0 "$PID" 2>/dev/null && [ $i -lt 300 ]; do sleep 0.1; i=$((i+1)); done
	wait "$PID"; rc=$?; PID=""
	check "SIGINT: exit code 0 (got $rc)" [ $rc -eq 0 ]
	check "SIGINT: STOPPED line" grep -q '^HYPNOMIX-ENGINE STOPPED' "$WORK/sigint.out"
else
	bad "SIGINT run: READY line"
fi

# --- 6. SIGTERM while plug-in adds are waiting on the main loop must not hang ------------------
# (MCP builds plug-ins on the engine's main loop; stopping MCP must keep that loop draining)
if start_engine race --save-on-exit "$SESSION"; then
	aid="$(tool tracks_list | json '[x["id"] for x in t["tracks"] if x["name"]=="Smoke Audio"][0]')"
	( while true; do tool plugin_add_by_plugin_id "{\"id\":\"$aid\",\"pluginId\":\"lv2:urn:ardour:a-comp\"}" > /dev/null & sleep 0.02; done ) &
	HAM=$!
	sleep 1.5
	stop_engine race; rc=$?
	kill $HAM 2>/dev/null; pkill -P $HAM 2>/dev/null; wait $HAM 2>/dev/null
	check "SIGTERM during plug-in adds: exits 0, no hang (got $rc)" [ $rc -eq 0 ]
	check "SIGTERM during plug-in adds: STOPPED line" grep -q '^HYPNOMIX-ENGINE STOPPED' "$WORK/race.out"
else
	bad "race run: READY line"
fi

# --- 7. bad numbers are rejected (exit 2), not read as 0 or a prefix -------------------------------
"$ENGINE" --backend "$BACKEND" --port "${PORT}x" --no-websockets "$SESSION" > "$WORK/badnum.out" 2> /dev/null
rc=$?
check "--port ${PORT}x: exit 2 (got $rc)" [ $rc -eq 2 ]
check "--port ${PORT}x: ERROR bad number" grep -q '^HYPNOMIX-ENGINE ERROR bad number for --port' "$WORK/badnum.out"

echo "# $PASSES passed, $FAILS failed"
[ $FAILS -eq 0 ]
