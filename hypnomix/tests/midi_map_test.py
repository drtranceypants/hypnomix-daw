#!/usr/bin/env python3
"""Engine MIDI learn / MIDI Map test (r22-eng-midi-learn).

Drives learning with real MIDI sent through the Dummy backend's MIDI loopback
(--midi "8 in, 8 out, Loopback"): a sender MIDI track plays a discrete CC clip
out of system:midi_playback_dummy_2 which loops back into
system:midi_capture_dummy_2, where Generic MIDI listens.

Checks:
- Refusals (bad target, missing track_id, bad transport action, unknown port, clear without confirm, remove nonexistent)
- midi_map_learn_start + midi_map_learn_cancel + timeout
- Learning CC 20 to a track fader (gain), no jump when out of sync, pick-up sweep, follow & fast jump
- Learning CC 22 to a plug-in parameter and sweeping through a fast-jump step (>=10)
- Learning CC 21 to transport:stop while rolling (does not stop on learn; later CC stops)
- min/max scaling via midi_map_set
- Save and reopen session preserves gain, plug-in, and transport mappings with min/max (the restored stop mapping still stops)
- midi_map_remove and midi_map_clear on real mappings
"""
import argparse, json, os, re, shutil, sys, tempfile, time, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
import mpe_engine as me  # noqa: E402
import mpe_smf as smf_mod  # noqa: E402

PPQ = 1920
SR = 48000
BEAT = 0.5  # 120 bpm
LOOP_PORT = "system:midi_capture_dummy_2"


class LoopEngine(me.Engine):
    def start(self, args, timeout=120):
        return super().start(["--midi", "8 in, 8 out, Loopback"] + args, timeout)

    def raw(self, name, args=None, timeout=30):
        self.n += 1
        body = json.dumps({
            "jsonrpc": "2.0",
            "id": self.n,
            "method": "tools/call",
            "params": {"name": name, "arguments": args or {}},
        }).encode()
        req = urllib.request.Request(
            f"http://127.0.0.1:{self.port}/mcp",
            data=body,
            headers={"Content-Type": "application/json"},
        )
        return json.loads(urllib.request.urlopen(req, timeout=timeout).read())


def b(beats):
    return int(beats * PPQ)


