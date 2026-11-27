#!/bin/bash
# Smoke test for the Hypnomix MCP tools (libs/surfaces/mcp_http) against a RUNNING
# Hypnomix/Ardour with a THROWAWAY session open. It imports audio, edits regions,
# removes a track and bounces the mix, so never point it at a real session.
#
#   hypnomix/tests/mcp_tools_smoke.sh [STEMS_DIR] [OUT_DIR]
#
#   MCP_URL   (default http://127.0.0.1:4820/mcp)
#   STEMS_DIR folder with Vocals.wav and Drums.wav (default ~/hypnomix-daw/test-sessions/stems/Demo)
#   OUT_DIR   where the bounce is written (default: a temp folder)
#
# Needs curl and jq. Exit status = number of failed checks.

set -u
URL="${MCP_URL:-http://127.0.0.1:4820/mcp}"
STEMS="${1:-$HOME/hypnomix-daw/test-sessions/stems/Demo}"
OUT="${2:-$(mktemp -d)}"
FAILS=0
N=0

pass () { echo "PASS  $*"; }
fail () { echo "FAIL  $*"; FAILS=$((FAILS + 1)); }

# call TOOL JSON_ARGS -> prints the whole JSON-RPC response
call () {
	N=$((N + 1))
	curl -s --max-time "${3:-120}" -X POST "$URL" -H 'Content-Type: application/json' \
		-d "{\"jsonrpc\":\"2.0\",\"id\":$N,\"method\":\"tools/call\",\"params\":{\"name\":\"$1\",\"arguments\":$2}}"
}
sc () { jq -c '.result.structuredContent' ; }
err () { jq -r '.error.message // empty' ; }

# expect_ok NAME RESPONSE -> passes if there is a result and no error
expect_ok () {
	if [ -n "$(echo "$2" | jq -r '.result.structuredContent // empty' 2>/dev/null)" ]; then pass "$1"; else fail "$1: $(echo "$2" | head -c 400)"; fi
}
expect_err () {
	if [ -n "$(echo "$2" | err 2>/dev/null)" ]; then pass "$1 (error: $(echo "$2" | err))"; else fail "$1: expected an error, got $(echo "$2" | head -c 300)"; fi
}

echo "MCP: $URL   stems: $STEMS   out: $OUT"

# --- tools/list has the new tools, each with an inputSchema ---
LIST=$(curl -s -X POST "$URL" -H 'Content-Type: application/json' -d '{"jsonrpc":"2.0","id":0,"method":"tools/list"}')
for t in session_import_audio region_get_peaks meters_get region_set_fades region_set_envelope region_mute region_remove \
         track_set_color track_reorder track_remove session_export_mix export_status session_list_snapshots; do
	if echo "$LIST" | jq -e --arg t "$t" '.result.tools[] | select(.name == $t) | .inputSchema.type == "object"' >/dev/null; then
		pass "tools/list has $t"
	else
		fail "tools/list is missing $t"
	fi
done

# --- snapshots ---
R=$(call session_list_snapshots '{}'); expect_ok "session_list_snapshots" "$R"
echo "      current snapshot: $(echo "$R" | sc | jq -r '.current')  ($(echo "$R" | sc | jq '.snapshots | length') snapshot files)"

# --- import ---
R=$(call session_import_audio '{"paths":["/nonexistent/x.wav"]}'); expect_err "import of a missing file" "$R"
R=$(call session_import_audio "{\"paths\":[\"$STEMS/Vocals.wav\",\"$STEMS/Drums.wav\"],\"names\":[\"MCP Vox\",\"MCP Drums\"]}" 600)
expect_ok "session_import_audio new_tracks (2 files)" "$R"
VOX_TRACK=$(echo "$R" | sc | jq -r '.imported[0].trackId')
VOX_REGION=$(echo "$R" | sc | jq -r '.imported[0].regionId')
DR_TRACK=$(echo "$R" | sc | jq -r '.imported[1].trackId')
DR_REGION=$(echo "$R" | sc | jq -r '.imported[1].regionId')
VOX_LEN=$(echo "$R" | sc | jq -r '.imported[0].lengthSamples')
echo "      vox track $VOX_TRACK region $VOX_REGION ($VOX_LEN samples), drums track $DR_TRACK region $DR_REGION"
[ "$(echo "$R" | sc | jq -r '.imported[0].trackName')" = "MCP Vox" ] && pass "import names the track" || fail "import track name"
[ "$(echo "$R" | sc | jq -r '.imported[0].sourceFiles[0]' | grep -c '/interchange/')" = "1" ] && pass "import copied the audio into the session" || fail "import source path: $(echo "$R" | sc | jq -r '.imported[0].sourceFiles[0]')"

R=$(call session_import_audio "{\"paths\":[\"$STEMS/Vocals.wav\"],\"mode\":\"to_track\",\"track_id\":\"$DR_TRACK\",\"position_samples\":$VOX_LEN}" 600)
expect_ok "session_import_audio to_track" "$R"
[ "$(echo "$R" | sc | jq -r '.imported[0].newTrack')" = "false" ] && pass "to_track used the existing track" || fail "to_track made a new track"
R=$(call session_import_audio '{"paths":["/tmp/x.wav"],"mode":"to_track"}'); expect_err "to_track without track_id" "$R"

