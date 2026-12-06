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
run modulation_plugins "$PY" hypnomix/tests/test_modulation_plugins.py
run multiband_plugin "$PY" hypnomix/tests/test_multiband_plugin.py
run reverb_plugin "$PY" hypnomix/tests/test_reverb_plugin.py
run lua_meters "$PY" hypnomix/tests/test_lua_meters.py
# ACE EQ's cuts, ACE Compressor's Range / Auto Release / Mix, Hypnomix Saturator: offline (old sessions bit for bit
# against the plug-ins before the change), then in the engine (catalog, latency, the chain over MCP, an old session)
run eq_comp_saturator "$PY" hypnomix/tests/test_eq_comp_saturator.py
run filter_plugin "$PY" hypnomix/tests/test_filter_plugin.py
run redux_drive_plugins "$PY" hypnomix/tests/test_redux_drive_plugins.py
run deess_plugin "$PY" hypnomix/tests/test_deess_plugin.py
run probe_plugin "$PY" hypnomix/tests/test_probe_plugin.py
run hx_sampler "$PY" hypnomix/tests/test_hx_sampler.py --engine hypnomix/engine/engine-dev --port 5124 --scratch "$SCR/hx-sampler"
run devices3_engine "$PY" hypnomix/tests/devices3_engine_test.py --engine hypnomix/engine/engine-dev --port 4967 --scratch "$SCR/devices3"
# the mastering chain in this tree's own Lua interpreter and plug-ins (Warmth, the glue's Range and Auto Release)
if test -x build/luasession/luasession; then
	run lua_meters_build env HM_LUA=build "$PY" hypnomix/tests/test_lua_meters.py
else
	summary+=("SKIP lua_meters_build (no build/luasession)")
fi
run warp "$PY" hypnomix/tests/warp/warp_test.py --engine hypnomix/engine/engine-dev --port 4923 --session "$SCR/warp"
# the warp audio comparison helper (r4-warp-compare), on synthetic signals only
run warp_compare "$PY" hypnomix/tests/warp/compare_test.py
# Warp maps, phase B (LIVE_GAPS #1/#2): live warp in the region read path, modes, regions following the tempo,
# real-time bounce, locate, loop, save/reopen, undo, CPU budget (hypnomix/WARP.md)
run warp_rt "$PY" hypnomix/tests/warp/warp_rt_test.py --engine hypnomix/engine/engine-dev --port 4975 --scratch "$SCR/warp-rt"
run takes "$PY" hypnomix/tests/takes/takes_test.py --engine hypnomix/engine/engine-dev --port 4931 --session "$SCR/takes/Demo" --record
# sidechains and group tracks over MCP, on a clone of a real session (GROUPS_SOURCE, default the e2e Demo copy)
GSRC=${GROUPS_SOURCE:-$HOME/hypnomix-daw/test-sessions/e2e/Demo}
if test -f "$GSRC/$(basename "$GSRC").ardour"; then
	run groups "$PY" hypnomix/tests/groups_test.py --engine hypnomix/engine/engine-dev --port 4933 --source "$GSRC" --session "$SCR/groups"
else
	summary+=("SKIP groups (no session at $GSRC: set GROUPS_SOURCE to a session with Bass and Drums tracks)")
