#!/usr/bin/env python3
"""Takes and comping: end-to-end test on the Demo vocal stem through hypnomix-engine + MCP.

  takes_test.py [--engine hypnomix/engine/engine-dev] [--port 4931] [--session DIR] [--copy SESSION_DIR]
                [--stem Vocals.wav] [--record]

Without --copy: a new 44.1 kHz session (Dummy backend). With --copy: that session folder (e.g. the e2e Demo
session with all four stems) is copied to --session and opened; its other tracks are muted for the bounces.

1. A track "Comp" is made by importing the stem (its comp: the stem at -12 dB). Three takes: playlist_new
   (select) + session_import_audio to_track + playlist_select back, three times; the take regions get 0, -3 and
   -6 dB, so every bit of the bounce says which file plays it.
2. playlist_list / take_list show the comp and takes 1-3 in order; playlist_select switches and switches back.
3. comp_range: take 1 over 10-14 s, take 2 over 14-20 s (a join on a join), take 3 over 25-27.5 s with a 40 ms
   crossfade. Each is checked on the regions (the comp's pieces play the take's own file at the take's own
   alignment, edges exactly at start - xfade/2 and end + xfade/2) and on a bounce of the track: the take's gain
   alone on [start + xfade/2, end - xfade/2), the old comp's outside, and a crossfade from one to the other
   centred on each join (monotonic, and halfway at the join).
4. One undo step per comp (session_undo restores the comp's regions exactly; session_redo the comp); undoing
   all three gives the original comp back.
5. Refusals: an unknown take, a range shorter than the crossfade, the comp given as the take, missing ranges.
6. Empty takes (playlist_new, never filled) on Comp and on a second track, and an empty plain playlist. Save,
   stop, reopen: the takes are still there with the same numbers (empty takes too), the empty plain playlist is
   not (Ardour drops other empty unused playlists), and a new take gets the next number.
7. --record: a recording pass on the Dummy backend (silent input) lands on the comp and in a new take 4.
Exit status = number of failed checks.
"""
import argparse, json, os, shutil, signal, socket, subprocess, sys, time, urllib.request

import numpy as np
import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=4931)
ap.add_argument("--session", default=os.path.expanduser("~/hypnomix-daw/test-sessions/takes/Demo"))
ap.add_argument("--copy", default=None, help="an existing session folder to copy to --session and open")
ap.add_argument("--stem", default=os.path.expanduser("~/hypnomix-daw/test-sessions/stems/Demo/Vocals.wav"))
ap.add_argument("--record", action="store_true", help="also record a pass (Dummy backend, silent input)")
ap.add_argument("--keep", action="store_true", help="keep the session and bounces")
a = ap.parse_args()

FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


# ---- engine ---------------------------------------------------------------
proc = None
logdir = os.path.dirname(os.path.abspath(a.session))


def start(new):
    global proc
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        s.bind(("127.0.0.1", a.port))
    except OSError:
        sys.exit(f"port {a.port} is in use: pick another with --port")
    finally:
        s.close()
    args = [a.engine, "--backend", "None (Dummy)", "--port", str(a.port), "--no-websockets"]
    if new:
        args += ["--new", "--rate", "44100"]
    args.append(a.session)
    out = open(os.path.join(logdir, "engine.out"), "a")
    err = open(os.path.join(logdir, "engine.err"), "a")
    proc = subprocess.Popen(args, stdout=out, stderr=err)
    t0 = time.time()
    while time.time() - t0 < 180:
        txt = open(os.path.join(logdir, "engine.out")).read()
        if "HYPNOMIX-ENGINE READY" in txt.split("HYPNOMIX-ENGINE STOPPED")[-1]:
            return
        if proc.poll() is not None:
            sys.exit("engine exited: " + txt[-500:])
        time.sleep(0.2)
    sys.exit("engine did not get ready")


def stop():
    global proc
    if proc and proc.poll() is None:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(60)
        except subprocess.TimeoutExpired:
            proc.kill()
    proc = None


N = [0]


def tool(name, args=None, timeout=600):
    N[0] += 1
    body = json.dumps({"jsonrpc": "2.0", "id": N[0], "method": "tools/call",
                       "params": {"name": name, "arguments": args or {}}}).encode()
    req = urllib.request.Request(f"http://127.0.0.1:{a.port}/mcp", data=body,
                                 headers={"Content-Type": "application/json", "Accept": "application/json, text/event-stream"})
    r = json.loads(urllib.request.urlopen(req, timeout=timeout).read())
    if "error" in r:
        return None, r["error"].get("message", str(r["error"]))
    res = r.get("result", {})
    if res.get("isError"):
        return None, json.dumps(res)[:400]
    return res.get("structuredContent", res), None


