#!/usr/bin/env python3
"""Check that the Generic MIDI control surface does not swallow MPE expression (CC 74, pitch bend, channel pressure)
on member channels 2-16 when fed from the same MIDI input port as a track.

  mpe_surface_test.py [--engine hypnomix/engine/engine-dev] [--port 4991] --scratch DIR [--keep]

Uses the Dummy backend with --midi "8 in, 8 out, Loopback":
- Src plays a short 16-channel MPE stream (global ch 1 + member channels 2-16, each with bend, channel pressure and
  CC 74 curves) into system:midi_playback_dummy_1.
- Rec records from system:midi_capture_dummy_1 with the per-note monitor attached and polled.
- In the "surface_on" run, the Generic MIDI control surface is enabled in the session XML, its "MIDI Control In"
  port is connected to system:midi_capture_dummy_1, and CC 74 on channel 2 is bound to a third track's ("Target")
  gain controllable.
- In the "surface_off" run (baseline), no Generic MIDI Protocol node is present.

Both runs must match the written MIDI file event-for-event in the monitor ring and in the recorded file (mpe_diff),
and on every member channel 2-16 the CC 74, bend and pressure counts must equal what was sent.
Exit status: number of failed checks. DIR is removed at the end unless --keep.
"""
import argparse, json, os, re, shutil, sys, time
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "mpe"))
import mpe_input_test as mit  # noqa: E402
import mpe_engine, mpe_smf, mpe_diff  # noqa: E402

PPQ = mpe_smf.PPQ
BAR = 4 * PPQ
LOOP_OUT, LOOP_IN = "system:midi_playback_dummy_1", "system:midi_capture_dummy_1"

SPEC_MPE16 = {
    "zone": "lower",
    "members": 15,
    "setup_tick": None,
    "end": 3 * BAR,
    "notes": [
        mit.note(
            c,
            48 + c,
            PPQ // 2 + 15 * c,
            PPQ // 2 + 15 * c + 2 * PPQ,
            round(-0.5 + 0.06 * c, 3),
            steps=8,
            every=120,
            bend_step=0.05,
        )
        for c in range(1, 17)
    ],
}


def find_gain_controllable_id(ardour_xml, track_name):
    """Return the PBD::ID string of TRACK_NAME's gaincontrol Controllable in ARDOUR_XML."""
    root = ET.fromstring(ardour_xml)
    for route in root.iter("Route"):
        if route.get("name") == track_name:
            for ctrl in route.iter("Controllable"):
                if ctrl.get("name") == "gaincontrol":
                    return ctrl.get("id")
    return None


def inject_generic_midi_protocol(ardour_xml, gain_ctrl_id):
    """Add an active Generic MIDI Protocol node connected to LOOP_IN with CC 74 ch 2 (0-based ch 1) bound to gain.
    motorized="1" turns off the surface's pickup (which ignores values far from the control's current position), so
    the run shows whether the binding acts on CC 74 that also reaches the track."""
    proto = (
        '<Protocol name="Generic MIDI" active="1" config="Generic MIDI" '
        'feedback-interval="10000" threshold="10" motorized="1">'
        '<Input>'
        '<Port name="MIDI Control In" type="midi" direction="Input">'
        f'<Connection other="{LOOP_IN}"/>'
        '</Port>'
        '</Input>'
        '<Controls>'
        f'<MIDIControllable id="{gain_ctrl_id}" event="0xb0" channel="1" additional="0x4a"/>'
        '</Controls>'
        '</Protocol>'
    )
    if "<ControlProtocols/>" in ardour_xml:
        return ardour_xml.replace("<ControlProtocols/>", f"<ControlProtocols>{proto}</ControlProtocols>", 1)
    if "<ControlProtocols>" in ardour_xml:
        return ardour_xml.replace("<ControlProtocols>", f"<ControlProtocols>{proto}", 1)
    raise mpe_engine.EngineError("no ControlProtocols element in session XML")


def track_gain_db(eng, track_id):
    r = eng.call("track_get_fader", {"id": track_id})
    return r.get("db")