fi
run meters "$PY" hypnomix/tests/meters_test.py --engine hypnomix/engine/engine-dev --port 4935 --scratch "$SCR/meters"
run cues "$PY" hypnomix/tests/cues_test.py --engine hypnomix/engine/engine-dev --port 4941 --session "$SCR/cues/Demo" --source "$GSRC"
run cue_capture "$PY" hypnomix/tests/cue_capture_test.py --engine hypnomix/engine/engine-dev --port 5025 --scratch "$SCR/cue-capture"
# cue slot recording engine stability: stop while recording, re-arm churn, recording over a playing slot, far locates
# with cue markers, random slot stress, SIGTERM while rolling (the v1.1.0 crash/freeze regressions)
run cue_slot_stability "$PY" hypnomix/tests/cue_slot_stability_test.py --engine hypnomix/engine/engine-dev --port 5033 --scratch "$SCR/cue-stability"
run scene_tools "$PY" hypnomix/tests/scene_tools_test.py --engine hypnomix/engine/engine-dev --port 5023 --scratch "$SCR/scene-tools"
run region_source "$PY" hypnomix/tests/region_source_test.py --engine hypnomix/engine/engine-dev --port 4991 --scratch "$SCR/regionsource/Demo"
run transport_stop "$PY" hypnomix/tests/transport_stop_test.py --engine hypnomix/engine/engine-dev --port 4943 --session "$SCR/transport/Demo" --source "$GSRC"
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
# MPE loop wrap: reset burst before the new pass, controller state at loop start restored, no stale
# expression carried across the wrap; offline bounce starting mid-note chases the held note
run mpe_loop_wrap "$PY" hypnomix/tests/mpe_loop_wrap_test.py --engine hypnomix/engine/engine-dev --port 4952 --scratch "$SCR/mpe-loop-wrap"
# the loop edited while rolling (MPE and plain MIDI track: no stuck or doubled notes, restores from one loop range,
# a loop shorter than a cycle, looping off mid-pass), and live input held across the wrap (deferred and mid-cycle)
run mpe_loop_edit "$PY" hypnomix/tests/mpe_loop_edit_test.py --engine hypnomix/engine/engine-dev --port 5180 --scratch "$SCR/mpe-loop-edit"
# loop wrap and stop through an installed third-party VST3 synth (Surge XT, else Vital, else Equator2)
# (the test looks in the real user's VST3 folder, not the test HOME)
RHOME=$(eval echo "~$(id -un)")
if test -d "$RHOME/Library/Audio/Plug-Ins/VST3/Surge XT.vst3" || test -d "/Library/Audio/Plug-Ins/VST3/Surge XT.vst3" \
	|| test -d /Library/Audio/Plug-Ins/VST3/Vital.vst3 || test -d /Library/Audio/Plug-Ins/VST3/Equator2.vst3; then
	run mpe_synth_wrap "$PY" hypnomix/tests/mpe_synth_wrap_test.py --engine hypnomix/engine/engine-dev --port 5185 --scratch "$SCR/mpe-synth-wrap"
else
	summary+=("SKIP mpe_synth_wrap (no Surge XT, Vital or Equator2 VST3 installed)")
