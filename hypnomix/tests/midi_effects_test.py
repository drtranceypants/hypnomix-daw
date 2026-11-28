#!/usr/bin/env python3
"""Test HypnoMix MIDI effects (HypnoMix Chord, HypnoMix Scale, and shipped Lua arpeggiators).

1. Direct Lua DSP unit tests for share/scripts/hx_chord.lua and share/scripts/hx_scale.lua:
   - Chord: one note in -> expected chord notes + velocities out, matching note-offs,
     overlapping input notes with shared output notes (no hanging note, no premature cut),
     mid-note shift change (note-offs match the originally sounded notes).
   - Scale: every out-of-scale note snaps to the expected scale note (Major, Minor, modes,
     pentatonics, Chromatic = off), mid-note scale change (note-off follows mapped note),
     overlapping input notes snapping to the same output note (no hanging note).

2. Live engine MCP test on port 5044 (Dummy backend, new session "Demo" in scratch dir):
   - plugin_list_available lists HypnoMix Chord, HypnoMix Scale, Arpeggiator,
     Arpeggiator (Barlow), and Arpeggiator (Raptor) with category == "midi_effect".
   - plugin_add_by_plugin_id adds them pre-instrument (position: 0) on a MIDI track.

Usage:
  python3 hypnomix/tests/midi_effects_test.py [--engine hypnomix/engine/engine-dev]
      [--port 5044] [--scratch DIR] [--keep]
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOP = HERE.parent.parent
sys.path.insert(0, str(HERE / "mpe"))
import mpe_engine  # noqa: E402

results = []


def check(name, ok, detail=""):
    results.append({"check": name, "ok": bool(ok), "detail": detail})
    print(("PASS " if ok else "FAIL ") + name + (": " + detail if detail else ""), flush=True)
    return bool(ok)


LUA_HARNESS = r"""
local chord_path = arg[1]
local scale_path = arg[2]

local function load_dsp(path)
   local env = setmetatable({}, { __index = _G })
   env.ardour = function(t) env._meta = t end
   local fn, err = loadfile(path, "t", env)
   assert(fn, "loadfile failed: " .. tostring(err))
   fn()
   return env
end

local function run_block(env, ctrl_arr, events)
   env.CtrlPorts = { array = function() return ctrl_arr end }
   env.midiin = events
   env.midiout = {}
   env.dsp_run(nil, nil, 256)
   return env.midiout
end

local function note_on(t, ch, n, v)
   return { time = t, data = { 0x90 + ch, n, v } }
end

local function note_off(t, ch, n)
   return { time = t, data = { 0x80 + ch, n, 0 } }
end

local function events_str(evs)
   local parts = {}
   for _, ev in ipairs(evs) do
      local st, n, v = table.unpack(ev.data)
      local kind = ((st & 0xf0) == 0x90 and v > 0) and "ON" or (((st & 0xf0) == 0x80 or ((st & 0xf0) == 0x90 and v == 0)) and "OFF" or string.format("0x%02x", st))
      table.insert(parts, string.format("%s:%d:%d", kind, n or -1, v or -1))
   end
   return table.concat(parts, ",")
end

local function check_eq(label, got, want)
   if got ~= want then
      error(label .. ": got [" .. tostring(got) .. "], want [" .. tostring(want) .. "]")
   end
   print("LUA_PASS " .. label)
end

