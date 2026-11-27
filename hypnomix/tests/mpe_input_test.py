#!/usr/bin/env python3
"""MIDI input and the per-note monitor (MPE plan steps B1 and B2): ports, flags, track connections, the input tap.

  mpe_input_test.py [--engine hypnomix/engine/engine-dev] [--port 4947] --scratch DIR [--keep] [--json OUT]
                    [--coremidi [--coremidi-port 4949]]

Dummy part (always; no audio device, no MIDI device): the engine runs on the Dummy backend with
--midi "8 in, 8 out, Loopback", so what a track sends to system:midi_playback_dummy_N comes back one cycle later
on system:midi_capture_dummy_N. It checks midi_ports_list, midi_port_set_flags (and that the flags reach the
user's port_metadata file and survive a restart), how a new MIDI track auto-connects under those flags,
midi_track_connect_input / midi_track_disconnect_input, the strict argument checks, and then plays MPE files from
the loopback harness out of track Src into the loopback while track Rec, connected to the loopback's other end,
records with the monitor attached: the monitor's per-channel readback and its event ring are compared with the
file, and the recording with the file (hypnomix/tests/mpe/mpe_diff.py).

CoreMIDI part (--coremidi; macOS): a small C helper (hypnomix/tests/mpe/coremidi_vsource.c, built with clang
into DIR) makes a virtual CoreMIDI source; the engine runs on CoreAudio (the default output, no input device,
nothing audible: the tracks have no instrument) and must list the source, record it on a track and show it in
the monitor. The helper sends each note's initial bend, CC 74 and pressure and its note-on with one timestamp, as
a controller does, in two ways (one packet per message; all in one packet). This settles whether the engine's
same-timestamp sort puts a note-on ahead of its own initial values on live input (plan step B4(c)).
The virtual source is visible to every app on this Mac while the test runs (a few seconds per mode).

Exit status: number of failed checks. DIR is made fresh and removed at the end unless --keep.
See hypnomix/MPE.md.
"""
import argparse, glob, json, os, re, shutil, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
import mpe_smf, mpe_diff, mpe_engine  # noqa: E402

PPQ = mpe_smf.PPQ
BAR = 4 * PPQ
LOOP_OUT, LOOP_IN = "system:midi_playback_dummy_2", "system:midi_capture_dummy_2"
VSRC_NAME = "HypnoMix MPE Test Source"

results = []


def check(name, ok, detail=""):
    results.append({"check": name, "ok": bool(ok), "detail": detail})
    print(("PASS " if ok else "FAIL ") + name + (": " + detail if detail else ""), flush=True)
    return ok


class Engine(mpe_engine.Engine):
    """mpe_engine.Engine with a choice of backend and extra options."""

    def __init__(self, exe, port, home, log, backend="None (Dummy)", extra=()):
        super().__init__(exe, port, home, log)
        self.backend, self.extra = backend, list(extra)

    def start(self, args, timeout=120):
        """As mpe_engine.Engine.start, with this engine's backend and extra options."""
        import socket
        for i in range(60):
            sk = socket.socket()
            sk.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            try:
                sk.bind(("127.0.0.1", self.port))
                break
            except OSError:
                if i == 59:
                    raise mpe_engine.EngineError("port %d is in use" % self.port)
                time.sleep(0.5)
            finally:
                sk.close()
        os.makedirs(self.home, exist_ok=True)
        env = dict(os.environ, HOME=self.home, XDG_CONFIG_HOME=os.path.join(self.home, ".config"))
        cmd = [self.exe, "--backend", self.backend, "--port", str(self.port), "--no-websockets",
               "--parent-pid", str(os.getpid())] + self.extra + list(args)
        with open(self.log, "a") as f:
            f.write("\n--- start " + " ".join(cmd) + "\n")
        self.proc = subprocess.Popen(cmd, stdout=open(self.log, "a"), stderr=subprocess.STDOUT, env=env)
        t0 = time.time()
        while time.time() - t0 < timeout:
            txt = open(self.log).read().split("--- start")[-1]
            if "HYPNOMIX-ENGINE READY" in txt:
                return
            if "HYPNOMIX-ENGINE ERROR" in txt or self.proc.poll() is not None:
                self.stop()
                raise mpe_engine.EngineError("engine did not start: " + txt[-600:])
            time.sleep(0.2)
        self.stop()
        raise mpe_engine.EngineError("engine did not get ready in %d s" % timeout)

    def call_raw(self, name, args=None, timeout=60):
        """The JSON-RPC answer as is (for error checks)."""
        import urllib.request
        self.n += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.n, "method": "tools/call",
                           "params": {"name": name, "arguments": args or {}}}).encode()
        req = urllib.request.Request(f"http://127.0.0.1:{self.port}/mcp", data=body,
                                     headers={"Content-Type": "application/json"})
        return json.loads(urllib.request.urlopen(req, timeout=timeout).read())