fi
# note edits on an MPE clip (delete, move, carry expression) heard on playback
run mpe_note_edit "$PY" hypnomix/tests/mpe_note_edit_test.py --engine hypnomix/engine/engine-dev --port 4951 --scratch "$SCR/mpe-note-edit"
# Generic MIDI surface vs MPE: verify bend, pressure and CC 74 on channels 2-16 are not swallowed
run mpe_surface "$PY" hypnomix/tests/mpe_surface_test.py --engine hypnomix/engine/engine-dev --port 4991 --scratch "$SCR/mpe-surface"
# MIDI region start under Discrete lists: split / trimmed region starts with controller values in force
run mpe_region_start "$PY" hypnomix/tests/mpe_region_start_test.py --engine hypnomix/engine/engine-dev --port 5104 --scratch "$SCR/mpe-region-start"
# Automation over MCP (LIVE_GAPS #13): list/get/write/clear/set_state, S-curves, the 7 dB/s check, undo, playback, reopen
run automation "$PY" hypnomix/tests/automation_test.py --engine hypnomix/engine/engine-dev --port 4971 --scratch "$SCR/automation"
# Automation recording over MCP (write/touch/latch)
run automation_write "$PY" hypnomix/tests/automation_write_test.py --engine hypnomix/engine/engine-dev --port 5080 --scratch "$SCR/automation-write"
# The tempo map over MCP (LIVE_GAPS #15): tempo_get_map, tempo_set_points (ramps), tempo_set_meter, undo, reopen
run tempo "$PY" hypnomix/tests/tempo_test.py --engine hypnomix/engine/engine-dev --port 4973 --scratch "$SCR/tempo"
# Latency and buffer info over MCP: engine_get_latency, track_get_latency, session_get_info.buffer_size
run latency "$PY" hypnomix/tests/latency_test.py --engine hypnomix/engine/engine-dev --port 5027 --scratch "$SCR/latency"
# Solo isolate, solo safe, listen (AFL/PFL), solo modes, clear solos, monitor section
run solo_modes "$PY" hypnomix/tests/solo_modes_test.py --engine hypnomix/engine/engine-dev --port 5029 --scratch "$SCR/solo-modes"
# VCA faders over MCP: vca_list, vca_create, vca_remove, vca_assign, vca_unassign, vca_set_gain_db, vca_set_mute, vca_set_solo
run vca "$PY" hypnomix/tests/vca_test.py --engine hypnomix/engine/engine-dev --port 5031 --scratch "$SCR/vca"
# Retroactive Capture MIDI over MCP: midi_capture_status, midi_capture, midi_capture_clear
run capture_midi "$PY" hypnomix/tests/capture_midi_test.py --engine hypnomix/engine/engine-dev --port 5043 --scratch "$SCR/capture-midi"
# Control truth over MCP: plugin/set_enabled bypass port, automation-guarded setters, track/get_info automation states
run control_truth "$PY" hypnomix/tests/control_truth_test.py --engine hypnomix/engine/engine-dev --port 5070 --scratch "$SCR/control-truth"
# Instrument tracks and SF2 loading over MCP: track_add_midi, instrument_set, sf2_load
run instrument_track "$PY" hypnomix/tests/instrument_track_test.py --engine hypnomix/engine/engine-dev --port 5073 --scratch "$SCR/instrument-track"
# Richer plug-in control descriptions and inline display PNGs over MCP
run plugin_controls "$PY" hypnomix/tests/plugin_controls_test.py --engine hypnomix/engine/engine-dev --port 5072 --scratch "$SCR/plugin-controls"
# Plugin removal on the UI/event-loop thread while transport rolls (including guarded Cardinal FX/Synth check)
run plugin_remove "$PY" hypnomix/tests/plugin_remove_test.py --engine hypnomix/engine/engine-dev --port 5074 --scratch "$SCR/plugin-remove"
# Batch stems export over MCP (LIVE_GAPS #22): dry, pre_fader, post_fader, via_master, SRC, dither, tail, refusals
run stems "$PY" hypnomix/tests/stems_test.py --engine hypnomix/engine/engine-dev --port 5040 --scratch "$SCR/stems"
# Track macro controls over MCP (LIVE_GAPS #18): macro_list, macro_set, macro_map, macro_unmap, automation, undo, reopen
run macros "$PY" hypnomix/tests/macros_test.py --engine hypnomix/engine/engine-dev --port 5041 --scratch "$SCR/macros"
# MIDI effects: HypnoMix Chord, HypnoMix Scale, and shipped Lua arpeggiators
run midi_effects "$PY" hypnomix/tests/midi_effects_test.py --engine hypnomix/engine/engine-dev --port 5044 --scratch "$SCR/midi-effects"
# Named serial racks over MCP (RACKS_MAP step 2): rack_create, rack_list, rack_set (undo/redo), reorder/remove, persist, rack_delete
run racks_serial "$PY" hypnomix/tests/racks_serial_test.py --engine hypnomix/engine/engine-dev --port 5042 --scratch "$SCR/racks-serial"
# LV2 plug-in file properties over MCP: plugin_get_files, plugin_set_file (ACE Fluid Synth + hx-pathtest.lv2)
run plugin_file "$PY" hypnomix/tests/plugin_file_test.py --engine hypnomix/engine/engine-dev --port 4991 --scratch "$SCR/plugin-file"
# Audio I/O routing and monitoring over MCP: io_list_hardware, track_get_io, tracks_from_inputs, route outputs, monitoring
run io_routing "$PY" hypnomix/tests/io_engine_test.py --engine hypnomix/engine/engine-dev --port 5134 --scratch "$SCR/io-routing"
# Region (clip) effects over MCP: list/add/remove/set_enabled/get_description/set_parameter, undo, save/reload
run region_fx "$PY" hypnomix/tests/region_fx_engine_test.py --engine hypnomix/engine/engine-dev --port 5130 --scratch "$SCR/region-fx"
# Consolidate (Cmd+J) over MCP (r22-eng-consolidate): region_consolidate, region_unconsolidate
run consolidate "$PY" hypnomix/tests/consolidate_test.py --engine hypnomix/engine/engine-dev --port 5143 --scratch "$SCR/consolidate"
# Virtual keyboard over MCP (r22-eng-virtual-keys): midi_virtual_note, midi_virtual_panic, midi_virtual_route
run virtual_keys "$PY" hypnomix/tests/virtual_keys_test.py --engine hypnomix/engine/engine-dev --port 5144 --scratch "$SCR/virtual-keys"
# Save and reopen round-trip over MCP: full session state diff across two save/reopen cycles
run save_reopen "$PY" hypnomix/tests/save_reopen_test.py --engine hypnomix/engine/engine-dev --port 5152 --scratch "$SCR/save-reopen"
# Plug-in scanning (r16-eng-plugin-scan): scanner helpers, plugin_rescan, plugin_scan_status, LV2 categories
run plugin_scan "$PY" hypnomix/tests/plugin_scan_test.py --engine hypnomix/engine/engine-dev --port 5071 --scratch "$SCR/plugin-scan"
# Plug-in host isolation (r24-eng-plugin-host-isolation): scan failure guard, crash blocklist, session reopen bypass
run plugin_isolation "$PY" hypnomix/tests/plugin_isolation_test.py --engine hypnomix/engine/engine-dev --port 5160 --scratch "$SCR/plugin-isolation"
# The engine ending by itself (device lost, rate change, plug-in hang, uncaught exception) keeps unsaved work in
# <snapshot>.pending and exits with a code per cause; fatal signals print one crash line
run engine_recovery "$PY" hypnomix/tests/engine_recovery_test.py --engine hypnomix/engine/engine-dev --port 5197 --scratch "$SCR/engine-recovery"
run main_thread_edits "$PY" hypnomix/tests/main_thread_edits_test.py --engine hypnomix/engine/engine-dev --port 5198 --scratch "$SCR/main-thread-edits"
# macOS kit hardened runtime + disable-library-validation entitlement (r24-eng-mac-plugin-entitlement)
run kit_entitlements "$PY" hypnomix/tests/kit_entitlements_test.py --port 5161 --scratch "$SCR/kit-entitlements"
# Track freeze over MCP (LIVE_GAPS #23): track_freeze_state, track_freeze, track_unfreeze, persist, refusals
run freeze "$PY" hypnomix/tests/freeze_test.py --engine hypnomix/engine/engine-dev --port 4991 --scratch "$SCR/freeze"
# MIDI Map / Learn over MCP (r22-eng-midi-learn): learn start/cancel/timeout, list, set, remove, clear, reopen
run midi_map "$PY" hypnomix/tests/midi_map_test.py --engine hypnomix/engine/engine-dev --port 5141 --scratch "$SCR/midi-map"
# Native plug-in editor windows over MCP (r24-eng-plugin-editor-windows)
run plugin_editor "$PY" hypnomix/tests/plugin_editor_test.py --engine hypnomix/engine/engine-dev --port 5162 --scratch "$SCR/plugin-editor"
# Live device taps (r25-eng-device-taps): device_watch, device_unwatch, device_response, spectrum/dynamics in meter stream
run device_taps "$PY" hypnomix/tests/device_taps_test.py --engine hypnomix/engine/engine-dev --port 5170 --scratch "$SCR/device-taps"
# Loop recording into take lanes (r22-eng-loop-record-takes): record mode tools, persistence, loop takes
run loop_record "$PY" hypnomix/tests/loop_record_test.py --engine hypnomix/engine/engine-dev --port 5142 --scratch "$SCR/loop-record"
# Bundled Dragonfly Reverb LV2 plug-ins (r26-eng-dragonfly-bundle): skipped when bundles aren't built
if test -d build/libs/LV2/DragonflyHallReverb.lv2; then
	run dragonfly "$PY" hypnomix/tests/dragonfly_test.py --engine hypnomix/engine/engine-dev --port 5163 --scratch "$SCR/dragonfly"