-- ==================== HypnoMix Chord tests ====================
do
   local ch = load_dsp(chord_path)
   check_eq("chord_name", ch._meta.name, "HypnoMix Chord")
   check_eq("chord_category", ch._meta.category, "midi_effect")

   -- Shift1=+4 (vel 0.8), Shift2=+7 (vel 0.6), others 0, Bypass=0
   local ctrl = { 4, 0.8, 7, 0.6, 0, 1.0, 0, 1.0, 0, 1.0, 0, 1.0, 0 }

   -- Single note in -> major triad out
   local out1 = run_block(ch, ctrl, { note_on(1, 0, 60, 100) })
   check_eq("chord_single_on", events_str(out1), "ON:60:100,ON:64:80,ON:67:60")

   local out2 = run_block(ch, ctrl, { note_off(10, 0, 60) })
   check_eq("chord_single_off", events_str(out2), "OFF:60:0,OFF:64:0,OFF:67:0")

   -- Overlapping notes sharing note 64 (C4 -> 60,64,67; E4 -> 64,68,71)
   local ov1 = run_block(ch, ctrl, { note_on(1, 0, 60, 100) })
   check_eq("chord_overlap_c4_on", events_str(ov1), "ON:60:100,ON:64:80,ON:67:60")

   local ov2 = run_block(ch, ctrl, { note_on(2, 0, 64, 100) })
   -- 64 is already held, so only 68 and 71 should turn on
   check_eq("chord_overlap_e4_on", events_str(ov2), "ON:68:80,ON:71:60")

   local ov3 = run_block(ch, ctrl, { note_off(3, 0, 60) })
   -- 64 is still held by E4, so only 60 and 67 turn off
   check_eq("chord_overlap_c4_off", events_str(ov3), "OFF:60:0,OFF:67:0")

   local ov4 = run_block(ch, ctrl, { note_off(4, 0, 64) })
   -- Now 64, 68, 71 all turn off; zero hanging notes
   check_eq("chord_overlap_e4_off", events_str(ov4), "OFF:64:0,OFF:68:0,OFF:71:0")

   -- Mid-note shift change: C4 on with +4, then change Shift1 to +5, then C4 off
   local mn1 = run_block(ch, { 4, 1.0, 0, 1.0, 0, 1.0, 0, 1.0, 0, 1.0, 0, 1.0, 0 }, { note_on(1, 0, 60, 90) })
   check_eq("chord_midnote_on", events_str(mn1), "ON:60:90,ON:64:90")
   local mn2 = run_block(ch, { 5, 1.0, 0, 1.0, 0, 1.0, 0, 1.0, 0, 1.0, 0, 1.0, 0 }, { note_off(2, 0, 60) })
   check_eq("chord_midnote_off", events_str(mn2), "OFF:60:0,OFF:64:0")

   -- Bypass switched on mid-note: the note-off still releases the chord tones that sounded
   local bp1 = run_block(ch, { 7, 1.0, 0, 1.0, 0, 1.0, 0, 1.0, 0, 1.0, 0, 1.0, 0 }, { note_on(1, 0, 62, 100) })
   check_eq("chord_bypass_on", events_str(bp1), "ON:62:100,ON:69:100")
   local bp2 = run_block(ch, { 7, 1.0, 0, 1.0, 0, 1.0, 0, 1.0, 0, 1.0, 0, 1.0, 1 }, { note_off(2, 0, 62) })
   check_eq("chord_bypass_off", events_str(bp2), "OFF:62:0,OFF:69:0")

   -- The same input note struck twice before its offs: one sounding copy, released by the second off
   local d1 = run_block(ch, ctrl, { note_on(1, 0, 48, 100), note_on(2, 0, 48, 100) })
   check_eq("chord_double_on", events_str(d1), "ON:48:100,ON:52:80,ON:55:60")
   local d2 = run_block(ch, ctrl, { note_off(3, 0, 48) })
   check_eq("chord_double_off1", events_str(d2), "")
   local d3 = run_block(ch, ctrl, { note_off(4, 0, 48) })
   check_eq("chord_double_off2", events_str(d3), "OFF:48:0,OFF:52:0,OFF:55:0")
end