R=$(call track_get_regions "{\"id\":\"$DR_TRACK\"}")
[ "$(echo "$R" | sc | jq '.regions | length')" = "2" ] && pass "drums track now has 2 regions" || fail "track_get_regions: $(echo "$R" | head -c 300)"

# --- peaks (retry while the peak file is built) ---
for i in $(seq 1 40); do
	R=$(call region_get_peaks "{\"region_id\":\"$VOX_REGION\",\"width_px\":800}")
	[ "$(echo "$R" | jq -r '.error.code // empty')" = "-32002" ] || break
	sleep 0.5
done
expect_ok "region_get_peaks width_px=800" "$R"
NP=$(echo "$R" | sc | jq '.channels[0].peaks | length')
NCH=$(echo "$R" | sc | jq '.channels | length')
MAXP=$(echo "$R" | sc | jq '[.channels[0].peaks[][1]] | max')
echo "      $NCH channel(s), $NP peaks, max $MAXP"
[ "$NP" = "800" ] && pass "800 peak pairs" || fail "expected 800 peaks, got $NP"
awk "BEGIN{exit !($MAXP > 0.01 && $MAXP <= 4)}" && pass "peaks carry signal" || fail "peaks look empty ($MAXP)"
R=$(call region_get_peaks "{\"region_id\":\"$VOX_REGION\",\"samples_per_pixel\":4096,\"channel\":1,\"start_samples\":44100,\"length_samples\":441000}")
expect_ok "region_get_peaks samples_per_pixel, one channel, sub-range" "$R"
R=$(call region_get_peaks '{"region_id":"Frank","width_px":10}'); expect_err "peaks for a bad region id" "$R"
R=$(call region_get_peaks "{\"region_id\":\"$VOX_REGION\"}"); expect_err "peaks without width" "$R"

# --- meters while rolling ---
call transport_locate '{"sample":2646000}' >/dev/null
call transport_play '{}' >/dev/null
sleep 1.5
T0=$(date +%s.%N 2>/dev/null || python3 -c 'import time;print(time.time())')
for i in $(seq 1 20); do R=$(call meters_get '{}'); done
T1=$(date +%s.%N 2>/dev/null || python3 -c 'import time;print(time.time())')
expect_ok "meters_get (20 polls)" "$R"
echo "      20 polls in $(awk "BEGIN{print $T1 - $T0}") s"
MPK=$(echo "$R" | sc | jq '.master.peakDb')
echo "      master peak $MPK dBFS; vox: $(echo "$R" | sc | jq -c --arg t "$VOX_TRACK" '.routes[] | select(.id == $t) | {peakDb, maxPeakDb, rmsDb, meterPoint}')"
[ "$MPK" != "null" ] && pass "master meter shows signal while rolling" || fail "master peak is null while rolling"
R=$(call meters_get "{\"route_ids\":[\"$VOX_TRACK\"],\"ensure_rms\":true}")
sleep 0.5
R=$(call meters_get "{\"route_ids\":[\"$VOX_TRACK\"]}")
RMS=$(echo "$R" | sc | jq '.routes[0].rmsDb')
[ "$RMS" != "null" ] && pass "ensure_rms gives rmsDb ($RMS)" || fail "rmsDb still null after ensure_rms: $(echo "$R" | sc | jq -c '.routes[0]')"
call transport_stop '{}' >/dev/null

# --- region edits + undo ---
R=$(call region_set_fades "{\"region_id\":\"$VOX_REGION\",\"fade_in_samples\":4410,\"fade_out_samples\":22050,\"shape\":\"constant_power\"}")
expect_ok "region_set_fades" "$R"
[ "$(echo "$R" | sc | jq '.fadeIn.lengthSamples')" = "4410" ] && pass "fade-in length is 4410" || fail "fade-in: $(echo "$R" | sc)"
R=$(call region_set_fades "{\"region_id\":\"$VOX_REGION\",\"shape\":\"wobbly\"}"); expect_err "bad fade shape" "$R"

R=$(call region_set_envelope "{\"region_id\":\"$VOX_REGION\",\"points\":[[0,1],[441000,0.5],[882000,1]]}")
expect_ok "region_set_envelope" "$R"
[ "$(echo "$R" | sc | jq '.points | length')" -ge 3 ] && pass "envelope has the points" || fail "envelope points: $(echo "$R" | sc)"
R=$(call region_set_envelope "{\"region_id\":\"$VOX_REGION\",\"points\":[[0,7]]}"); expect_err "envelope gain out of range" "$R"
R=$(call region_set_envelope "{\"region_id\":\"$VOX_REGION\",\"points\":[]}"); expect_ok "region_set_envelope reset" "$R"