else
	summary+=("SKIP dragonfly (no build/libs/LV2/DragonflyHallReverb.lv2: run hypnomix/build_dragonfly.sh)")
fi
# MIDI clock send and sync source selection over MCP on Dummy Loopback MIDI
run midi_clock "$PY" hypnomix/tests/midi_clock_test.py --engine hypnomix/engine/engine-dev --port 5172 --scratch "$SCR/midi-clock"
# Two-instance Ableton Link sync over MCP on ports 5173/5174
run link "$PY" hypnomix/tests/link_test.py --engine hypnomix/engine/engine-dev --port-a 5173 --port-b 5174 --scratch "$SCR/link"
# Metronome click and count-in over MCP: transport_set_click, transport_set_count_in, transport_get_state
run click "$PY" hypnomix/tests/click_test.py --engine hypnomix/engine/engine-dev --port 5015 --scratch "$SCR/click"
# session_autosave, track_set_gain, dsp_load/xruns in engine_get_latency, tool-name error barrier over MCP
run engine_tools "$PY" hypnomix/tests/engine_tools_test.py --engine hypnomix/engine/engine-dev --port 5016 --scratch "$SCR/engine-tools"
# MIDI note edit+add (one undo step) and midi_note_preview over MCP
run midi_note_add "$PY" hypnomix/tests/midi_note_add_test.py --engine hypnomix/engine/engine-dev --port 5011 --scratch "$SCR/midi-note-add"
# Session Save As and templates over MCP: session_save_as, session_save_template, session_list_templates, --new --template
run session_files "$PY" hypnomix/tests/session_files_test.py --engine hypnomix/engine/engine-dev --port 5021 --scratch "$SCR/session-files"
# Region extras over MCP: region/rename, region/consolidate, track/set_delay, undo, bounce shift, reopen
run region_tools "$PY" hypnomix/tests/region_tools_test.py --engine hypnomix/engine/engine-dev --port 5005 --scratch "$SCR/region-tools"
run mcp_fuzz "$PY" hypnomix/tests/mcp_fuzz_test.py --engine hypnomix/engine/engine-dev --port 5151 --scratch "$SCR/mcp-fuzz"
# Region reverse and slip over MCP (LIVE_GAPS section 2): region_reverse, region_slip, undo, refusals, reopen
run region_edits "$PY" hypnomix/tests/region_edits_test.py --engine hypnomix/engine/engine-dev --port 5019 --scratch "$SCR/region-edits"
# Insert time / delete time over MCP: session_insert_time, session_delete_time, split, tracks subset, undo, reopen
run ripple_time "$PY" hypnomix/tests/ripple_time_test.py --engine hypnomix/engine/engine-dev --port 5017 --scratch "$SCR/ripple-time"
# Plug-in presets over MCP: plugin_list_presets, plugin_load_preset, plugin_save_preset, overwrite, refusals, reopen
run plugin_presets "$PY" hypnomix/tests/plugin_presets_test.py --engine hypnomix/engine/engine-dev --port 5001 --scratch "$SCR/plugin-presets"
# MIDI CC, pitch bend and pressure over MCP: midi_cc_list, midi_cc_write, midi_cc_clear, MPE isolation, undo, reopen
run midi_cc "$PY" hypnomix/tests/midi_cc_test.py --engine hypnomix/engine/engine-dev --port 5013 --scratch "$SCR/midi-cc"
# Record format (engine 0.5.0): session_get/set_record_format, FLAC / 16-bit takes, Create Fades, a clean session on open
run record_format "$PY" hypnomix/tests/record_format_test.py --engine hypnomix/engine/engine-dev --port 5146 --scratch "$SCR/record-format"
# Audio device (engine 0.5.0): audio_get_device / audio_set_device switch device, rate and buffer size live (Dummy generators)
run audio_device "$PY" hypnomix/tests/audio_device_test.py --engine hypnomix/engine/engine-dev --port 5199 --scratch "$SCR/audio-device"
# A MIDI region made longer than its notes (the piano roll's whole-clip Dup), its undo steps, reopen
run midi_region_extend "$PY" hypnomix/tests/midi_region_extend_test.py --engine hypnomix/engine/engine-dev --port 5147 --scratch "$SCR/midi-region-extend"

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
# HypnoMix Simpler (hx-simpler.lv2): classic / one-shot / slice playback of a single sample
run hx_simpler "$PY" hypnomix/tests/test_hx_simpler.py --engine hypnomix/engine/engine-dev --port 5121 --scratch "$SCR/hx-simpler"
# sfizz SFZ sampler LV2 (built by hypnomix/build_sfizz.sh): skipped when no built sfizz.lv2 is present
if test -d build/sfizz/sfizz.lv2 || test -d tools/osx_packaging/HypnomixEngine/lib/LV2/sfizz.lv2; then
	run sfizz_plugin "$PY" hypnomix/tests/sfizz_plugin_test.py --engine hypnomix/engine/engine-dev --port 5120 --scratch "$SCR/sfizz"
else
	summary+=("SKIP sfizz_plugin (no built sfizz.lv2: run hypnomix/build_sfizz.sh)")
fi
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