def run_scenario(eng, base, scratch, mid_path, written, label, with_surface):
    d = os.path.join(scratch, label, mpe_engine.NAME)
    snap = mpe_engine.prepare(base, d, mid_path, SPEC_MPE16["end"], BAR, discrete=True)
    x = open(snap).read()
    # Keep nothing else sending into LOOP_OUT or listening to LOOP_IN (prevents Src playthrough feedback loop)
    x = x.replace(f'<Connection other="{LOOP_OUT}"/>', "")
    x = x.replace(f'<Connection other="{LOOP_IN}"/>', "")
    x, k = re.subn(
        r'(<Port name="Src/midi_out 1" type="midi" direction="Output">)<Connection other="Rec/midi_in 1"/>',
        rf'\1<Connection other="{LOOP_OUT}"/>',
        x,
    )
    mit.check(f"{label}: Src output pointed at {LOOP_OUT}", k == 1)

    if with_surface:
        gain_id = find_gain_controllable_id(x, "Target")
        mit.check(f"{label}: found Target gaincontrol id", bool(gain_id), f"id={gain_id}")
        if not gain_id:
            return {}
        x = inject_generic_midi_protocol(x, gain_id)
    open(snap, "w").write(x)

    before = mpe_engine.midifiles(d)
    eng.start([snap])
    res = {}
    try:
        ids = mpe_engine.tracks(eng)
        rec = ids["Rec"]
        eng.call("midi_track_disconnect_input", {"track_id": ids["Src"]})
        r = eng.call("midi_track_connect_input", {"track_id": rec, "port": LOOP_IN, "exclusive": True})
        mit.check(f"{label}: Rec input connected exclusively to {LOOP_IN}", r["connections"] == [LOOP_IN],
                  f"connections={r['connections']}")

        gain_before = track_gain_db(eng, ids["Target"])
        m0 = eng.call("midi_monitor_get", {"track_id": rec})
        mit.check(f"{label}: monitor attached", m0["attachedNow"] and m0["events"] == 0)

        eng.call("track_set_rec_enable", {"id": rec, "value": True})
        eng.call("transport_locate_sample", {"sample": 0})
        eng.call("transport_set_record_enable", {"enabled": True})
        time.sleep(0.5)
        eng.call("transport_play")
        secs = (BAR + SPEC_MPE16["end"]) / PPQ * 0.5 + 0.5
        t0 = time.time()
        polls, since, ring = 0, 0, []
        while time.time() - t0 < secs:
            m = eng.call("midi_monitor_get", {"track_id": rec, "since": since, "max_events": 4096})
            ring += m["recent"]
            since = m["nextSince"]
            polls += 1
            time.sleep(0.05)
        mon = eng.call("midi_monitor_get", {"track_id": rec, "since": since, "max_events": 4096})
        ring += mon["recent"]
        eng.call("transport_stop")
        eng.call("transport_set_record_enable", {"enabled": False})
        time.sleep(0.5)
        gain_after = track_gain_db(eng, ids["Target"])
        eng.call("session_save")

        if with_surface:
            saved_xml = open(snap).read()
            root = ET.fromstring(saved_xml)
            gm_proto = None
            for p in root.iter("Protocol"):
                if p.get("name") == "Generic MIDI":
                    gm_proto = p
                    break
            active_ok = gm_proto is not None and gm_proto.get("active") == "1"
            port_conn_ok = False
            if gm_proto is not None:
                inp = gm_proto.find("Input")
                if inp is not None:
                    for port in inp.iter("Port"):
                        if "MIDI Control In" in (port.get("name") or ""):
                            conns = [c.get("other") for c in port.iter("Connection")] + [
                                c.get("other") for c in port.iter("ExtConnection")
                            ]
                            port_conn_ok = LOOP_IN in conns
            mit.check(f"{label}: Generic MIDI surface active in saved session", active_ok)
            mit.check(f"{label}: MIDI Control In connected to {LOOP_IN}", port_conn_ok)
            moved = (gain_before is not None and gain_after is not None and gain_before != gain_after)
            print(f"  info: {label}: Target gain_db before={gain_before} after={gain_after} "
                  f"(bound CC 74 ch 2 {'MOVED' if moved else 'did not move'} Target gain)", flush=True)
            res["gain_before"] = gain_before
            res["gain_after"] = gain_after
            res["gain_moved"] = moved

        resolves, ring = mit.engine_resolves(ring)
        diffs = mit.compare_monitor(mon, written, label, resolves)
        mit.check(f"{label}: monitor per-channel readback matches file",
                  not diffs, "; ".join(diffs[:6]) or f"{mon['events']} events on {len(mon['channels'])} channels")

        seq_ring, seq_file = mit.ring_sequences(ring), mit.file_sequences(written)
        bad = [k for k in set(seq_file) | set(seq_ring) if seq_ring.get(k) != seq_file.get(k)]
        mit.check(f"{label}: monitor event ring ({polls} polls) matches file value by value",
                  not bad and len(ring) == len(written),
                  f"{len(ring)} read, {len(written)} written; differing={sorted(bad)[:6]}")

        exp = mit.expected_state(written)
        got = {c["ch"]: c for c in mon["channels"]}
        member_bad = []
        for ch in range(2, 17):
            e, g = exp.get(ch, {}), got.get(ch, {}).get("counts", {})
            for field in ("slide", "bend", "pressure"):
                if g.get(field) != e.get(field):
                    member_bad.append(f"ch{ch} {field}: got {g.get(field)} want {e.get(field)}")
        mit.check(f"{label}: member channels 2-16 CC 74, bend, pressure counts match sent",
                  not member_bad, "; ".join(member_bad[:6]) or "all 15 member channels exact")
        res["monitor_ok"] = (not diffs) and (not bad) and (len(ring) == len(written)) and (not member_bad)
    finally:
        eng.stop()

    after = mpe_engine.midifiles(d)
    new = [f for f in after if f not in before and f != "mpe-input.mid"]
    new.sort(key=lambda f: after[f])
    if not new:
        mit.check(f"{label}: Rec recorded the loopback", False, "no new MIDI file")
        return res
    ppq, recorded = mpe_smf.read(os.path.join(d, "interchange", mpe_engine.NAME, "midifiles", new[-1]))
    cmp = mpe_diff.compare(written, BAR, ppq, recorded)
    mit.check(f"{label}: Rec recording matches file 1:1 (mpe_diff)", cmp["ok"],
              f"{cmp['written']} written, {cmp['recorded']} recorded, offset {cmp['offset_ticks']} ticks, "
              f"tags {cmp['tags']} {cmp['examples'][:3]}")
    res["record_ok"] = cmp["ok"]
    res["recorded_events"] = cmp["recorded"]
    return res


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=4991)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    scratch = os.path.abspath(a.scratch)
    if os.path.exists(scratch):
        shutil.rmtree(scratch)
    os.makedirs(scratch, exist_ok=True)

    mpe_engine.NAME = "Demo"
    home = os.path.join(scratch, "home")
    log = os.path.join(scratch, "engine.log")
    eng = mit.Engine(a.engine, a.port, home, log, extra=["--midi", "8 in, 8 out, Loopback"])

    try:
        base = os.path.join(scratch, "base", mpe_engine.NAME)
        os.makedirs(os.path.dirname(base), exist_ok=True)
        eng.start(["--new", "--rate", "48000", base, mpe_engine.NAME])
        try:
            eng.call("tracks_add", {"type": "midi", "name": "Src", "count": 1})
            eng.call("tracks_add", {"type": "midi", "name": "Rec", "count": 1})
            eng.call("tracks_add", {"type": "audio", "name": "Target", "count": 1})
            eng.call("session_save")
        finally:
            eng.stop()

        mid_path = os.path.join(scratch, "mpe16.mid")
        written = mpe_smf.write(mid_path, SPEC_MPE16)
        r_on = run_scenario(eng, base, scratch, mid_path, written, "surface_on", with_surface=True)
        r_off = run_scenario(eng, base, scratch, mid_path, written, "surface_off", with_surface=False)
        mit.check(
            "surface_on and surface_off give the same MPE result",
            r_on.get("monitor_ok") and r_off.get("monitor_ok")
            and r_on.get("record_ok") and r_off.get("record_ok")
            and r_on.get("recorded_events") == r_off.get("recorded_events"),
            f"on={r_on.get('recorded_events')} off={r_off.get('recorded_events')}",
        )
    finally:
        if not a.keep:
            shutil.rmtree(scratch, ignore_errors=True)

    failed = sum(1 for r in mit.results if not r["ok"])
    print(f"\n# {len(mit.results) - failed}/{len(mit.results)} passed, {failed} failed", flush=True)
    return failed


if __name__ == "__main__":
    sys.exit(main())