-- ==================== HypnoMix Scale tests ====================
do
   local sc = load_dsp(scale_path)
   check_eq("scale_name", sc._meta.name, "HypnoMix Scale")
   check_eq("scale_category", sc._meta.category, "midi_effect")

   -- Chromatic (Scale=0): pass through unchanged
   local chr = run_block(sc, { 0, 0, 0, 0 }, { note_on(1, 0, 61, 100), note_off(5, 0, 61) })
   check_eq("scale_chromatic", events_str(chr), "ON:61:100,OFF:61:0")

   -- C Major (Root=0, Scale=1, Direction=0 Nearest: tie snaps down)
   -- Out-of-scale pitch classes in C Major: 61->60, 63->62, 66->65, 68->67, 70->69
   local expected_c_maj = { [61]=60, [63]=62, [66]=65, [68]=67, [70]=69 }
   for inp, want in pairs(expected_c_maj) do
      local out = run_block(sc, { 0, 1, 0, 0 }, { note_on(1, 0, inp, 100), note_off(5, 0, inp) })
      check_eq("scale_cmaj_" .. inp, events_str(out), string.format("ON:%d:100,OFF:%d:0", want, want))
   end

   -- C Major Up (Direction=2): 61->62
   local up = run_block(sc, { 0, 1, 2, 0 }, { note_on(1, 0, 61, 100), note_off(5, 0, 61) })
   check_eq("scale_cmaj_up", events_str(up), "ON:62:100,OFF:62:0")

   -- A Minor Pentatonic (Root=9, Scale=10: A C D E G), Nearest, ties snap down
   local expected_a_minpent = { [61]=60, [63]=62, [65]=64, [66]=67, [68]=67, [70]=69, [71]=72 }
   for inp, want in pairs(expected_a_minpent) do
      local out = run_block(sc, { 9, 10, 0, 0 }, { note_on(1, 0, inp, 100), note_off(5, 0, inp) })
      check_eq("scale_aminpent_" .. inp, events_str(out), string.format("ON:%d:100,OFF:%d:0", want, want))
   end
   -- Down (Direction=1): F#4 (66) -> E4 (64)
   local dn = run_block(sc, { 9, 10, 1, 0 }, { note_on(1, 0, 66, 100), note_off(5, 0, 66) })
   check_eq("scale_aminpent_down", events_str(dn), "ON:64:100,OFF:64:0")

   -- Mid-note scale change: C#4 (61) in C Major -> 60; change to D Major (Root=2, Scale=1); release 61 -> OFF:60
   local ms1 = run_block(sc, { 0, 1, 0, 0 }, { note_on(1, 0, 61, 100) })
   check_eq("scale_midnote_on", events_str(ms1), "ON:60:100")
   local ms2 = run_block(sc, { 2, 1, 0, 0 }, { note_off(2, 0, 61) })
   check_eq("scale_midnote_off", events_str(ms2), "OFF:60:0")

   -- Overlapping notes snapping to the same scale note (60 and 61 both -> 60 in C Major)
   local so1 = run_block(sc, { 0, 1, 0, 0 }, { note_on(1, 0, 60, 100) })
   check_eq("scale_overlap_60_on", events_str(so1), "ON:60:100")
   local so2 = run_block(sc, { 0, 1, 0, 0 }, { note_on(2, 0, 61, 100) })
   check_eq("scale_overlap_61_on", events_str(so2), "")
   local so3 = run_block(sc, { 0, 1, 0, 0 }, { note_off(3, 0, 60) })
   check_eq("scale_overlap_60_off", events_str(so3), "")
   local so4 = run_block(sc, { 0, 1, 0, 0 }, { note_off(4, 0, 61) })
   check_eq("scale_overlap_61_off", events_str(so4), "OFF:60:0")
end