R=$(call region_mute "{\"region_id\":\"$DR_REGION\"}"); expect_ok "region_mute" "$R"
[ "$(echo "$R" | sc | jq '.muted')" = "true" ] && pass "region is muted" || fail "mute: $(echo "$R" | sc)"
call session_undo '{}' >/dev/null
R=$(call region_get_info "{\"regionId\":\"$DR_REGION\"}")
[ "$(echo "$R" | sc | jq '.muted')" = "false" ] && pass "undo unmuted the region" || fail "after undo: $(echo "$R" | sc | jq -c '{muted}')"

R=$(call region_remove "{\"region_id\":\"$DR_REGION\"}"); expect_ok "region_remove" "$R"
R=$(call track_get_regions "{\"id\":\"$DR_TRACK\"}")
[ "$(echo "$R" | sc | jq '.regions | length')" = "1" ] && pass "region gone from the track" || fail "regions after remove: $(echo "$R" | sc | jq '.regions | length')"
call session_undo '{}' >/dev/null
R=$(call track_get_regions "{\"id\":\"$DR_TRACK\"}")
[ "$(echo "$R" | sc | jq '.regions | length')" = "2" ] && pass "undo brought the region back" || fail "regions after undo: $(echo "$R" | sc | jq '.regions | length')"

# --- tracks ---
R=$(call track_set_color "{\"track_id\":\"$VOX_TRACK\",\"color\":\"#c86432\"}"); expect_ok "track_set_color" "$R"
[ "$(echo "$R" | sc | jq -r '.color')" = "#c86432" ] && pass "colour reads back" || fail "colour: $(echo "$R" | sc)"
R=$(call track_set_color "{\"track_id\":\"$VOX_TRACK\",\"color\":\"red\"}"); expect_err "bad colour" "$R"

R=$(call track_reorder "{\"track_id\":\"$DR_TRACK\",\"index\":0}"); expect_ok "track_reorder index 0" "$R"
[ "$(echo "$R" | sc | jq -r '.order[0].id')" = "$DR_TRACK" ] && pass "drums now first" || fail "order: $(echo "$R" | sc | jq -c '[.order[].name]')"
R=$(call tracks_list '{}')
FIRST=$(echo "$R" | sc | jq -r '[.tracks[] | select(.type != "master" and .name != "Master")] | sort_by(.presentationOrder) | .[0].id' 2>/dev/null)
[ "$FIRST" = "$DR_TRACK" ] && pass "tracks_list agrees on the order" || echo "INFO  tracks_list first route: $FIRST"
R=$(call track_reorder "{\"order\":[\"$VOX_TRACK\",\"$DR_TRACK\"]}"); expect_ok "track_reorder by order list" "$R"

R=$(call track_remove "{\"track_id\":\"$DR_TRACK\"}"); expect_err "track_remove without confirm" "$R"

# --- export ---
R=$(call session_export_mix "{\"path\":\"$OUT/nofolder/x.wav\"}"); expect_err "export into a missing folder" "$R"
R=$(call session_export_mix "{\"path\":\"$OUT/mix.wav\",\"start_samples\":0,\"end_samples\":1323000}")
expect_ok "session_export_mix (job)" "$R"
JOB=$(echo "$R" | sc | jq -r '.jobId')
for i in $(seq 1 240); do
	R=$(call export_status "{\"job_id\":\"$JOB\"}")
	ST=$(echo "$R" | sc | jq -r '.state')
	[ "$ST" = "running" ] || break
	sleep 0.5
done
echo "      job $JOB: $(echo "$R" | sc | jq -c '{state, progress, elapsedSeconds, analysis, error}')"
[ "$ST" = "done" ] && pass "export job finished" || fail "export job state $ST"
if [ -f "$OUT/mix.wav" ]; then
	pass "mix.wav exists ($(stat -f %z "$OUT/mix.wav" 2>/dev/null || stat -c %s "$OUT/mix.wav") bytes)"
	command -v afinfo >/dev/null && afinfo "$OUT/mix.wav" | grep -E "Data format|estimated duration" | sed 's/^/      /'
else
	fail "mix.wav was not written"
fi
R=$(call session_export_mix "{\"path\":\"$OUT/mix16.wav\",\"start_samples\":0,\"end_samples\":441000,\"bit_depth\":16,\"normalize\":true,\"normalize_dbfs\":-1,\"wait_ms\":120000}" 150)
expect_ok "session_export_mix wait_ms, 16 bit, normalized" "$R"
[ "$(echo "$R" | sc | jq -r '.state')" = "done" ] && pass "blocking export done ($(echo "$R" | sc | jq -c '.analysis'))" || fail "blocking export: $(echo "$R" | sc)"
R=$(call export_status '{"job_id":"nope"}'); expect_err "unknown export job" "$R"

R=$(call track_remove "{\"track_id\":\"$DR_TRACK\",\"confirm\":true}"); expect_ok "track_remove confirm" "$R"
R=$(call track_get_info "{\"id\":\"$DR_TRACK\"}"); expect_err "removed track is gone" "$R"
R=$(call track_remove '{"track_id":"1","confirm":true}'); expect_err "track_remove of an unknown id" "$R"

R=$(call session_open_snapshot '{"name":"x"}'); expect_err "session_open_snapshot explains it is not available" "$R"

echo
echo "$FAILS failed check(s)"
exit $FAILS