def must(name, args=None, timeout=600):
    r, e = tool(name, args, timeout)
    if e:
        stop()
        sys.exit(f"{name} {json.dumps(args)} failed: {e}")
    return r


def load(srcs):
    return np.stack([sf.read(s["path"], dtype="float32", always_2d=True)[0][:, 0] for s in srcs], 1)


def comp_regions(track):
    """the comp's regions as (position, length, start, source name, gain dB, layer, fades), sorted"""
    tl = must("take_list", {"track_id": track})
    return sorted((r["positionSamples"], r["lengthSamples"], r["startSamples"], r["sourceName"], round(r["gainDb"] or 0.0, 3), r["layer"], r["fadeInSamples"], r["fadeOutSamples"])
                  for r in tl["comp"]["regions"]), tl


# ---- the test ----------------------------------------------------------------
if os.path.exists(a.session):
    shutil.rmtree(a.session)
os.makedirs(logdir, exist_ok=True)
for f in ("engine.out", "engine.err"):
    open(os.path.join(logdir, f), "w").close()
new = a.copy is None
if not new:
    t0 = time.time()
    shutil.copytree(a.copy, a.session, ignore=shutil.ignore_patterns("export", "*.bak", "*.pending"))
    snap = os.path.join(a.session, os.path.basename(os.path.normpath(a.copy)) + ".ardour")
    want = os.path.join(a.session, os.path.basename(a.session) + ".ardour")
    if snap != want and os.path.exists(snap):
        os.rename(snap, want)
        hist = snap[:-7] + ".history"
        if os.path.exists(hist):
            os.rename(hist, want[:-7] + ".history")
    print(f"copied {a.copy} in {time.time() - t0:.1f} s")