def build_cc_smf(path):
    ev = []
    def cc(beat, num, val, ch=0):
        ev.append((b(beat), bytes([0xB0 | ch, num, val])))

    cc(0, 20, 5)               # learn fader on Rec
    cc(4, 20, 30)              # out of sync: must not jump
    for i, v in enumerate(range(30, 128, 8)):
        cc(8 + i * 0.1, 20, v) # sweep up across current value (picks up)
    cc(10, 20, 64)             # follow + fast jump down (126 -> 64, step 62)
    cc(12, 22, 100)            # learn plugin param
    cc(12.5, 22, 1)
    for i, v in enumerate(range(1, 128, 10)):
        cc(13 + i * 0.05, 22, v)  # fast-step sweep (step 10)
    cc(14.5, 22, 127)          # fast jump to max
    cc(16, 21, 100)            # learn transport:stop (rolling must continue)
    cc(20, 21, 64)             # dispatch: transport must stop here (a new value: a repeated one may be thinned away)
    # segment for min/max (played from beat 22)
    cc(24, 20, 127)
    cc(25, 20, 1)
    # after reopen (played from beat 27): CC 5 then fast jump to 127
    cc(28, 20, 5)
    cc(28.5, 20, 127)
    cc(28.9, 21, 100)          # restored transport:stop mapping must stop
    # after remove (played from beat 31)
    cc(32, 20, 5)
    cc(32.5, 20, 60)
    end = b(36)
    ev.sort(key=lambda e: e[0])
    with open(path, "wb") as f:
        f.write(smf_mod.smf_bytes(ev, end))
    return end


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=5141)
    ap.add_argument("--scratch", default="")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()
    exe = os.path.abspath(args.engine)

    scratch = os.path.abspath(args.scratch or tempfile.mkdtemp(prefix="hx-midi-map-"))
    os.makedirs(scratch, exist_ok=True)
    home = os.path.join(scratch, "home")
    log_path = os.path.join(scratch, "engine.log")
    base = os.path.join(scratch, "base", me.NAME)
    dest = os.path.join(scratch, "run", me.NAME)
    mid = os.path.join(scratch, "cc.mid")

    fails = 0
    def check(name, ok, detail=""):
        nonlocal fails
        if not ok:
            fails += 1
        print(("PASS " if ok else "FAIL ") + name + (f": {detail}" if detail else ""), flush=True)
        return ok

    end = build_cc_smf(mid)
    eng = LoopEngine(exe, args.port, home, log_path)
    me.make_base(eng, base)
    snap = me.prepare(base, dest, mid, end, discrete="all")
    x = open(snap).read()
    x = x.replace('<Connection other="Rec/midi_in 1"/>', '<Connection other="system:midi_playback_dummy_2"/>')
    x = re.sub(r'<Port name="Src/midi_in 1" type="midi" direction="Input"(?:/>|>.*?</Port>)',
               '<Port name="Src/midi_in 1" type="midi" direction="Input"/>', x, flags=re.S)
    open(snap, "w").write(x)

    pending = []
    def wait_beat(beat, timeout=20.0):
        """Poll until the transport has rolled to `beat` (or stopped), so a loaded machine cannot cut a segment short."""
        target = int(beat * BEAT * SR)
        t0 = time.time()
        s = {}
        while time.time() - t0 < timeout:
            s = eng.call("transport_get_state")
            if s.get("sample", 0) >= target:
                break
            if not s.get("rolling") and time.time() - t0 > 2.0:
                break
            time.sleep(0.05)
        time.sleep(0.2)  # let the looped-back MIDI reach the surface
        return s

    def play_until(beat_from, beat_to):
        eng.call("transport_locate_sample", {"sample": int(beat_from * BEAT * SR)})
        time.sleep(0.6)
        while pending:
            pending.pop(0)()
        eng.call("transport_play")
        wait_beat(beat_to)

    def fader(tid):
        return eng.call("track_get_fader", {"id": tid})

    try:
        eng.start([dest, me.NAME])
        ids = me.tracks(eng)
        rec = str(ids["Rec"])

        # 1. Refusal & basic cancel/timeout checks
        r_notrack = eng.raw("midi_map_learn_start", {"target": {"kind": "gain"}})
        check("refuse_missing_track_id", "error" in r_notrack)

        r_clear = eng.raw("midi_map_clear", {})
        check("refuse_clear_without_confirm", "error" in r_clear)

        r_rem = eng.raw("midi_map_remove", {"id": "nonexistent"})
        check("refuse_remove_nonexistent", "error" in r_rem)

        r_bad = eng.raw("midi_map_learn_start", {"target": {"kind": "bogus", "track_id": rec}})
        check("refuse_bad_target_kind", "error" in r_bad and "kind" in str(r_bad.get("error", "")).lower())

        r_bad_tr = eng.raw("midi_map_learn_start", {"target": {"kind": "transport", "action": "rewind"}})
        check("refuse_bad_transport_action", "error" in r_bad_tr)

        r_bad_port = eng.raw("midi_map_learn_start", {"target": {"kind": "gain", "track_id": rec}, "port": "nosuch:port"})
        check("refuse_unknown_port", "error" in r_bad_port and "port" in str(r_bad_port.get("error", "")).lower(), r_bad_port)

        lst0 = eng.call("midi_map_list")
        check("initial_list_empty", lst0.get("ok") and lst0.get("mappings") == [] and not lst0.get("learning"))

        st_c = eng.call("midi_map_learn_start", {"target": {"kind": "gain", "track_id": rec}})
        check("learn_start_ok", st_c.get("learning") is True)
        cn = eng.call("midi_map_learn_cancel")
        check("learn_cancel_ok", cn.get("cancelled") is True)

        eng.call("midi_map_learn_start", {"target": {"kind": "gain", "track_id": rec}, "timeout_ms": 500})
        time.sleep(0.8)
        lst_to = eng.call("midi_map_list")
        check("learn_timeout", lst_to.get("learning") is False and "timed out" in lst_to.get("lastError", "").lower(),
              lst_to.get("lastError", ""))

        # 2. Add plug-in on Rec for plug-in parameter learn
        av = eng.call("plugin_list_available", {"search": "Amp"})
        plist = av.get("plugins", av.get("items", []))
        pid = next((p.get("pluginId") or p.get("id") or p.get("uniqueId")
                    for p in plist if "Amp" in (p.get("name") or "")), None)
        check("amp_plugin_available", bool(pid), plist[:3])
        if pid:
            eng.call("plugin_add_by_plugin_id", {"id": rec, "pluginId": str(pid)})

        # 3. Real MIDI learn: fader (gain) on CC 20
        pending.append(lambda: check(
            "learn_start_gain",
            eng.call("midi_map_learn_start", {"target": {"kind": "gain", "track_id": rec}, "port": LOOP_PORT}).get("learning") is True,
        ))
        play_until(0, 2)
        eng.call("transport_stop"); time.sleep(0.3)
        lst = eng.call("midi_map_list")
        gm = [m for m in lst.get("mappings", []) if m.get("target", "").endswith(":gain")]
        check("learned_gain_cc20", bool(gm) and gm[0]["number"] == 20 and gm[0]["kind"] == "cc" and gm[0]["channel"] == 1, gm)
        check("not_learning_after_bind", lst.get("learning") is False)

        # 4. Pick-up: out-of-sync CC 30 must not jump
        f1 = fader(rec)
        play_until(2, 6)
        eng.call("transport_stop"); time.sleep(0.3)
        f2 = fader(rec)
        check("pickup_no_jump", abs(f2.get("position", 0) - f1.get("position", 0)) < 1e-4, (f1, f2))

        # 5. Sweep across current value -> picks up, then fast jump 126 -> 64
        play_until(6, 11)
        eng.call("transport_stop"); time.sleep(0.3)
        f3 = fader(rec)
        check("pickup_and_fast_jump_follow", abs(f3.get("position", 0) - 0.5) < 0.02, f3)

        # 6. Plug-in parameter learn (CC 22) + fast-step sweep to 127
        if pid:
            pending.append(lambda: check(
                "learn_start_plugin",
                eng.call("midi_map_learn_start", {"target": {"kind": "plugin", "track_id": rec, "plugin_index": 0, "param_index": 0}, "port": LOOP_PORT}).get("learning") is True,
            ))
            play_until(11.5, 15)
            eng.call("transport_stop"); time.sleep(0.3)
            desc1 = eng.call("plugin_get_description", {"id": rec, "pluginIndex": 0})
            p0 = desc1["parameters"][0]
            lst = eng.call("midi_map_list")
            pm = [m for m in lst.get("mappings", []) if ":plugin:" in m.get("target", "")]
            check("learned_plugin_cc22", bool(pm) and pm[0]["number"] == 22, pm)
            check("plugin_fast_sweep_reaches_max", p0["currentInterface"] > 0.95, p0)

        # 7. Transport learn (stop) while rolling: learn CC must NOT stop, next CC MUST stop
        eng.call("transport_locate_sample", {"sample": int(15 * BEAT * SR)}); time.sleep(0.6)
        eng.call("transport_play")
        wait_beat(15.25)  # roll-start chase has settled; the learn CC comes at beat 16
        st_tr = eng.call("midi_map_learn_start", {"target": {"kind": "transport", "action": "stop"}, "port": LOOP_PORT})
        check("learn_start_transport_stop", st_tr.get("learning") is True, st_tr)
        s1 = wait_beat(17.5)
        lst = eng.call("midi_map_list")
        tm = [m for m in lst.get("mappings", []) if m.get("target") == "transport:stop"]
        check("learned_transport_stop", bool(tm) and tm[0]["number"] == 21, tm)
        check("learn_does_not_fire_action", bool(s1.get("rolling") or s1.get("isRolling") or s1.get("state") == "playing"), s1)
        wait_beat(23.5)  # the stop CC comes at beat 20; nothing else until 24
        s2 = eng.call("transport_get_state")
        check("transport_mapping_dispatches", not (s2.get("rolling") or s2.get("isRolling")), s2)
        eng.call("transport_stop"); time.sleep(0.3)

        # 8. min/max scaling
        gid = gm[0]["id"]
        eng.call("midi_map_set", {"id": gid, "min": 0.2, "max": 0.5})
        play_until(22, 24.6)
        fb = fader(rec)
        play_until(24.6, 26)
        eng.call("transport_stop"); time.sleep(0.3)
        fc = fader(rec)
        check("minmax_scaling_applied",
              abs(fb.get("position", 0) - 0.5) < 0.02 and abs(fc.get("position", 0) - 0.2) < 0.02,
              (fb, fc))

        # 9. Save & reopen preserves gain (with min/max), plug-in, and transport mappings
        eng.call("session_save")
        eng.stop()

        eng.start([dest, me.NAME])
        lst = eng.call("midi_map_list")
        check("reopen_gain_mapping",
              any(m["target"].endswith(":gain") and abs(m["min"] - 0.2) < 1e-4 and abs(m["max"] - 0.5) < 1e-4
                  for m in lst.get("mappings", [])), lst)
        check("reopen_transport_mapping",
              any(m["target"] == "transport:stop" for m in lst.get("mappings", [])), lst)
        if pid:
            check("reopen_plugin_mapping",
                  any(":plugin:" in m["target"] for m in lst.get("mappings", [])), lst)

        # After reopen: CC 5 then fast jump to 127 -> must reach max (0.5 interface)
        play_until(27, 30.5)  # the stop CC comes at beat 28.9; nothing else until 32
        s3 = eng.call("transport_get_state")
        check("reopen_transport_mapping_dispatches", not (s3.get("rolling") or s3.get("isRolling")), s3)
        eng.call("transport_stop"); time.sleep(0.3)
        fr1 = fader(rec)
        check("reopen_fast_jump_reaches_max", abs(fr1.get("position", 0) - 0.5) < 0.02, fr1)

        # 10. Remove gain mapping -> CC 20 no longer moves fader; then clear all
        gid2 = next(m["id"] for m in lst["mappings"] if m["target"].endswith(":gain"))
        r_rm = eng.call("midi_map_remove", {"id": gid2})
        check("remove_gain", not any(m["target"].endswith(":gain") for m in r_rm.get("mappings", [])), r_rm)
        play_until(31, 33)
        eng.call("transport_stop"); time.sleep(0.3)
        fr2 = fader(rec)
        check("after_remove_no_move", abs(fr2.get("position", 0) - fr1.get("position", 0)) < 1e-4, (fr1, fr2))

        r_clr = eng.call("midi_map_clear", {"confirm": True})
        check("clear_count", r_clr.get("removed", 0) >= 1, r_clr)
        check("clear_empty", eng.call("midi_map_list").get("mappings") == [])
    finally:
        eng.stop()
        if not args.keep and not args.scratch:
            shutil.rmtree(scratch, ignore_errors=True)

    print(f"# {fails} failure(s)", flush=True)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
