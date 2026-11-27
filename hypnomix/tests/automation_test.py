#!/usr/bin/env python3
"""Automation over MCP (LIVE_GAPS #13): automation_list / get / write / clear / set_state, on the Dummy backend.

  automation_test.py [--engine hypnomix/engine/engine-dev] [--port 4971] --scratch DIR [--keep]

A new session "Demo" with one track playing a steady 1 kHz tone (made here), a group with its bus, and a plain
bus fed by a send. Checks, each printed:

  list       automation_list names the fader, trim, pan, mute, the send and every ACE Amplifier parameter, with
             states and point counts; the group bus says it is a bus, its group's member tracks and its feeders
  write      a fader move written as S-curves: the points read back, the in-between points follow the cosine
             shape, the reply gives the steepest move (about pi/2 times the average); state play
  refuse     a move steeper than 7 dB/s (linear or as an S-curve) and a jump are refused with the segment named and
             nothing changed; force writes it and says so; pan, mute, out-of-range and bad arguments are checked
  undo       one write is one undo step: session_undo restores the points and the state, session_redo again
  range      replace-range with guards: points outside the range are untouched, the line keeps its old value at
             the range edges; automation_clear of a range is one undo step; set_state is not an undo step
  plays      while the transport rolls, the track's meter follows the fader automation (meters_get), and a bounce
             of the track matches the written gain curve within 0.5 dB
  plugin     automation of the ACE Amplifier's gain parameter plays back (bounce), the fader left alone
  persist    save, stop, reopen: the points, states and the plug-in automation are still there
  feeders    external sends: three tracks each key an ACE Compressor's sidechain on a bus that nothing else feeds
             (not feeders); then, in the saved session, two of those sends are wired to the bus's own input (one
             switched off): after reopening, those two tracks are feeders (via send), the one still keying the
             sidechain is not
Exit status: number of failed checks.
"""
import argparse, json, math, os, shutil, signal, subprocess, sys, time, urllib.request
from pathlib import Path

import numpy as np
import soundfile as sf

TOP = Path(__file__).resolve().parents[2]
ok = fail = 0


def check(name, cond, detail=""):
    global ok, fail
    if cond:
        ok += 1
        print(f"ok   - {name}", flush=True)
    else:
        fail += 1
        print(f"FAIL - {name} {str(detail)[:700]}", flush=True)
    return cond