start(new=new)
bounces = []
try:
    SR = must("session_get_info")["sampleRate"]
    others = [t for t in must("tracks_list", {"includeHidden": False}).get("tracks", []) if t.get("type") != "bus" and t["name"] != "Master"]
    imp = must("session_import_audio", {"paths": [a.stem], "names": ["Comp"]})
    track, rc = imp["imported"][0]["trackId"], imp["imported"][0]["regionId"]
    must("region_set_gain_db", {"regionId": rc, "db": -12})
    O = load(must("region_get_warp", {"region_id": rc})["playingSources"])
    L = len(O)
    print(f"session at {SR} Hz; stem {L / SR:.1f} s, track {track}, comp region {rc}")

    # 1. three takes
    gains = {1: 0.0, 2: -3.0, 3: -6.0}
    take_ids = {}
    for n in (1, 2, 3):
        p = must("playlist_new", {"track_id": track, "select": True})
        check(f"playlist_new makes take {n}", p["isTake"] and p["take"] == n and p["name"] == f"Comp.take {n}", json.dumps(p))
        take_ids[n] = p["id"]
        r = must("session_import_audio", {"paths": [a.stem], "mode": "to_track", "track_id": track, "position_samples": 0})
        must("region_set_gain_db", {"regionId": r["imported"][0]["regionId"], "db": gains[n]})
    pl = must("playlist_list", {"track_id": track})
    comp_id = next(p["id"] for p in pl["playlists"] if not p["isTake"])
    must("playlist_select", {"track_id": track, "playlist_id": comp_id})
    pl = must("playlist_list", {"track_id": track})
    check("playlist_list: the comp is active and first, then the takes",
          [(p["name"], p["active"], p["isTake"]) for p in pl["playlists"]] ==
          [("Comp", True, False), ("Comp.take 1", False, True), ("Comp.take 2", False, True), ("Comp.take 3", False, True)],
          json.dumps([(p["name"], p["active"]) for p in pl["playlists"]]))
    regs0, tl = comp_regions(track)
    check("take_list: comp + takes 1-3 in order, each one region of the stem at its gain",
          [k["take"] for k in tl["takes"]] == [1, 2, 3] and
          all(len(k["regions"]) == 1 and abs(k["regions"][0]["gainDb"] - gains[k["take"]]) < 0.01 for k in tl["takes"]) and
          len(regs0) == 1, json.dumps([(k["name"], [r["gainDb"] for r in k["regions"]]) for k in tl["takes"]]))
    take_src = {k["take"]: (k["regions"][0]["sourceName"], k["regions"][0]["positionSamples"] - k["regions"][0]["startSamples"]) for k in tl["takes"]}
    _, e = tool("playlist_select", {"track_id": track, "name": "Comp.take 2"})
    tl2 = must("take_list", {"track_id": track})
    check("playlist_select a take: the track plays it (auditioning)", e is None and tl2["auditioning"] is True and tl2["comp"] is None)
    must("playlist_select", {"track_id": track, "playlist_id": comp_id})

    # 5. refusals (before the comps, so undo counts stay simple)
    for what, args in (("an unknown take", {"take": 9, "start": 1, "end": 2}),
                       ("a range shorter than the crossfade", {"take": 1, "start_sample": 1000, "end_sample": 1100, "xfade_ms": 10}),
                       ("the comp given as the take", {"take_playlist_id": comp_id, "start": 1, "end": 2}),
                       ("no range", {"take": 1}),
                       ("both kinds of range", {"take": 1, "start": 1, "end": 2, "start_sample": 1, "end_sample": 9}),
                       ("a take as the comp", {"take": 1, "start": 1, "end": 2, "comp_playlist_id": take_ids[2]}),
                       ("an xfade over 500 ms", {"take": 1, "start": 1, "end": 4, "xfade_ms": 900})):
        r, e = tool("comp_range", dict(track_id=track, **args))
        check(f"comp_range refuses {what}", r is None and e, e)
    check("comp_range refused nothing into the comp", comp_regions(track)[0] == regs0)

    # 3. the comps
    COMPS = [(1, 10.0, 14.0, 10), (2, 14.0, 20.0, 10), (3, 25.0, 27.5, 40)]
    states = [regs0]
    for n, s, e_, xf in COMPS:
        r = must("comp_range", {"track_id": track, "take": n, "start": s, "end": e_, "xfade_ms": xf})
        x = int(round(xf * SR / 1000)) // 2 * 2
        S0, E0 = int(round(s * SR)), int(round(e_ * SR))
        check(f"take {n} {s}-{e_} s: the joins are where asked", r["xfadeSamples"] == x and
              [j["centerSample"] for j in r["joins"]] == [S0, E0] and r["joins"][0]["fromSample"] == S0 - x // 2 and
              r["joins"][1]["toSample"] == E0 + x // 2, json.dumps(r["joins"]))
        regs, _ = comp_regions(track)
        pieces = [g for g in regs if g[3] == take_src[n][0] and g[0] - g[2] == take_src[n][1] and abs(g[4] - gains[n]) < 1e-3]
        check(f"take {n}: one piece of the take's own file at its own alignment, edges at start - x/2 and end + x/2",
              len(pieces) == 1 and pieces[0][0] == S0 - x // 2 and pieces[0][0] + pieces[0][1] == E0 + x // 2, json.dumps(pieces))
        states.append(regs)
    short = [g for g in states[-1] if g[1] < 2000]
    check("no slivers: the comp has no region shorter than 2000 samples (a join on a join leaves none)", not short,
          json.dumps(short))

    # the bounce: only this track
    for t in others:
        must("track_set_mute", {"id": t["id"], "value": True})
    master = next((t for t in must("tracks_list", {"includeHidden": False})["tracks"] if t["name"] == "Master"), None)
    if master:
        for p in must("track_get_info", {"id": master["id"]}).get("plugins", []):
            if p.get("enabled"):
                must("plugin_set_enabled", {"id": master["id"], "pluginIndex": p["index"], "enabled": False})
    path = os.path.join(logdir, "takes-bounce.wav")
    bounces.append(path)
    b = must("session_export_mix", {"path": path, "start_samples": 0, "end_samples": int(30 * SR), "bit_depth": 32, "wait_ms": 300000}, 400)
    check("bounce done", b.get("state") == "done" and os.path.exists(path), json.dumps(b)[:300])
    Y = sf.read(path, dtype="float32", always_2d=True)[0]
    # alignment: once an import has run in this engine run, bounces come out 1040 samples late (PLAN.md known
    # issue, not this feature's); find the lag on the untouched start of the comp (2-8 s) and say it
    i0, i1 = int(2 * SR), int(8 * SR)
    seg = Y[i0:i1, 0]
    cor = lambda L: float(seg @ O[i0 + L:i1 + L, 0])
    lag = max(range(-2000, 2001), key=cor)          # Y[i] = O[i + lag]
    print(f"INFO bounce lag {lag} samples")
    check("the bounce offset is 0 or the known 1040 samples (PLAN.md)", lag in (0, -1040), f"lag {lag}")
    Yal = np.zeros_like(Y[:, :2])                   # Yal[i] = Y[i - lag], so Yal lines up with O
    if lag <= 0:
        Yal[:len(Y) + lag] = Y[-lag:, :2]
    else:
        Yal[lag:] = Y[:len(Y) - lag, :2]
    Ox = O[:len(Yal)]

    def fit(a0, a1):
        """least-squares gain of the bounce against the stem over [a0, a1) seconds, both channels; and the residual"""
        i0, i1 = int(a0 * SR), int(a1 * SR)
        x, y = Ox[i0:i1].ravel(), Yal[i0:i1].ravel()
        g = float(x @ y / max(1e-12, x @ x))
        return g, float(np.max(np.abs(y - g * x)))

    k, res = fit(1.0, 9.0)
    k /= 10 ** (-12 / 20)                     # the track's own pan/fader factor (the comp plays at -12 dB there)
    check("before the first comp the comp plays at -12 dB (exactly: residual tiny)", res < 1e-5, f"factor {k:.6f}, residual {res:.2e}")
    db = lambda g: 20 * np.log10(abs(g) / k) if g else -999

    def exact(a0, a1, want_db, what):
        g, res = fit(a0, a1)
        check(f"{what}: {want_db:+.0f} dB alone ({a0:.3f}-{a1:.3f} s)", abs(db(g) - want_db) < 0.01 and res < 1e-5,
              f"{db(g):+.4f} dB, residual {res:.2e}")

    exact(1.0, 10.0 - 0.006, -12, "the comp before take 1")
    exact(10.006, 14.0 - 0.006, 0, "take 1")
    exact(14.006, 20.0 - 0.006, -3, "take 2")
    exact(20.006, 25.0 - 0.021, -12, "the comp between")
    exact(25.021, 27.5 - 0.021, -6, "take 3")
    exact(27.521, 29.9, -12, "the comp after")

    def xfade(at, xf_ms, g_from, g_to, what):
        """the gain ramps from g_from to g_to across [at - x/2, at + x/2], halfway near the join"""
        h = int(round(xf_ms * SR / 1000)) // 2
        c = int(round(at * SR))
        w = max(8, h // 6)
        pts = []
        for i in range(c - h - w, c + h + w + 1, w):
            x, y = Ox[i:i + w].ravel(), Yal[i:i + w].ravel()
            if x @ x > 1e-6:
                pts.append((i + w / 2 - c, float(x @ y / (x @ x)) / k))
        ga, gb = 10 ** (g_from / 20), 10 ** (g_to / 20)
        lo, hi = min(ga, gb), max(ga, gb)
        inside = [g for t, g in pts if abs(t) < h - w]
        mid = [g for t, g in pts if abs(t) <= w]
        mono = all((b_ - a_) * np.sign(gb - ga) >= -1e-4 for (_, a_), (_, b_) in zip(pts, pts[1:]))
        check(f"{what}: a {xf_ms} ms crossfade centred on {at} s ({g_from:+.0f} -> {g_to:+.0f} dB)",
              len(pts) > 4 and mono and all(lo - 1e-3 <= g <= hi + 1e-3 for g in inside) and
              any(abs(g - (ga + gb) / 2) < 0.25 * (hi - lo) for g in mid),
              f"{len(pts)} points, monotonic {mono}, at the join {[round(g, 3) for g in mid]}")

    xfade(10.0, 10, -12, 0, "join comp -> take 1")
    xfade(14.0, 10, 0, -3, "join take 1 -> take 2")
    xfade(20.0, 10, -3, -12, "join take 2 -> comp")
    xfade(25.0, 40, -12, -6, "join comp -> take 3")
    xfade(27.5, 40, -6, -12, "join take 3 -> comp")

    # 4. undo / redo: one step each
    u = must("session_undo")
    check("undo names the step 'comp range'", str(u.get("nextRedo", "")).lower() == "comp range", json.dumps(u)[:200])
    check("one undo restores the comp exactly as before the last comp", comp_regions(track)[0] == states[2])
    must("session_redo")
    check("redo puts the comp back", comp_regions(track)[0] == states[3])
    must("session_undo", {"count": 3})
    check("undoing all three comps gives the original comp", comp_regions(track)[0] == regs0)
    must("session_redo", {"count": 3})
    check("redoing them gives the comped comp", comp_regions(track)[0] == states[3])
    _, tl = comp_regions(track)
    check("comping never changed a take", all(len(k["regions"]) == 1 and abs(k["regions"][0]["gainDb"] - gains[k["take"]]) < 0.01
                                             and k["regions"][0]["positionSamples"] == 0 for k in tl["takes"]))

    # 7. a recording pass
    if a.record:
        must("track_set_rec_enable", {"id": track, "value": True})
        must("transport_locate_sample", {"sample": int(28 * SR)})
        must("transport_set_record_enable", {"enabled": True})
        must("transport_play")
        time.sleep(2.0)
        must("transport_stop")
        time.sleep(2.0)
        must("transport_set_record_enable", {"enabled": False})
        must("track_set_rec_enable", {"id": track, "value": False})
        regs_r, tl = comp_regions(track)
        t4 = [k for k in tl["takes"] if k["take"] == 4]
        new_comp = [g for g in regs_r if g not in states[3]]
        check("a recording pass lands on the comp", len(new_comp) >= 1, json.dumps(new_comp))
        check("... and in a new take 4 at the same place", len(t4) == 1 and len(t4[0]["regions"]) == 1 and
              new_comp and t4[0]["regions"][0]["positionSamples"] == new_comp[0][0] and
              t4[0]["regions"][0]["lengthSamples"] == new_comp[0][1], json.dumps(t4)[:300])

    # 6. save, reopen. Empty takes (made and never filled) on two tracks are kept with their numbers; an empty
    # plain playlist is still dropped, as in Ardour.
    nums = lambda tl: [k["take"] for k in tl["takes"]]
    last = max(nums(must("take_list", {"track_id": track})))
    e1 = must("playlist_new", {"track_id": track})
    check(f"an empty take on Comp is take {last + 1}", e1["isTake"] and e1["take"] == last + 1 and e1["regionCount"] == 0, json.dumps(e1))
    must("tracks_add", {"type": "audio", "name": "Second"})
    track2 = next(t["id"] for t in must("tracks_list", {"includeHidden": False}).get("tracks", []) if t["name"] == "Second")
    e2 = [must("playlist_new", {"track_id": track2}) for _ in range(2)]
    check("two empty takes on Second are takes 1 and 2", [p["take"] for p in e2] == [1, 2] and all(p["regionCount"] == 0 for p in e2), json.dumps(e2))
    scratch = must("playlist_new", {"track_id": track2, "name": "Second scratch"})
    check("... and an empty plain playlist beside them", not scratch["isTake"], json.dumps(scratch))
    before = must("take_list", {"track_id": track})
    before2 = must("take_list", {"track_id": track2})
    must("session_save")
    stop()
    start(new=False)
    after = must("take_list", {"track_id": track})
    after2 = must("take_list", {"track_id": track2})
    check(f"after reopen Comp still has its empty take {last + 1}", nums(after) == nums(before) and nums(after)[-1] == last + 1 and
          not after["takes"][-1]["regions"] and after["takes"][-1]["id"] == e1["id"], json.dumps(nums(after)))
    check("after reopen Second still has its empty takes 1 and 2 (same ids)", nums(after2) == [1, 2] and
          [k["id"] for k in after2["takes"]] == [p["id"] for p in e2] and not any(k["regions"] for k in after2["takes"]),
          json.dumps(after2["takes"])[:300])
    names2 = [p["name"] for p in must("playlist_list", {"track_id": track2})["playlists"]]
    check("the empty plain playlist is not saved (Ardour's rule for other empty unused playlists)", "Second scratch" not in names2, json.dumps(names2))
    n1 = must("playlist_new", {"track_id": track})
    n2 = must("playlist_new", {"track_id": track2})
    check(f"a new take after reopen gets the next number (Comp {last + 2}, Second 3)", n1["take"] == last + 2 and n2["take"] == 3,
          json.dumps([n1["take"], n2["take"]]))
    strip = lambda tl: [(k["name"], [(r["positionSamples"], r["lengthSamples"], r["sourceName"]) for r in k["regions"]]) for k in tl["takes"]]
    check("after save and reopen the takes are all there", strip(before) == strip(after), json.dumps(strip(after))[:300])
    check("... and the comp too", [(r["positionSamples"], r["lengthSamples"]) for r in before["comp"]["regions"]] ==
          [(r["positionSamples"], r["lengthSamples"]) for r in after["comp"]["regions"]])
finally:
    stop()
    if not a.keep:
        for p in bounces:
            if os.path.exists(p):
                os.remove(p)
        shutil.rmtree(a.session, ignore_errors=True)

print(f"\n{len(PASSES)} passed, {len(FAILS)} failed")
for f in FAILS:
    print("FAIL:", f)
sys.exit(len(FAILS))