def note(ch, key, on, off, bend=0.0, steps=0, every=90, bend_step=0.05):
    n = {"ch": ch, "key": key, "vel": 90 + ch, "on": on, "off": off, "bend": bend, "slide": 40 + ch, "pressure": 0}
    if steps:
        pts = [on + k * every for k in range(1, steps + 1) if on + k * every < off]
        n["bend_curve"] = [(t, bend + k * bend_step) for k, t in enumerate(pts, 1)]
        n["pressure_curve"] = [(t, min(127, 2 * k)) for k, t in enumerate(pts, 1)]
        n["slide_curve"] = [(t, min(127, 40 + ch + k)) for k, t in enumerate(pts, 1)]
    return n


CHORD = [(2, 60, -1.0), (3, 64, 0.5), (4, 67, 0.0), (5, 72, 0.25)]
SPEC_CHORD = {"zone": "lower", "members": 15, "setup_tick": None, "end": 2 * BAR,
              "notes": [note(c, k, PPQ // 2, 2 * PPQ, b, steps=10) for c, k, b in CHORD]}
SPEC_DENSE = {"zone": "lower", "members": 15, "setup_tick": None, "end": 3 * BAR,
              "notes": [note(c, 48 + 2 * c, PPQ // 2 + 20 * c, PPQ // 2 + 20 * c + 2 * PPQ, 0.0, steps=48,
                             every=80, bend_step=0.02) for c in range(1, 17)]}
# live input (CoreMIDI): the setup burst first, then the chord with its curves, then a second chord reusing
# members 2 and 3 (channel rotation as a controller does it)
SPEC_LIVE = {"zone": "lower", "members": 15, "setup_tick": 0, "end": 3 * BAR,
             "notes": [note(c, k, PPQ // 2, 2 * PPQ, b, steps=10) for c, k, b in CHORD]
             + [note(2, 62, 3 * PPQ, 4 * PPQ, 0.5, steps=6), note(3, 65, 3 * PPQ, 4 * PPQ, -0.5, steps=6)]}


# ---------------------------------------------------------------- expectations from a file

def expected_state(ev):
    """Per channel (1..16): counts and final values a monitor should show after the events EV [(tick, bytes)]."""
    st = {}
    for _, m in ev:
        ch = (m[0] & 0x0F) + 1
        s = st.setdefault(ch, {"noteOn": 0, "noteOff": 0, "bend": 0, "pressure": 0, "slide": 0, "otherCc": 0,
                               "events": 0, "lastBend": 8192, "lastPressure": None, "lastSlide": None, "active": set()})
        s["events"] += 1
        k = mpe_smf.kind(m)
        if k == "on":
            s["noteOn"] += 1
            s["active"].add(m[1])
        elif k == "off":
            s["noteOff"] += 1
            s["active"].discard(m[1])
        elif k == "bend":
            s["bend"] += 1
            s["lastBend"] = mpe_smf.value(m)
        elif k == "pressure":
            s["pressure"] += 1
            s["lastPressure"] = m[1]
        elif k == "cc74":
            s["slide"] += 1
            s["lastSlide"] = m[2]
        elif k.startswith("cc"):
            s["otherCc"] += 1
    return st


def engine_resolves(ring):
    """The engine's own all-notes-off and sustain-off (CC 123, CC 64 0) that a transport start or locate can send on
    every channel (the files never hold them): {channel: count}, and the ring without them."""
    n, rest = {}, []
    for r in ring:
        if r.get("type") == "cc" and (r["cc"] == 123 or (r["cc"] == 64 and r["value"] == 0)):
            n[r["ch"]] = n.get(r["ch"], 0) + 1
        else:
            rest.append(r)
    return n, rest


def compare_monitor(mon, ev, label, resolves=None):
    """Compare a monitor readback with the events written; returns a list of differences (empty: identical).
    RESOLVES: {channel: count} of the engine's own CC 123 / CC 64 events, added to what the file implies."""
    exp = expected_state(ev)
    for ch, k in (resolves or {}).items():
        e = exp.setdefault(ch, {"noteOn": 0, "noteOff": 0, "bend": 0, "pressure": 0, "slide": 0, "otherCc": 0,
                                "events": 0, "lastBend": 8192, "lastPressure": None, "lastSlide": None, "active": set()})
        e["otherCc"] += k
        e["events"] += k
    got = {c["ch"]: c for c in mon["channels"]}
    diffs = []
    for ch in sorted(set(exp) | set(got)):
        e, g = exp.get(ch), got.get(ch)
        if not e or not g:
            diffs.append("ch%d: %s" % (ch, "not seen by the monitor" if e else "seen but not in the file"))
            continue
        for k in ("noteOn", "noteOff", "bend", "pressure", "slide", "otherCc", "events"):
            if g["counts"][k] != e[k]:
                diffs.append("ch%d %s: monitor %d, file %d" % (ch, k, g["counts"][k], e[k]))
        if g["bend"]["raw"] != e["lastBend"]:
            diffs.append("ch%d last bend: monitor %d, file %d" % (ch, g["bend"]["raw"], e["lastBend"]))
        if g["pressure"] != e["lastPressure"]:
            diffs.append("ch%d last pressure: monitor %s, file %s" % (ch, g["pressure"], e["lastPressure"]))
        if g["slide"] != e["lastSlide"]:
            diffs.append("ch%d last slide: monitor %s, file %s" % (ch, g["slide"], e["lastSlide"]))
        if sorted(n["key"] for n in g["activeNotes"]) != sorted(e["active"]):
            diffs.append("ch%d active notes: monitor %s, file %s" % (ch, [n["key"] for n in g["activeNotes"]],
                                                                      sorted(e["active"])))
    return diffs


def ring_sequences(recent):
    """Per (channel, kind): the list of values in the monitor's event ring, in arrival order."""
    seq = {}
    for r in recent:
        if "ch" not in r:
            continue
        t = r["type"]
        k = {"note_on": "on", "note_off": "off", "bend": "bend", "pressure": "pressure"}.get(t)
        if t == "cc":
            k = "cc%d" % r["cc"]
        if not k:
            continue
        v = (r["key"], r["vel"]) if t == "note_on" else r["key"] if t == "note_off" else r["value"]
        seq.setdefault((r["ch"], k), []).append(v)
    return seq


def file_sequences(ev):
    seq = {}
    for _, m in ev:
        seq.setdefault(((m[0] & 0x0F) + 1, mpe_smf.kind(m)), []).append(mpe_smf.value(m))
    return seq


def order_at_note_ons(recent):
    """For each note-on in the ring: the kinds that arrived at its own sample time on its channel, before and after
    it. Returns (n note-ons, n with initial values all before, n with some after, examples)."""
    by = {}
    for i, r in enumerate(recent):
        if "ch" in r:
            by.setdefault((r["ch"], r["time"]), []).append(r)
    n = before_ok = late = 0
    ex = []
    for (ch, t), rs in sorted(by.items(), key=lambda kv: kv[0][1]):
        kinds = [("on" if r["type"] == "note_on" else "cc74" if r["type"] == "cc" and r.get("cc") == 74
                  else r["type"]) for r in rs]
        if "on" not in kinds:
            continue
        n += 1
        i = kinds.index("on")
        after = [k for k in kinds[i + 1:] if k in ("bend", "pressure", "cc74")]
        if after:
            late += 1
            if len(ex) < 4:
                ex.append("ch%d @%d: %s" % (ch, t, " ".join(kinds)))
        elif any(k in ("bend", "pressure", "cc74") for k in kinds[:i]):
            before_ok += 1
    return n, before_ok, late, ex


def file_order_at_note_ons(ev):
    """The same, from a MIDI file's events [(tick, bytes)]."""
    by = {}
    for t, m in ev:
        by.setdefault(((m[0] & 0x0F) + 1, t), []).append(mpe_smf.kind(m))
    n = late = 0
    ex = []
    for (ch, t), kinds in sorted(by.items(), key=lambda kv: kv[0][1]):
        if "on" not in kinds:
            continue
        n += 1
        i = kinds.index("on")
        if any(k in ("bend", "pressure", "cc74") for k in kinds[i + 1:]):
            late += 1
            if len(ex) < 4:
                ex.append("ch%d @%d: %s" % (ch, t, " ".join(kinds)))
    return n, late, ex


def port_meta_file(home):
    hits = glob.glob(os.path.join(home, "**", "port_metadata"), recursive=True)
    return hits[0] if hits else None


# ---------------------------------------------------------------- Dummy loopback

def ports_by_name(eng, direction="input"):
    return {p["name"]: p for p in eng.call("midi_ports_list", {"direction": direction})["ports"]}


def is_error(r, code=None):
    if "error" in r:
        return code is None or r["error"].get("code") == code
    return bool(r.get("result", {}).get("isError"))


def dummy_part(a, scratch):
    home = os.path.join(scratch, "home")
    log = os.path.join(scratch, "engine.log")
    eng = Engine(a.engine, a.port, home, log, extra=["--midi", "8 in, 8 out, Loopback"])

    # a bad --midi option fails with the list of options (exit status 2)
    env = dict(os.environ, HOME=home, XDG_CONFIG_HOME=os.path.join(home, ".config"))
    os.makedirs(home, exist_ok=True)
    p = subprocess.run([a.engine, "--backend", "None (Dummy)", "--midi", "Nope", "--port", str(a.port),
                        "--no-websockets", "-n", os.path.join(scratch, "bad"), "Bad"],
                       capture_output=True, text=True, env=env, timeout=120)
    check("--midi with an unknown option is refused", p.returncode == 2 and "8 in, 8 out, Loopback" in p.stdout,
          "exit %d: %s" % (p.returncode, p.stdout.strip()[:200]))

    base = os.path.join(scratch, "base", mpe_engine.NAME)
    os.makedirs(os.path.dirname(base), exist_ok=True)
    eng.start(["--new", "--rate", "48000", base, mpe_engine.NAME])
    try:
        ins = ports_by_name(eng, "input")
        outs = ports_by_name(eng, "output")
        want_in = ["system:midi_capture_dummy_%d" % i for i in range(1, 9)]
        want_out = ["system:midi_playback_dummy_%d" % i for i in range(1, 9)]
        check("midi_ports_list: the loopback's 8 input ports", all(w in ins for w in want_in), ", ".join(sorted(ins)))
        check("midi_ports_list: its 8 output ports", all(w in outs for w in want_out), ", ".join(sorted(outs)))
        p1 = ins.get(want_in[0], {})
        check("a port carries direction, physical and flags", p1.get("direction") == "input" and p1.get("physical") is True
              and set(p1.get("flags", {})) == {"music", "control", "selection", "virtual", "mpe"}, json.dumps(p1)[:300])
        allp = eng.call("midi_ports_list", {"direction": "all"})["ports"]
        check("direction all = input + output", len(allp) == len(ins) + len(outs), "%d" % len(allp))

        # flags: capture 1 is a control port, capture 2 an MPE music controller
        r = eng.call("midi_port_set_flags", {"port": want_in[0], "control": True})
        check("set control on capture_dummy_1", r["port"]["flags"]["control"] and not r["port"]["flags"]["music"]
              and r["changed"] and not r["previous"]["control"], json.dumps(r)[:300])
        r = eng.call("midi_port_set_flags", {"port": LOOP_IN, "music": True, "mpe": True})
        check("set music + mpe on capture_dummy_2", r["port"]["flags"]["music"] and r["port"]["flags"]["mpe"]
              and not r["port"]["flags"]["control"], json.dumps(r["port"]["flags"]))
        r2 = eng.call("midi_port_set_flags", {"port": LOOP_IN, "music": True, "mpe": True})
        check("setting the same flags again changes nothing", r2["changed"] is False)
        # errors (strict schemas, no throw)
        bad = [("midi_port_set_flags", {"port": LOOP_IN}, "no flag given"),
               ("midi_port_set_flags", {"port": LOOP_IN, "music": True, "control": True}, "music and control"),
               ("midi_port_set_flags", {"port": "no such port", "mpe": True}, "unknown port"),
               ("midi_port_set_flags", {"port": LOOP_IN, "mpe": "yes"}, "not a boolean"),
               ("midi_port_set_flags", {"port": LOOP_IN, "mpe": True, "colour": 1}, "unknown argument"),
               ("midi_ports_list", {"direction": "sideways"}, "bad direction"),
               ("midi_track_connect_input", {"track_id": "1x", "port": LOOP_IN}, "bad track id"),
               ("midi_track_connect_input", {"track_id": "99999999", "port": LOOP_IN}, "no such track"),
               ("midi_monitor_get", {"track_id": "99999999"}, "monitor: no such track"),
               ("midi_monitor_get", {"track_id": "1", "max_events": 5000}, "monitor: max_events too big"),
               ("midi_monitor_stop", {"everything": True}, "stop: unknown argument")]
        for name, args, what in bad:
            r = eng.call_raw(name, args)
            check("refused: %s (%s)" % (name, what), is_error(r), json.dumps(r)[:200])

        # a new MIDI track auto-connects (input-auto-connect: physical) only to music or unflagged ports
        eng.call("tracks_add", {"type": "midi", "name": "Auto", "count": 1})
        ids = mpe_engine.tracks(eng)
        ins = ports_by_name(eng, "input")
        auto_on = [n for n, p in ins.items() if any(t["name"] == "Auto" for t in p["tracks"])]
        check("a new MIDI track does not auto-connect to the control port", want_in[0] not in auto_on,
              "Auto's input is connected to %s" % (auto_on or "nothing"))
        print("  info: the new track Auto auto-connected to %s" % (auto_on or "nothing"))
        eng.call("tracks_add", {"type": "midi", "name": "Src", "count": 1})
        eng.call("tracks_add", {"type": "midi", "name": "Rec", "count": 1})
        ids = mpe_engine.tracks(eng)
        # the master bus has no MIDI input
        mst = [t for t in eng.call("tracks_list").get("tracks", []) if t.get("name") == "Master"]
        if mst:
            r = eng.call_raw("midi_track_connect_input", {"track_id": mst[0]["id"], "port": LOOP_IN})
            check("refused: a bus with no MIDI input", is_error(r), json.dumps(r)[:200])
        eng.call("session_save")
    finally:
        eng.stop()

    meta = port_meta_file(home)
    txt = open(meta).read() if meta else ""
    check("flags are saved in the user's port_metadata file", meta and "MidiPortMPE" in txt and "MidiPortControl" in txt,
          (meta or "no port_metadata file") + ": " + re.sub(r"\s+", " ", txt)[:300])

    out = {}
    for sc_name, spec in (("chord", SPEC_CHORD), ("dense16", SPEC_DENSE)):
        d = os.path.join(scratch, sc_name, mpe_engine.NAME)
        mid = os.path.join(scratch, sc_name + ".mid")
        written = mpe_smf.write(mid, spec)
        snap = mpe_engine.prepare(base, d, mid, spec["end"], BAR, discrete=True)
        # Src plays into the loopback instead of straight into Rec
        x = open(snap).read()
        # nothing else may send into the loopback (a track's output there would come back into Rec)
        x = x.replace('<Connection other="%s"/>' % LOOP_OUT, "")
        x, k = re.subn(r'(<Port name="Src/midi_out 1" type="midi" direction="Output">)<Connection other="Rec/midi_in 1"/>',
                       r'\1<Connection other="%s"/>' % LOOP_OUT, x)
        if k != 1:
            check("%s: Src's output re-pointed at the loopback" % sc_name, False)
            continue
        open(snap, "w").write(x)
        out[sc_name] = dummy_play(eng, d, snap, spec, written, sc_name)
    return out


def dummy_play(eng, d, snap, spec, written, label):
    before = mpe_engine.midifiles(d)
    eng.start([snap])
    res = {}
    try:
        ins = ports_by_name(eng, "input")
        p2 = ins.get(LOOP_IN, {})
        check("%s: flags survive a restart" % label, p2.get("flags", {}).get("mpe") and p2.get("flags", {}).get("music"),
              json.dumps(p2.get("flags")))
        ids = mpe_engine.tracks(eng)
        rec = ids["Rec"]
        r = eng.call("midi_track_connect_input", {"track_id": rec, "port": LOOP_IN, "exclusive": True})
        check("%s: Rec's input connected to the loopback, exclusively" % label, r["connections"] == [LOOP_IN],
              "previous %s, now %s" % (r["previous"], r["connections"]))
        r2 = eng.call("midi_track_connect_input", {"track_id": rec, "port": LOOP_IN})
        check("%s: connecting again changes nothing" % label, r2["changed"] is False)
        ins = ports_by_name(eng, "input")
        check("%s: midi_ports_list shows Rec on the port" % label,
              any(t["trackId"] == rec for t in ins[LOOP_IN]["tracks"]), json.dumps(ins[LOOP_IN]["tracks"]))
        m0 = eng.call("midi_monitor_get", {"track_id": rec})
        check("%s: the first monitor call attaches the tap" % label, m0["attachedNow"] and m0["events"] == 0,
              "attachedNow %s, events %s" % (m0["attachedNow"], m0["events"]))
        eng.call("track_set_rec_enable", {"id": rec, "value": True})
        eng.call("transport_locate_sample", {"sample": 0})
        eng.call("transport_set_record_enable", {"enabled": True})
        time.sleep(0.5)
        eng.call("transport_play")
        secs = (BAR + spec["end"]) / PPQ * 0.5 + 0.5
        t0 = time.time()
        polls, since, ring = 0, 0, []
        while time.time() - t0 < secs:     # read the ring as the page would (20 a second), with since
            m = eng.call("midi_monitor_get", {"track_id": rec, "since": since, "max_events": 4096})
            ring += m["recent"]
            since = m["nextSince"]
            polls += 1
            time.sleep(0.05)
        # the state before the stop (a stop sends all-notes-off and re-centres bend on every channel)
        mon = eng.call("midi_monitor_get", {"track_id": rec, "since": since, "max_events": 4096})
        ring += mon["recent"]
        eng.call("transport_stop")
        eng.call("transport_set_record_enable", {"enabled": False})
        time.sleep(0.5)
        after_stop = eng.call("midi_monitor_get", {"track_id": rec, "max_events": 0})
        eng.call("session_save")

        resolves, ring = engine_resolves(ring)
        res["engine_resolve_events"] = sum(resolves.values())
        if resolves:
            print("  info: %s: the engine sent its own CC 123 / CC 64 0 on %d channel(s) (%d events) while the "
                  "monitor ran (transport start or locate); left out of the comparison" % (label, len(resolves),
                                                                                       sum(resolves.values())))
        diffs = compare_monitor(mon, written, label, resolves)
        check("%s: monitor per-channel readback = the file (counts, last bend/pressure/slide, active notes)" % label,
              not diffs, "; ".join(diffs[:6]) or "%d events on %d channels" % (mon["events"], len(mon["channels"])))
        seq_ring, seq_file = ring_sequences(ring), file_sequences(written)
        bad = [k for k in set(seq_file) | set(seq_ring) if seq_ring.get(k) != seq_file.get(k)]
        check("%s: monitor event ring (%d polls with since) = the file, value by value per channel and kind"
              % (label, polls), not bad and len(ring) == len(written),
              "%d events read, %d written; differing: %s" % (len(ring), len(written), sorted(bad)[:6]))
        idx = [r["index"] for r in ring]
        check("%s: ring indexes are increasing, none missed" % label, mon["missed"] == 0 and idx == sorted(idx)
              and len(idx) + res["engine_resolve_events"] == mon["events"],
              "first %s last %s" % (idx[:1], idx[-1:]))
        n, ok_before, late, ex = order_at_note_ons(ring)
        fl = mon["flags"]
        res.update({"monitor_events": mon["events"], "note_ons": n, "initial_values_before": ok_before,
                    "initial_values_after": late, "late_examples": ex, "flags": fl,
                    "after_stop_events": after_stop["events"] - mon["events"], "polls": polls})
        print("  info: %s through the Dummy loopback: %d note-ons; initial values all before the note-on in %d, "
              "some after it in %d %s; monitor flags %s" % (label, n, ok_before, late, ex, json.dumps(fl)))
        check("%s: the flag expressionAfterNoteOn agrees with the ring" % label,
              (fl["expressionAfterNoteOn"] > 0) == (late > 0), json.dumps(fl))
        # B4(c): the backends' same-timestamp sort puts a channel's bend and pressure ahead of its note-on
        check("%s: every note-on arrives after its own initial bend, pressure and CC 74 (B4(c))" % label,
              n > 0 and late == 0 and fl["expressionAfterNoteOn"] == 0,
              "%d of %d note-ons with values after; e.g. %s" % (late, n, ex[:2]))
        check("%s: no channel reuse, no stale bend (the file has neither)" % label,
              fl["channelReuse"] == 0 and fl["staleBendAtNoteOn"] == 0, json.dumps(fl))
        check("%s: the stop's reset reached the monitor after the readback" % label,
              after_stop["events"] > mon["events"], "%d more events" % (after_stop["events"] - mon["events"]))
        g = {c["ch"]: c for c in mon["channels"]}
        c2 = g.get(2, {})
        check("%s: bend semitones use the default member range 48" % label,
              c2.get("bend", {}).get("range") == 48.0 and c2.get("bend", {}).get("rangeSource") == "default",
              json.dumps(c2.get("bend")))

        # disconnect: from one port, then from everything; monitor stop
        r = eng.call("midi_track_disconnect_input", {"track_id": rec, "port": LOOP_IN})
        check("%s: disconnect from the port" % label, r["connections"] == [] and r["previous"] == [LOOP_IN],
              json.dumps(r)[:200])
        eng.call("midi_track_connect_input", {"track_id": rec, "port": "system:midi_capture_dummy_3"})
        eng.call("midi_track_connect_input", {"track_id": rec, "port": "system:midi_capture_dummy_4"})
        r = eng.call("midi_track_disconnect_input", {"track_id": rec})
        check("%s: disconnect from everything" % label, r["connections"] == [] and len(r["previous"]) == 2,
              json.dumps(r)[:200])
        r = eng.call("midi_track_connect_input", {"track_id": rec, "port": LOOP_IN})   # as recorded, for the save
        st = eng.call("midi_monitor_stop", {"track_id": rec})
        check("%s: monitor stops" % label, st["stopped"] == 1)
        m2 = eng.call("midi_monitor_get", {"track_id": rec})
        check("%s: a later call attaches a fresh tap" % label, m2["attachedNow"] and m2["events"] == 0)
        eng.call("midi_monitor_stop")
        eng.call("session_save")
    finally:
        eng.stop()
    # the recording against the file
    after = mpe_engine.midifiles(d)
    new = [f for f in after if f not in before and f != "mpe-input.mid"]
    new.sort(key=lambda f: after[f])
    if not new:
        check("%s: Rec recorded the loopback" % label, False, "no new MIDI file")
        return res
    ppq, recorded = mpe_smf.read(os.path.join(d, "interchange", mpe_engine.NAME, "midifiles", new[-1]))
    cmp = mpe_diff.compare(written, BAR, ppq, recorded)
    res["record"] = {k: cmp[k] for k in ("ok", "tags", "offset_ticks", "written", "recorded", "missing", "extra",
                                          "order_inversions")}
    check("%s: Rec recorded the loopback 1:1 (mpe_diff)" % label, cmp["ok"],
          "%d written, %d recorded, offset %s ticks, tags %s %s" % (cmp["written"], cmp["recorded"], cmp["offset_ticks"],
                                                                   cmp["tags"], cmp["examples"][:3]))
    n, late, ex = file_order_at_note_ons(recorded)
    res["record_order"] = {"note_ons": n, "with_values_after": late, "examples": ex}
    return res


# ---------------------------------------------------------------- CoreMIDI

def coreaudio_rate():
    """The default output device's current rate, so the engine does not change it."""
    try:
        t = subprocess.run(["system_profiler", "SPAudioDataType"], capture_output=True, text=True, timeout=60).stdout
        blocks = re.split(r"\n\s*\n", t)
        for i, b in enumerate(blocks):
            if "Default Output Device: Yes" in b:
                m = re.search(r"Current SampleRate:\s*(\d+)", b)
                if m:
                    return int(m.group(1))
    except Exception:
        pass
    return 48000


def groups_for(ev):
    """Event groups for the helper: one line per tick, '<ns> <hex> <hex> ...' (120 BPM)."""
    by = {}
    for t, m in ev:
        by.setdefault(t, []).append(m)
    lines = []
    for t in sorted(by):
        ns = int(round(t * 0.5e9 / PPQ))
        lines.append("%d %s" % (ns, " ".join(b.hex(" ").upper() for b in by[t])))
    return "\n".join(lines) + "\n"


def coremidi_part(a, scratch):
    busy = subprocess.run(["pgrep", "-l", "^(Live|REAPER|Logic Pro X?|Bitwig Studio|MainStage.*|GarageBand)$"],
                          capture_output=True, text=True).stdout.strip()
    if busy:
        print("  info: other music apps are running (the test source is visible to them): " + busy.replace("\n", "; "))
    exe = os.path.join(scratch, "coremidi_vsource")
    b = subprocess.run(["clang", "-O2", "-Wall", "-o", exe, os.path.join(HERE, "mpe", "coremidi_vsource.c"),
                        "-framework", "CoreMIDI", "-framework", "CoreFoundation"], capture_output=True, text=True)
    if not check("CoreMIDI helper builds", b.returncode == 0, b.stderr[-300:]):
        return {}
    ev = mpe_smf.events(SPEC_LIVE)
    evf = os.path.join(scratch, "live-events.txt")
    open(evf, "w").write(groups_for(ev))
    rate = coreaudio_rate()
    home = os.path.join(scratch, "home-ca")
    log = os.path.join(scratch, "engine-ca.log")
    out = {"rate": rate}
    for mode in ("packets", "packed"):
        sess = os.path.join(scratch, "ca-" + mode, "Live")
        os.makedirs(os.path.dirname(sess), exist_ok=True)
        helper = subprocess.Popen([exe, VSRC_NAME, evf, mode], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        try:
            if helper.stdout.readline().strip() != "READY":
                check("%s: virtual source created" % mode, False)
                continue
            eng = Engine(a.engine, a.coremidi_port, home, log, backend="CoreAudio")
            eng.start(["--new", "--rate", str(rate), sess, "Live"])
            try:
                ins = ports_by_name(eng, "input")
                mine = [n for n, p in ins.items() if VSRC_NAME in (p["prettyName"] + "|" + p["hardwareName"] + "|" + n)]
                if not check("%s: the engine lists the virtual CoreMIDI source" % mode, len(mine) == 1,
                             "; ".join("%s (%s)" % (n, p["prettyName"]) for n, p in ins.items())):
                    continue
                port = mine[0]
                out.setdefault("port", {"name": port, "prettyName": ins[port]["prettyName"],
                                        "hardwareName": ins[port]["hardwareName"], "physical": ins[port]["physical"]})
                eng.call("midi_port_set_flags", {"port": port, "music": True, "mpe": True})
                eng.call("tracks_add", {"type": "midi", "name": "Rec", "count": 1})
                rec = mpe_engine.tracks(eng)["Rec"]
                auto = ports_by_name(eng, "input")[port]["tracks"]
                out.setdefault("auto_connected", bool(auto))
                r = eng.call("midi_track_connect_input", {"track_id": rec, "port": ins[port]["prettyName"] or port,
                                                          "exclusive": True})
                check("%s: Rec's input connected to the source (by its pretty name)" % mode, r["connections"] == [port],
                      json.dumps(r["connections"]))
                eng.call("midi_monitor_get", {"track_id": rec})
                eng.call("track_set_rec_enable", {"id": rec, "value": True})
                eng.call("transport_locate_sample", {"sample": 0})
                eng.call("transport_set_record_enable", {"enabled": True})
                time.sleep(0.5)
                eng.call("transport_play")
                for _ in range(50):     # rolling and recording before the controller plays
                    tr = eng.call("transport_get_state")
                    if json.dumps(tr).find('"rolling": true') >= 0 or tr.get("rolling") or tr.get("isRolling"):
                        break
                    time.sleep(0.1)
                time.sleep(1.0)
                state_go = eng.call("transport_get_state")
                helper.stdin.write("GO\n")
                helper.stdin.flush()
                sent = helper.stdout.readline().strip()
                time.sleep(0.5)
                mon = eng.call("midi_monitor_get", {"track_id": rec, "max_events": 4096})
                eng.call("transport_stop")
                eng.call("transport_set_record_enable", {"enabled": False})
                time.sleep(1.0)
                eng.call("session_save")
                check("%s: helper sent the events" % mode, sent.startswith("SENT"), sent)
                diffs = compare_monitor(mon, ev, mode)
                check("%s: monitor readback = the file (counts, last values, active notes)" % mode, not diffs,
                      "; ".join(diffs[:6]))
                sr, sf = ring_sequences(mon["recent"]), file_sequences(ev)
                bad = [k for k in set(sf) | set(sr) if sr.get(k) != sf.get(k)]
                check("%s: every event arrived, value by value per channel and kind" % mode, not bad,
                      "%d of %d; differing %s" % (len(mon["recent"]), len(ev), sorted(bad)[:6]))
                n, ok_before, late, ex = order_at_note_ons(mon["recent"])
                rows = []
                for c in mon["channels"]:
                    if c["counts"]["noteOn"]:
                        rows.append("ch%d %s" % (c["ch"], c["flags"]))
                # the setup burst: monitor's view of the zone and RPN 0 (all sent at one timestamp, in spec order)
                g = {c["ch"]: c for c in mon["channels"]}
                zone = mon["zone"]
                r0 = {ch: (g[ch]["lastRpn"] or {}).get("name") for ch in g}
                ranges = {ch: (g[ch]["bend"]["range"], g[ch]["bend"]["rangeSource"]) for ch in g}
                setup_ok = zone["lower"] and zone["lower"]["members"] == 15 and all(
                    v == (48.0, "rpn0") for ch, v in ranges.items() if ch != 1) and ranges.get(1) == (2.0, "rpn0")
                check("%s: the monitor saw the configuration message (lower zone, 15 members) and RPN 0 on every "
                      "channel" % mode, setup_ok, "zone %s; ranges %s" % (zone, ranges))
                # the recording
                mf = os.path.join(sess, "interchange", "Live", "midifiles")
                files = sorted(glob.glob(os.path.join(mf, "*.mid")), key=os.path.getmtime)
                rec_order = None
                if check("%s: Rec recorded the source" % mode, bool(files)):
                    ppq, recorded = mpe_smf.read(files[-1])
                    rs = file_sequences(recorded)
                    badr = [k for k in set(sf) | set(rs) if rs.get(k) != sf.get(k)]
                    # known (A1 "collapsed"): the global channel's configuration message and its RPN 0 share
                    # CC 100, 101 and 6 at one tick, and the recorded model keeps one value per tick
                    known = [(1, "cc100"), (1, "cc101"), (1, "cc6")]
                    check("%s: the recording holds every event but the global channel's collapsed setup (known, "
                          "B3/B4)" % mode, [k for k in badr if k not in known] == [] and len(recorded) >= len(ev) - 3,
                          "%d of %d events; differing %s" % (len(recorded), len(ev), sorted(badr)[:8]))
                    rn, rlate, rex = file_order_at_note_ons(recorded)
                    rec_order = {"note_ons": rn, "with_values_after": rlate, "examples": rex,
                                 "events": len(recorded), "differing": sorted(badr)[:8]}
                    if len(recorded) < len(ev) - 3:
                        print("  info: %s transport when the source started: %s" % (mode, json.dumps(state_go)[:300]))
                    print("  info: %s recording: %d events (file %d), sequences differing %s" %
                          (mode, len(recorded), len(ev), sorted(badr)[:8]))
                out[mode] = {"note_ons": n, "initial_values_all_before": ok_before, "some_after_note_on": late,
                             "examples": ex, "flags": mon["flags"], "per_channel": rows, "events": mon["events"],
                             "written": len(ev), "recording": rec_order}
                print("  info: %s (CoreMIDI live input): %d note-ons; initial values all before the note-on in %d, "
                      "some after it in %d; e.g. %s" % (mode, n, ok_before, late, ex[:2]))
                check("%s: every note-on arrives after its own initial bend, pressure and CC 74 on live CoreMIDI "
                      "input (B4(c))" % mode, n > 0 and late == 0 and mon["flags"]["expressionAfterNoteOn"] == 0,
                      "%d of %d note-ons with values after; e.g. %s" % (late, n, ex[:2]))
            finally:
                eng.stop()
        finally:
            try:
                helper.stdin.write("quit\n")
                helper.stdin.flush()
            except Exception:
                pass
            try:
                helper.wait(10)
            except subprocess.TimeoutExpired:
                helper.kill()
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=4947)
    ap.add_argument("--coremidi", action="store_true", help="also the CoreMIDI virtual-source test (macOS)")
    ap.add_argument("--coremidi-port", type=int, default=4949)
    ap.add_argument("--skip-dummy", action="store_true", help="only the CoreMIDI part")
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--json")
    a = ap.parse_args()
    scratch = os.path.abspath(a.scratch)
    if os.path.exists(scratch):
        shutil.rmtree(scratch)
    os.makedirs(scratch)
    report = {}
    try:
        try:
            if not a.skip_dummy:
                report["dummy"] = dummy_part(a, scratch)
        except Exception as e:
            check("dummy part ran", False, repr(e))
        if a.coremidi:
            try:
                report["coremidi"] = coremidi_part(a, scratch)
            except Exception as e:
                check("CoreMIDI part ran", False, repr(e))
    finally:
        report["checks"] = results
        if a.json:
            with open(a.json, "w") as f:
                json.dump(report, f, indent=1, default=str)
        if not a.keep:
            shutil.rmtree(scratch, ignore_errors=True)
    fails = sum(1 for r in results if not r["ok"])
    print("# %d checks, %d failed" % (len(results), fails))
    return fails


if __name__ == "__main__":
    sys.exit(main())