class MCP:
    def __init__(self, port):
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.n = 0

    def raw(self, name, args=None, timeout=120):
        self.n += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.n, "method": "tools/call",
                           "params": {"name": name, "arguments": args or {}}}).encode()
        req = urllib.request.Request(self.url, body, {"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return json.loads(r.read())

    def call(self, name, args=None, timeout=120):
        res = self.raw(name, args, timeout)
        if "error" in res:
            raise RuntimeError(f"{name}: {res['error'].get('message')}")
        r = res["result"]
        if r.get("isError"):
            raise RuntimeError(f"{name}: {r.get('content')}")
        return r.get("structuredContent", r)

    def error(self, name, args=None):
        res = self.raw(name, args)
        if "error" in res:
            return res["error"].get("message", "error")
        return json.dumps(res["result"].get("content")) if res["result"].get("isError") else ""


def start(engine, args, port, log):
    eng = subprocess.Popen([engine, "--backend", "None (Dummy)", "--port", str(port), "--no-websockets",
                            "--parent-pid", str(os.getpid())] + args,
                           stdout=subprocess.PIPE, stderr=open(log, "a"), text=True)
    t0 = time.time()
    while time.time() - t0 < 180:
        line = eng.stdout.readline()
        if not line:
            break
        if line.startswith("HYPNOMIX-ENGINE READY"):
            return eng
        if line.startswith("HYPNOMIX-ENGINE ERROR"):
            print(line.strip())
            break
    eng.kill()
    return None


def stop(eng):
    if eng and eng.poll() is None:
        eng.send_signal(signal.SIGTERM)
        try:
            eng.wait(60)
        except subprocess.TimeoutExpired:
            eng.kill()


def write_tone(path, sr, secs, freq, dbfs):
    t = np.arange(int(sr * secs)) / sr
    sf.write(str(path), (10 ** (dbfs / 20) * np.sin(2 * np.pi * freq * t)).astype(np.float32), sr, subtype="PCM_24")


def rms_db(x):
    v = float(np.sqrt(np.mean(np.square(x)))) if len(x) else 0.0
    return 20 * math.log10(v) if v > 0 else -200.0


def bounce(m, tid, path, sr, secs):
    b = m.call("track_bounce", {"track_id": tid, "path": str(path), "start_samples": 0, "end_samples": int(secs * sr),
                                "bit_depth": 32, "wait_ms": 120000}, timeout=180)
    if b.get("state") != "done":
        raise RuntimeError("bounce: " + json.dumps(b)[:300])
    x, _ = sf.read(str(path), always_2d=True)
    return x[:, 0]


def level_at(x, sr, t, win=0.02):
    a = max(0, int((t - win / 2) * sr))
    return rms_db(x[a:a + int(win * sr)])


def pts(r):
    return [(p["time"], p["value"]) for p in r["pointList"]]


def near(a, b, tol):
    return a is not None and b is not None and abs(a - b) <= tol


def s_value(v0, v1, f):
    return v0 + (v1 - v0) * (1 - math.cos(math.pi * f)) / 2


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--port", type=int, default=4971)
    ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    scr = Path(a.scratch).expanduser().resolve()
    if scr.exists():
        shutil.rmtree(scr)
    scr.mkdir(parents=True)
    sess = scr / "Demo"
    log = scr / "engine.log"
    sr = 48000
    tone = scr / "tone.wav"
    write_tone(tone, sr, 20, 1000, -12.0)

    eng = start(a.engine, ["--new", "--rate", str(sr), str(sess), "Demo"], a.port, log)
    if not check("engine READY on a new session", eng is not None):
        return 1
    m = MCP(a.port)
    try:
        sr = int(m.call("session_get_info").get("sampleRate") or sr)
        m.call("session_import_audio", {"paths": [str(tone)], "names": ["Demo"]}, timeout=300)
        tl = m.call("tracks_list", {"includeHidden": True}).get("tracks", [])
        tid = next(str(t["id"]) for t in tl if t["name"] == "Demo")

        # baseline: the track's level with no automation
        base = bounce(m, tid, scr / "base.wav", sr, 3)
        b0 = level_at(base, sr, 1.5, 1.0)
        print(f"     baseline level {b0:.2f} dB RMS")

        # an ACE Amplifier, a group with its bus, a plain bus fed by a send
        av = m.call("plugin_list_available", {"search": "ACE Amplifier"}).get("plugins", [])
        uri = next((p.get("id") or p.get("pluginId") for p in av if "Amplifier" in str(p.get("name"))), None)
        check("ACE Amplifier is available", uri is not None, json.dumps(av)[:300])
        m.call("plugin_add_by_plugin_id", {"id": tid, "pluginId": uri})
        m.call("buses_add", {"type": "audio", "name": "Aux", "count": 1})
        tl = m.call("tracks_list", {"includeHidden": True}).get("tracks", [])
        aux = next(str(t["id"]) for t in tl if t["name"] == "Aux")
        m.call("track_add_send", {"id": tid, "targetId": aux, "db": -10.0})
        g = m.call("group_create", {"name": "Grp", "track_ids": [tid]})["group"]
        gbus = g["busId"]

        # ---------------------------------------------------------------- list
        L = m.call("automation_list", {"track_id": tid})
        kinds = {c["kind"] for c in L["controls"]}
        byc = {c["control"]: c for c in L["controls"]}
        check("automation_list: fader, trim, pan, mute, send and plug-in parameters",
              {"gain", "trim", "pan_azimuth", "mute", "send", "plugin"} <= kinds, sorted(kinds))
        check("automation_list: all manual, no points", all(c["state"] == "manual" and c["points"] == 0 for c in L["controls"]),
              [(c["control"], c["state"], c["points"]) for c in L["controls"]][:8])
        check("automation_list: the fader is in dB with a +6 dB top", byc["gain"]["unit"] == "dB" and near(byc["gain"]["max"], 6.0, 0.05)
              and byc["gain"]["interpolation"] == "fader", byc["gain"])
        send = next((c for c in L["controls"] if c["kind"] == "send"), None)
        check("automation_list: the send names its target and is at -10 dB", send and send.get("targetName") == "Aux"
              and near(send.get("current"), -10.0, 0.05), send)
        amp = [c for c in L["controls"] if c["kind"] == "plugin"]
        ampg = next((c for c in amp if "gain" in c.get("parameterName", "").lower()), None)
        check("automation_list: the ACE Amplifier's gain parameter (processor id, plug-in and parameter index)",
              ampg is not None and ampg["control"] == f"plugin:{ampg['processorId']}:{ampg['parameterIndex']}"
              and ampg["pluginIndex"] == 0, amp)
        check("automation_list: the track is not a bus and is a member of Grp", L["isBus"] is False
              and (L.get("memberOf") or {}).get("name") == "Grp" and (L["memberOf"] or {}).get("busId") == gbus, L.get("memberOf"))
        LB = m.call("automation_list", {"track_id": gbus})
        check("automation_list on the group bus: isBus, its group's members, fed by the track",
              LB["isBus"] is True and LB.get("busOfGroup") and [x["trackId"] for x in LB["busOfGroup"]["members"]] == [tid]
              and any(f["trackId"] == tid and f["via"] == "output" for f in LB["feeders"]), {k: LB.get(k) for k in ("isBus", "busOfGroup", "feeders")})
        LA = m.call("automation_list", {"track_id": aux})
        check("automation_list on Aux: a bus fed by the track's send, no group", LA["isBus"] and LA["busOfGroup"] is None
              and any(f["trackId"] == tid and f["via"] == "send" for f in LA["feeders"]), LA.get("feeders"))
        only = m.call("automation_list", {"track_id": tid, "only_automated": True})
        check("only_automated: nothing yet", only["controls"] == [], only["controls"])

        # ---------------------------------------------------------------- write (S-curves)
        P = [[0, 0.0], [2, 0.0], [7, -20.0], [9, -20.0], [14, 0.0]]
        w = m.call("automation_write", {"track_id": tid, "control": "gain", "points": P, "mode": "replace-all", "curve": "s_curve"})
        st = w["steepest"]
        print(f"     S-curve write: {w['written']} points, steepest {st['perSecond']} dB/s")
        check("write: one reply with state play, undoable, previous manual", w["state"] == "play" and w["undoable"] is True
              and w["previousState"] == "manual", {k: w.get(k) for k in ("state", "undoable", "previousState")})
        check("write: S-curve points in between (more than given)", w["written"] > 20 and w["given"] == 5, w["written"])
        check("write: steepest move about pi/2 x 4 dB/s (6.3), under 7", near(st["perSecond"], math.pi / 2 * 4, 0.35)
              and st["perSecond"] < 7, st)
        r = m.call("automation_get", {"track_id": tid, "control": "gain"})
        got = pts(r)
        check("get: count matches the write", r["returned"] == w["written"] and r["points"] == w["written"], (r["returned"], w["written"]))
        given_ok = all(any(near(t, gt, 1e-6) and near(v, gv, 0.01) for t, v in got) for gt, gv in P)
        check("get: every given point is there", given_ok, got[:6])
        mid = [(t, v) for t, v in got if 2 < t < 7]
        shape = max(abs(v - s_value(0, -20, (t - 2) / 5)) for t, v in mid) if mid else 99
        check("get: the in-between points follow the cosine S (within 0.05 dB)", shape < 0.05, shape)
        mono = all(mid[i][1] >= mid[i + 1][1] for i in range(len(mid) - 1))
        check("get: the fall is monotone", mono)
        r = m.call("automation_get", {"track_id": tid, "control": "gain", "start": 6.5, "end": 9.5})
        check("get: start/end limit the points", all(6.5 <= t <= 9.5 for t, _ in pts(r)) and r["returned"] >= 2, pts(r))

        # ---------------------------------------------------------------- refuse
        n_before = m.call("automation_get", {"track_id": tid, "control": "gain"})["points"]
        e = m.error("automation_write", {"track_id": tid, "control": "gain", "points": [[15, 0], [15.5, -12]]})
        check("refuse: 0 to -12 dB in 0.5 s (24 dB/s) is refused, naming the segment", "Refused" in e and "15.000 s" in e
              and "dB/s" in e and "force" in e, e)
        e = m.error("automation_write", {"track_id": tid, "control": "gain", "points": [[15, 0], [18, -20]], "curve": "s_curve"})
        check("refuse: 20 dB over 3 s as an S-curve (10.5 dB/s at its middle) is refused", "Refused" in e, e)
        e = m.error("automation_write", {"track_id": tid, "control": "gain", "points": [[15, 0], [15, -6]]})
        check("refuse: a jump (two values at one time) is refused", "jumps" in e, e)
        e = m.error("automation_write", {"track_id": tid, "control": "trim", "points": [[0, 0], [1, 8]]})
        check("refuse: a trim move of 8 dB/s is refused too", "Refused" in e, e)
        e = m.error("automation_write", {"track_id": tid, "control": "trim", "points": [[0, 0], [10, None]], "force": True})
        check("refuse: silence on the trim (its bottom is -20 dB), even with force", "no silence" in e, e)
        check("refuse: nothing changed", m.call("automation_get", {"track_id": tid, "control": "gain"})["points"] == n_before)
        f = m.call("automation_write", {"track_id": tid, "control": "gain", "points": [[15, 0], [15.5, -12]], "force": True})
        check("force: written, and the reply says forced with the steepest move", f["forced"] is True
              and f["steepest"]["perSecond"] > 20, {k: f.get(k) for k in ("forced", "steepest")})
        u = m.call("session_undo")
        check("force undone", m.call("automation_get", {"track_id": tid, "control": "gain"})["points"] == n_before, u)
        e = m.error("automation_write", {"track_id": tid, "control": "gain", "points": [[0, 9.0]]})
        check("refuse: above the fader's +6 dB top", "above" in e, e)
        e = m.error("automation_write", {"track_id": tid, "control": "pan_azimuth", "points": [[0, 1.5]]})
        check("refuse: pan 1.5", "pan" in e, e)
        e = m.error("automation_write", {"track_id": tid, "control": "mute", "points": [[0, 0], [1, 1]], "curve": "s_curve"})
        check("refuse: s_curve on mute (a switch)", "switch" in e, e)
        e = m.error("automation_write", {"track_id": tid, "control": "mute", "points": [[0, 0.5]]})
        check("refuse: mute 0.5", "0 or 1" in e, e)
        e = m.error("automation_write", {"track_id": tid, "control": "send:1", "points": [[0, 0]]})
        check("refuse: an unknown send", "No such control" in e, e)
        e = m.error("automation_write", {"track_id": tid, "control": "gain", "points": [[0, 0]], "mode": "overwrite"})
        check("refuse: an unknown mode", "mode" in e, e)
        e = m.error("automation_write", {"track_id": tid, "control": "gain", "points": [[0, 0]], "loud": True})
        check("refuse: an unknown argument", "Unknown argument" in e, e)
        e = m.error("automation_get", {"track_id": "999999999", "control": "gain"})
        check("refuse: an unknown track", "not found" in e, e)
        e = m.error("automation_write", {"track_id": tid, "control": "gain", "points": [[3, -1]], "start": 4, "end": 5})
        check("refuse: a point outside start .. end", "outside" in e, e)

        # pan and mute write and read back
        pw = m.call("automation_write", {"track_id": tid, "control": "pan", "points": [[0, -1], [4, 1]], "state": "manual"})
        pg = pts(m.call("automation_get", {"track_id": tid, "control": "pan_azimuth"}))
        check("pan: -1 .. 1 read back as written, state manual (kept out of playback)",
              len(pg) == 2 and near(pg[0][1], -1, 1e-6) and near(pg[1][1], 1, 1e-6) and pw["state"] == "manual", pg)
        mw = m.call("automation_write", {"track_id": tid, "control": "mute", "points": [[0, 0], [3, 1]], "state": "manual"})
        mg = pts(m.call("automation_get", {"track_id": tid, "control": "mute"}))
        check("mute: 0 then 1 read back", [v for _, v in mg] == [0, 1], mg)
        sw = m.call("automation_write", {"track_id": tid, "control": send["control"], "points": [[0, -10], [4, -20]], "state": "manual"})
        sg = pts(m.call("automation_get", {"track_id": tid, "control": send["control"]}))
        check("send level: dB read back", len(sg) == 2 and near(sg[1][1], -20, 0.01), sg)

        # ---------------------------------------------------------------- undo
        before_g = pts(m.call("automation_get", {"track_id": tid, "control": "gain"}))
        m.call("automation_write", {"track_id": tid, "control": "trim", "points": [[0, 0], [4, -3]], "state": "play"})
        check("trim written (play)", m.call("automation_get", {"track_id": tid, "control": "trim"})["state"] == "play")
        m.call("session_undo")
        tr = m.call("automation_get", {"track_id": tid, "control": "trim"})
        check("undo: the trim's points and state are back (none, manual)", tr["points"] == 0 and tr["state"] == "manual",
              (tr["points"], tr["state"]))
        m.call("session_redo")
        tr = m.call("automation_get", {"track_id": tid, "control": "trim"})
        check("redo: the trim's two points and play again", tr["points"] == 2 and tr["state"] == "play", (tr["points"], tr["state"]))
        m.call("session_undo")
        check("the fader is untouched by the trim's undo", pts(m.call("automation_get", {"track_id": tid, "control": "gain"})) == before_g)

        # ---------------------------------------------------------------- range
        w2 = m.call("automation_write", {"track_id": tid, "control": "gain", "points": [[0.8, -2], [1.2, -2]], "start": 0.4, "end": 1.6})
        after = pts(m.call("automation_get", {"track_id": tid, "control": "gain"}))
        outside_b = [p for p in before_g if p[0] < 0.4 or p[0] > 1.6]
        outside_a = [p for p in after if p[0] < 0.4 or p[0] > 1.6]
        check("range: points outside 0.4 .. 1.6 s untouched", outside_a == outside_b, (outside_b[:3], outside_a[:3]))
        inside = [p for p in after if 0.4 <= p[0] <= 1.6]
        check("range: guards keep the old 0 dB at 0.4 and 1.6 s around the dip", w2["guards"] == 2 and inside[0] == (0.4, 0.0)
              and inside[-1] == (1.6, 0.0) and near(inside[1][1], -2, 0.01), inside)
        c = m.call("automation_clear", {"track_id": tid, "control": "gain", "start": 0.3, "end": 1.7})
        aft = pts(m.call("automation_get", {"track_id": tid, "control": "gain"}))
        check("clear a range: its points gone, one undo step", c["removed"] == 4 and c["undoable"] and not any(0.3 <= t <= 1.7 for t, _ in aft), c)
        m.call("session_undo")
        check("clear undone: the dip is back", pts(m.call("automation_get", {"track_id": tid, "control": "gain"})) == after)
        m.call("session_undo")
        check("write undone: the S-curve fader line as it was", pts(m.call("automation_get", {"track_id": tid, "control": "gain"})) == before_g)
        s = m.call("automation_set_state", {"track_id": tid, "control": "gain", "state": "manual"})
        check("set_state: previous play, not an undo step", s["previous"] == "play" and s["undoable"] is False and s["state"] == "manual", s)
        s = m.call("automation_set_state", {"track_id": tid, "control": "gain", "state": "play"})
        check("set_state back to play", s["state"] == "play" and s["previous"] == "manual")

        # ---------------------------------------------------------------- plays
        m.call("transport_locate_sample", {"sample": 0})
        m.call("meters_get", {"route_ids": [tid], "ensure_rms": True})
        m.call("transport_play")
        readings = []
        t0 = time.time()
        while time.time() - t0 < 10.5:
            mt = m.call("meters_get", {"route_ids": [tid]})
            rt = next((x for x in mt.get("routes", []) if str(x.get("id")) == tid), None)
            pk = [c.get("peakDb") for c in (rt or {}).get("channels", []) if c.get("peakDb") is not None]
            if rt and mt.get("sample") is not None:
                readings.append((mt["sample"] / sr, None, max(pk) if pk else None))
            time.sleep(0.1)
        m.call("transport_stop")
        early = [p for t, _, p in readings if 0.4 < t < 1.6 and p is not None]
        low = [p for t, _, p in readings if 7.4 < t < 8.8 and p is not None]
        print(f"     meters while playing: early {np.median(early) if early else None}, low {np.median(low) if low else None}")
        check("plays: the meter while rolling drops about 20 dB where the fader automation is at -20",
              early and low and near(float(np.median(early)) - float(np.median(low)), 20.0, 2.0), (early[:4], low[:4]))
        x = bounce(m, tid, scr / "auto.wav", sr, 14)
        errs = []
        for t, want in ((1.0, 0.0), (4.5, -10.0), (2 + 5 * 0.25, s_value(0, -20, 0.25)), (8.0, -20.0), (11.5, -10.0), (13.5, s_value(-20, 0, 0.9))):
            errs.append((t, round(level_at(x, sr, t) - b0 - want, 2)))
        print(f"     bounce against the written curve (s, dB off): {errs}")
        check("plays: the bounce follows the written curve within 0.5 dB", all(abs(d) <= 0.5 for _, d in errs), errs)

        # ---------------------------------------------------------------- plugin
        m.call("automation_set_state", {"track_id": tid, "control": "gain", "state": "manual"})
        m.call("track_set_fader_db", {"id": tid, "db": 0.0})
        pc = ampg["control"]
        pw = m.call("automation_write", {"track_id": tid, "control": pc, "points": [[0, 0], [3, 0], [4, -12], [10, -12]]})
        check("plugin: the amplifier's gain automation written (play), no gain slope check on a plug-in", pw["state"] == "play"
              and pw["written"] == 4, pw)
        x = bounce(m, tid, scr / "plug.wav", sr, 10)
        d1, d7 = level_at(x, sr, 1.5, 0.5) - b0, level_at(x, sr, 7.0, 0.5) - b0
        check("plugin: the bounce plays 0 dB then -12 dB", near(d1, 0, 0.3) and near(d7, -12, 0.3), (round(d1, 2), round(d7, 2)))
        m.call("automation_set_state", {"track_id": tid, "control": "gain", "state": "play"})

        # ---------------------------------------------------------------- persist
        snap_g = pts(m.call("automation_get", {"track_id": tid, "control": "gain"}))
        snap_p = pts(m.call("automation_get", {"track_id": tid, "control": pc}))
        m.call("session_save")
        stop(eng)
        eng = start(a.engine, [str(sess), "Demo"], a.port, log)
        if not check("reopen: engine READY", eng is not None):
            return fail
        g2 = m.call("automation_get", {"track_id": tid, "control": "gain"})
        check("persist: the fader points and play state are kept", g2["state"] == "play" and
              all(near(a_[0], b_[0], 1e-5) and near(a_[1], b_[1], 0.002) for a_, b_ in zip(pts(g2), snap_g)) and len(pts(g2)) == len(snap_g),
              (len(pts(g2)), len(snap_g)))
        L2 = m.call("automation_list", {"track_id": tid, "only_automated": True})
        pc2 = next((c for c in L2["controls"] if c["kind"] == "plugin" and c["points"] == 4), None)
        check("persist: the plug-in parameter automation is kept (same control id)", pc2 is not None and pc2["control"] == pc
              and pts(m.call("automation_get", {"track_id": tid, "control": pc})) == snap_p, L2["controls"])
        kinds2 = {c["kind"] for c in L2["controls"]}
        check("persist: pan, mute and send automation kept", {"gain", "pan_azimuth", "mute", "send", "plugin"} <= kinds2, sorted(kinds2))

        # ---------------------------------------------------------------- feeders: external sends
        for n in ("Gtr", "Pad", "Keys"):
            m.call("tracks_add", {"type": "audio", "name": n, "count": 1})
        m.call("buses_add", {"type": "audio", "name": "SendBus", "count": 1})
        tl = m.call("tracks_list", {"includeHidden": True}).get("tracks", [])
        ids = {t["name"]: str(t["id"]) for t in tl}
        sbus = ids["SendBus"]
        avc = json.dumps(m.call("plugin_list_available"))
        curi = "lv2:urn:ardour:a-comp#stereo" if "urn:ardour:a-comp#stereo" in avc else "lv2:urn:ardour:a-comp"
        for n in ("Gtr", "Pad", "Keys"):
            m.call("plugin_add_by_plugin_id", {"id": sbus, "pluginId": curi})
            pix = max(p_["index"] for p_ in m.call("track_get_info", {"id": sbus}).get("plugins", []))
            m.call("plugin_set_sidechain", {"track_id": sbus, "plugin_index": pix, "source_track_id": ids[n]})
            if n == "Keys":
                keys_pix = pix
        LS = m.call("automation_list", {"track_id": sbus})
        check("feeders: sends wired only to the bus's plug-in sidechain inputs are not feeders",
              LS["isBus"] and LS["feeders"] == [], LS.get("feeders"))
        m.call("session_save")
        stop(eng)

        # in the saved session: Gtr's and Pad's sends wired to the bus's input instead, Pad's switched off
        import xml.etree.ElementTree as ET
        sfile = sess / "Demo.ardour"
        tree = ET.parse(sfile)
        routes = {x.get("name"): x for x in tree.iter("Route")}
        bus_in = [pt_.get("name") for io in routes["SendBus"].findall("IO") if io.get("direction") == "Input"
                  for pt_ in io.findall("Port")]
        rewired = []
        for n, on in (("Gtr", "1"), ("Pad", "0")):
            for pr in routes[n].findall("Processor"):
                if pr.get("type") != "send":
                    continue
                pr.set("active", on)
                pr.set("selfdestruct", "0")
                for io in pr.findall("IO"):
                    if io.get("direction") != "Output":
                        continue
                    for k, port in enumerate(io.findall("Port")):
                        for c in list(port.findall("Connection")):
                            port.remove(c)
                        ET.SubElement(port, "Connection", {"other": bus_in[k % len(bus_in)]})
                        rewired.append(n)
        tree.write(sfile, encoding="UTF-8", xml_declaration=True)
        check("feeders: Gtr's and Pad's sends rewired to the bus's input in the session file",
              bool(bus_in) and {"Gtr", "Pad"} <= set(rewired), (bus_in, rewired))

        eng = start(a.engine, [str(sess), "Demo"], a.port, log)
        if not check("feeders: reopen READY", eng is not None):
            return fail
        sends = {n: m.call("track_get_info", {"id": ids[n]}).get("sends", []) for n in ("Gtr", "Pad")}
        check("feeders: Gtr's send is on, Pad's is switched off",
              [x["active"] for x in sends["Gtr"]] == [True] and [x["active"] for x in sends["Pad"]] == [False], sends)
        LS = m.call("automation_list", {"track_id": sbus})
        via = {f["name"]: f["via"] for f in LS["feeders"]}
        check("feeders: external sends wired to the bus's input count (via send), a switched-off one too",
              via.get("Gtr") == "send" and via.get("Pad") == "send", LS.get("feeders"))
        ksc = m.call("plugin_get_sidechain", {"track_id": sbus, "plugin_index": keys_pix})["sidechains"][0]
        check("feeders: Keys still keys the sidechain and is not a feeder",
              [x_["trackId"] for x_ in ksc["sources"]] == [ids["Keys"]] and "Keys" not in via, (ksc.get("sources"), via))
        check("feeders: nothing else feeds the bus", set(via) == {"Gtr", "Pad"}, via)
    except Exception as e:  # noqa: BLE001
        check("no exception", False, repr(e))
    finally:
        stop(eng)
        if not a.keep and fail == 0:
            shutil.rmtree(scr, ignore_errors=True)
    print(f"# {ok} ok, {fail} failed")
    return fail


if __name__ == "__main__":
    sys.exit(main())