print("LUA_ALL_OK")
"""


def find_lua_runner():
    """Find a Lua 5.3+ interpreter (system lua/lua5.3/lua5.4 or built luasession)."""
    for cand in ("lua", "lua5.4", "lua5.3"):
        p = shutil.which(cand)
        if p:
            return [p], dict(os.environ)
    luasess = TOP / "build" / "luasession" / "luasession"
    if luasess.exists():
        return [
            "sh",
            "-c",
            'TOP="$0"; . "$TOP/build/gtk2_ardour/ardev_common_waf.sh"; exec "$TOP/build/luasession/luasession" "$@"',
            str(TOP),
        ], dict(os.environ)
    return None, None


def run_lua_unit_tests(scratch: Path):
    cmd, env = find_lua_runner()
    if not cmd:
        check("lua_interpreter_found", False, "no lua or build/luasession found")
        return
    harness = scratch / "midi_effects_harness.lua"
    harness.write_text(LUA_HARNESS)
    p = subprocess.run(
        cmd + [str(harness), str(TOP / "share" / "scripts" / "hx_chord.lua"), str(TOP / "share" / "scripts" / "hx_scale.lua")],
        env=env,
        capture_output=True,
        text=True,
        timeout=30,
    )
    ok = p.returncode == 0 and "LUA_ALL_OK" in p.stdout
    check("lua_dsp_unit_tests", ok, (p.stdout + p.stderr).strip()[-400:] if not ok else "all Lua Chord/Scale assertions passed")


def run_engine_tests(engine_exe: str, port: int, scratch: Path):
    home = scratch / "home"
    hm_home = scratch / "hypnomix_home"
    app_home = scratch / "app_home"
    sess_dir = scratch / "Demo"
    for d in (home, hm_home, app_home):
        d.mkdir(parents=True, exist_ok=True)

    os.environ["HOME"] = str(home)
    os.environ["HYPNOMIX_HOME"] = str(hm_home)
    os.environ["HYPNOMIX_APP_HOME"] = str(app_home)
    os.environ["HYPNOMIX_DISKCARE"] = "off"

    eng = mpe_engine.Engine(engine_exe, port, str(home), str(scratch / "engine.log"))
    try:
        eng.start(["--new", "--rate", "48000", str(sess_dir), "Demo"])
        check("engine_started", True, f"port {port}")

        res = eng.call("plugin_list_available", {"type": "lua"})
        plugins = res.get("plugins", [])
        by_name = {p.get("name"): p for p in plugins}

        expected = [
            "HypnoMix Chord",
            "HypnoMix Scale",
            "Arpeggiator",
            "Arpeggiator (Barlow)",
            "Arpeggiator (Raptor)",
        ]
        for name in expected:
            p = by_name.get(name)
            ok = p is not None and p.get("category") == "midi_effect"
            detail = f"pluginId={p.get('pluginId')} category={p.get('category')}" if p else "not found"
            check(f"catalog_{name}", ok, detail)

        # Create a MIDI track and find its id
        eng.call("tracks_add", {"type": "midi", "name": "Keys", "count": 1})
        tl = eng.call("tracks_list", {"includeHidden": True}).get("tracks", [])
        track_id = next((str(t["id"]) for t in tl if t.get("name") == "Keys"), None)
        check("midi_track_created", bool(track_id), f"id={track_id}")

        def plugin_names():
            info = eng.call("track_get_info", {"id": track_id})
            ps = sorted(info.get("plugins", []), key=lambda p: p.get("index", 0))
            return [p.get("name") for p in ps]

        # Put an instrument on the track first, if the catalog has one
        all_res = eng.call("plugin_list_available", {})
        inst = next((p for p in all_res.get("plugins", []) if p.get("isInstrument")), None)
        if inst:
            eng.call("plugin_add_by_plugin_id", {"id": track_id, "pluginId": inst["pluginId"]})
        check("instrument_added", inst is not None, inst["name"] if inst else "no instrument in catalog")

        # Add all five MIDI effects before the instrument (position: 0, so the last added ends up first)
        for key in reversed(expected):
            eng.call("plugin_add_by_plugin_id", {"id": track_id, "pluginId": by_name[key]["pluginId"], "position": 0})

        names = plugin_names()
        check(
            "pre_instrument_order",
            names[:5] == expected and (not inst or names[5:6] == [inst["name"]]),
            f"order={names}",
        )
    finally:
        eng.stop()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
    ap.add_argument("--port", type=int, default=5044)
    ap.add_argument("--scratch", default="")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scratch = Path(args.scratch) if args.scratch else Path(tempfile.mkdtemp(prefix="hm-midi-fx-"))
    scratch.mkdir(parents=True, exist_ok=True)
    try:
        run_lua_unit_tests(scratch)
        run_engine_tests(args.engine, args.port, scratch)
    finally:
        if not args.keep and not args.scratch:
            shutil.rmtree(scratch, ignore_errors=True)

    failed = [r for r in results if not r["ok"]]
    print(f"\n# {len(results) - len(failed)}/{len(results)} passed, {len(failed)} failed")
    return len(failed)


if __name__ == "__main__":
    sys.exit(main())
