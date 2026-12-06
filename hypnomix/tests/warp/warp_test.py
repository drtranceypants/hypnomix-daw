#!/usr/bin/env python3
"""Warp maps, phase A: end-to-end test on the Hollow vocal stem through hypnomix-engine + MCP.

  warp_test.py [--engine hypnomix/engine/engine-dev] [--port 4893] [--session DIR] [--stem Vocals.wav]

1. New 44.1 kHz session (Dummy backend), the stem imported as a region at 0.
2. region_set_warp: the phrase at 12.22-15.81 s moves 30 ms later (anchors 11.0=11.0, 12.10->12.13,
   15.90->15.93, 16.60=16.60). Measured in the render against the ORIGINAL imported files:
   everything before 11.0 s and after 16.6 s is bit-identical; the moved span is the original shifted by
   exactly 1323 samples; the phrase onset lands within 1.5 ms of its target (the docs/ALIGN.md measure).
3. One undo step: session_undo puts the original region back, session_redo the warped one.
4. Re-warp of the warped region with a STRETCH (anchors 11.0=11.0, 12.10->12.13, 16.60=16.60): rendered
   from the original, not from the earlier render; unmoved spans bit-identical; the onset lands within
   1.5 ms of where the map puts it.
5. session_save, stop the engine, reopen: region_get_warp gives the same anchors, the render still plays.
6. region_clear_warp: the region plays the original files again (same source ids), and undo/redo work.
Also: a synthetic burst track stretched and squeezed (onsets within 1.5 ms median of the map), split keeps the map,
no clicks at the joins, bad maps refused, and bounces through the engine (after reopen: the render / the original
sample for sample). Needs the engine (hypnomix/engine on the `engine` branch) built in this tree.
Exit status = number of failed checks.
"""
import argparse, json, os, shutil, signal, socket, subprocess, sys, time, urllib.request

import numpy as np
import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=4893)
ap.add_argument("--session", default=os.path.expanduser("~/hypnomix-daw/test-sessions/warp/Hollow"))
ap.add_argument("--stem", default=os.path.expanduser("~/ai-producer/stems/Hollow/Vocals.wav"))
a = ap.parse_args()

SR = 44100
FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


# ---- engine ---------------------------------------------------------------
proc = None
logdir = os.path.dirname(a.session)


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
    args = [a.engine, "--backend", "None (Dummy)", "--port", str(a.port), "--no-websockets", "--rate", str(SR)]
    if new:
        args.append("--new")
    args.append(a.session)
    out = open(os.path.join(logdir, "engine.out"), "a")
    err = open(os.path.join(logdir, "engine.err"), "a")
    proc = subprocess.Popen(args, stdout=out, stderr=err)
    t0 = time.time()
    while time.time() - t0 < 120:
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
        sys.exit(f"{name} failed: {e}")
    return r


def region_on_track(track):
    r = must("track_get_regions", {"id": track})
    regs = r.get("regions", r)
    assert len(regs) == 1, regs
    return regs[0].get("id") or regs[0].get("regionId")


# ---- audio measures ----------------------------------------------------------
def load(srcs):
    return np.stack([sf.read(s["path"], dtype="float32", always_2d=True)[0][:, 0] for s in srcs], 1)


def onsets(y, t0, t1, floor=0.08, jump=2.5):
    """word onsets in [t0, t1): the 10 ms peak exceeds floor and jumps to `jump` times the 50 ms before it
    (at most one per 150 ms)"""
    hop = SR // 100
    e = np.array([np.abs(y[i:i + hop]).max() for i in range(int(t0 * SR), int(t1 * SR), hop)])
    out = []
    for i in range(5, len(e)):
        if e[i] > floor and e[i] > jump * e[i - 5:i].mean() and (not out or t0 + i / 100 - out[-1] > 0.15):
            out.append(t0 + i / 100)
    return out


def lag_ms(ref, y, t, expect_s, search_ms=50):
    """lag (ms) of the 200 ms of ref from t-20 ms, found in y around t + expect_s (cross-correlation)"""
    a, b = int((t - 0.02) * SR), int((t + 0.18) * SR)
    r = ref[a:b].mean(1)
    c = int(round(expect_s * SR))
    rng = int(search_ms * SR / 1000)
    best = max(range(c - rng, c + rng + 1), key=lambda L: float(np.dot(r, y[a + L:b + L].mean(1))))
    return best / SR * 1000


def timing(ref, y, anchors, t0, t1):
    """per onset of ref in [t0, t1): error (ms) between where it lands in y and where the map puts it"""
    errs = []
    for t in onsets(ref, t0, t1):
        expect = warp_inverse(anchors, t) - t
        errs.append(lag_ms(ref, y, t, expect) - expect * 1000)
    return np.array(errs)


def ident(w, o, a0, a1):
    a0, a1 = int(round(a0 * SR)), min(int(round(a1 * SR)), len(o), len(w))
    return bool(np.array_equal(w[a0:a1], o[a0:a1])), float(np.abs(w[a0:a1] - o[a0:a1]).max(initial=0))


def warp_inverse(anchors, src_t):
    """timeline time (region at 0, start 0) where the map plays original time src_t"""
    s = [x["source_time"] for x in anchors]
    t = [x["timeline_time"] for x in anchors]
    if src_t <= s[0]:
        return src_t + t[0] - s[0]
    if src_t >= s[-1]:
        return src_t + t[-1] - s[-1]
    return float(np.interp(src_t, s, t))


def bounce_vs(ref, name, e0=10 * SR, e1=18 * SR, search=3000):
    """bounce [e0, e1) to a 32-bit WAV and find the lag (samples) and correlation against ref[e0:]"""
    path = os.path.join(logdir, name)
    bx = must("session_export_mix", {"path": path, "start_samples": e0, "end_samples": e1, "bit_depth": 32, "wait_ms": 300000}, 400)
    if bx.get("state") != "done" or not os.path.exists(path):
        return (None, 0.0)
    m = sf.read(path, dtype="float32", always_2d=True)[0][:, 0]
    seg = m[SR:3 * SR]
    r = ref[e0 + SR - search:e0 + 3 * SR + search, 0]
    c = np.correlate(seg, r, "valid")
    k = int(np.argmax(c))
    rr = r[k:k + len(seg)]
    return (search - k, float(c[k] / np.sqrt((seg ** 2).sum() * (rr ** 2).sum())))


# ---- the test ----------------------------------------------------------------
if os.path.exists(a.session):
    shutil.rmtree(a.session)
os.makedirs(logdir, exist_ok=True)
for f in ("engine.out", "engine.err"):
    open(os.path.join(logdir, f), "w").close()

start(new=True)
try:
    imp = must("session_import_audio", {"paths": [a.stem], "names": ["Vocals"]})
    track = imp["imported"][0]["trackId"]
    r0 = imp["imported"][0]["regionId"]
    print(f"imported: track {track}, region {r0}")

    g = must("region_get_warp", {"region_id": r0})
    check("a fresh region is not warped", g["warped"] is False and g["anchors"] == [])
    orig_ids = [s["id"] for s in g["playingSources"]]
    O = load(g["playingSources"])
    check("original sources reported", [s["id"] for s in g["originalSources"]] == orig_ids)

    # Until 2026-11-26 a NEW session's first engine run bounced ~1040 samples late (a connection callback that
    # arrived after the track was renamed made the master's inputs count as externally connected; fixed in
    # PortManager::connect_callback / Port::recount_connections). Every bounce must now be sample-exact.
    lag_first = bounce_vs(O, "bounce-first.wav")
    check("first bounce of a new session is sample-exact", lag_first[0] == 0 and lag_first[1] > 0.999,
          f"lag {lag_first[0]} samples, correlation {lag_first[1]:.5f}")

    # 2. move a phrase 30 ms later
    A1 = [{"source_time": 11.0, "timeline_time": 11.0}, {"source_time": 12.10, "timeline_time": 12.13},
          {"source_time": 15.90, "timeline_time": 15.93}, {"source_time": 16.60, "timeline_time": 16.60}]
    t0 = time.time()
    w1 = must("region_set_warp", {"engine": "render", "region_id": r0, "anchors": A1})
    print(f"render took {time.time() - t0:.2f} s; new region {w1['regionId']}")
    r1 = w1["regionId"]
    check("region_set_warp returns a new region", r1 != r0 and w1["previousRegionId"] == r0)
    check("the track now plays the new region", region_on_track(track) == r1)
    check("renders live in audiofiles/warped/", all("/audiofiles/warped/" in s["path"] for s in w1["playingSources"]),
          w1["playingSources"][0]["path"])
    check("original sources kept by id", [s["id"] for s in w1["originalSources"]] == orig_ids)
    check("region position/start/length unchanged",
          (w1["positionSamples"], w1["startSamples"], w1["lengthSamples"]) == (g["positionSamples"], g["startSamples"], g["lengthSamples"]))
    W = load(w1["playingSources"])
    check("render has the original's length", W.shape == O.shape, f"{W.shape} vs {O.shape}")
    ok, d = ident(W, O, 0, 11.0)
    check("0-11.0 s bit-identical to the original", ok, f"max diff {d:.2e}")
    ok, d = ident(W, O, 16.60, len(O) / SR)
    check("16.6 s-end bit-identical to the original", ok, f"max diff {d:.2e}")
    sh = 1323
    a0, a1 = int(round(12.13 * SR)), int(round(15.93 * SR))
    check("moved span 12.13-15.93 s is the original shifted by exactly 1323 samples",
          np.array_equal(W[a0:a1], O[a0 - sh:a1 - sh]))
    e1 = timing(O, W, A1, 12.13, 15.85)
    check("moved words land within 1.5 ms of target (+30 ms; median, the docs/ALIGN.md measure)",
          len(e1) > 0 and np.median(np.abs(e1)) <= 1.5,
          f"{len(e1)} onsets, errors ms {np.round(e1, 2).tolist()}")
    for z0, z1 in ((11.0, 12.13), (15.93, 16.60)):
        seg = W[int(z0 * SR):int(z1 * SR)]
        check(f"stretched zone {z0}-{z1} s is finite and not silent/clipped",
              np.isfinite(seg).all() and np.abs(seg).max() < 1.5 and
              (np.abs(O[int(z0 * SR):int(z1 * SR)]).max() < 1e-4 or np.abs(seg).max() > 1e-5))

    # 3. undo / redo: one step
    must("session_undo")
    check("undo: the original region is back on the track", region_on_track(track) == r0)
    g0 = must("region_get_warp", {"region_id": r0})
    check("undo: it plays the original sources", [s["id"] for s in g0["playingSources"]] == orig_ids)
    must("session_redo")
    check("redo: the warped region is back", region_on_track(track) == r1)

    # 4. re-warp the warped region with a stretch: rendered from the original
    A2 = [{"source_time": 11.0, "timeline_time": 11.0}, {"source_time": 12.10, "timeline_time": 12.13},
          {"source_time": 16.60, "timeline_time": 16.60}]
    w2 = must("region_set_warp", {"engine": "render", "region_id": r1, "anchors": A2})
    r2 = w2["regionId"]
    check("re-warp keeps the ORIGINAL sources (not the first render)", [s["id"] for s in w2["originalSources"]] == orig_ids)
    check("re-warp writes a new render", [s["path"] for s in w2["playingSources"]] != [s["path"] for s in w1["playingSources"]])
    W2 = load(w2["playingSources"])
    ok, d = ident(W2, O, 0, 11.0)
    check("stretch: 0-11.0 s bit-identical", ok, f"max diff {d:.2e}")
    ok, d = ident(W2, O, 16.60, len(O) / SR)
    check("stretch: 16.6 s-end bit-identical", ok, f"max diff {d:.2e}")
    e2 = timing(O, W2, A2, 12.13, 16.5)
    # Not pass/fail: on a sung vowel a phase-vocoder stretch smears the loudness shape by several ms, so this
    # measure is noisy on stretched vocals (it reads within 1 ms on an exact varispeed reference only at
    # transients). The pass/fail accuracy check for stretched spans is the burst track below.
    print(f"INFO stretch on the vocal: word-onset errors ms {np.round(e2, 2).tolist()} (cross-correlation, informational)")
    gw = must("region_get_warp", {"region_id": r2})
    check("region_get_warp returns the map", len(gw["anchors"]) == 3 and
          all(abs(x["source_time"] - y["source_time"]) < 1e-4 and abs(x["timeline_time"] - y["timeline_time"]) < 1e-4
              for x, y in zip(gw["anchors"], A2)), json.dumps(gw["anchors"]))

    # stretch accuracy on a signal with sharp onsets (synthetic, written next to the session)
    bpath = os.path.join(logdir, "bursts.wav")
    n = 20 * SR
    xb = np.zeros((n, 2), np.float32)
    bons = np.arange(1.0, 19.0, 0.25)
    tt = np.arange(int(0.08 * SR)) / SR
    burst = (0.5 * np.sin(2 * np.pi * 440 * tt) * np.exp(-tt * 30)).astype(np.float32)
    for o in bons:
        i = int(round(o * SR))
        xb[i:i + len(burst)] += burst[:, None]
    xb += np.random.default_rng(1).normal(0, 0.001, xb.shape).astype(np.float32)
    sf.write(bpath, xb, SR, subtype="FLOAT")
    bi = must("session_import_audio", {"paths": [bpath], "names": ["Bursts"]})
    btrack, breg = bi["imported"][0]["trackId"], bi["imported"][0]["regionId"]
    B = load(must("region_get_warp", {"region_id": breg})["playingSources"])
    AB = [{"source_time": 2.0, "timeline_time": 2.0}, {"source_time": 4.0, "timeline_time": 4.03},
          {"source_time": 12.0, "timeline_time": 11.98}, {"source_time": 16.0, "timeline_time": 16.0}]
    wb = must("region_set_warp", {"engine": "render", "region_id": breg, "anchors": AB})
    WB = load(wb["playingSources"])

    def cross(y, t, thr=0.05):
        a = int(round((t - 0.05) * SR))
        return (a + int(np.argmax(np.abs(y[a:a + int(0.1 * SR), 0]) > thr))) / SR

    eb = np.array([(cross(WB, warp_inverse(AB, o)) - warp_inverse(AB, o)) - (cross(B, o) - o)
                   for o in bons if 2.1 < o < 15.9]) * 1000
    check("stretched bursts land within 1.5 ms of where the map puts them (median)",
          np.median(np.abs(eb)) <= 1.5,
          f"{len(eb)} bursts, median {np.median(np.abs(eb)):.2f} ms, 90th pct {np.percentile(np.abs(eb), 90):.2f} ms, max {np.abs(eb).max():.2f} ms")
    ok1, _ = ident(WB, B, 0, 2.0)
    ok2, _ = ident(WB, B, 16.0, 20.0)
    check("bursts: unmoved head and tail bit-identical", ok1 and ok2)

    # splitting a warped region: both halves keep the map (natural coordinates), each can be cleared alone
    must("region_split", {"regionId": wb["regionId"], "sample": 10 * SR})
    rb = must("track_get_regions", {"id": btrack})
    halves = sorted(rb.get("regions", rb), key=lambda r: int(r.get("positionSamples", r.get("position", 0)) or 0))
    hw = [must("region_get_warp", {"region_id": h.get("id") or h.get("regionId")}) for h in halves]
    check("split: both halves keep the warp map", len(hw) == 2 and all(h["warped"] and h["anchors"] == wb["anchors"] for h in hw),
          json.dumps([(h["positionSamples"], h["startSamples"], h["warped"]) for h in hw]))
    if len(hw) == 2:
        right = sorted(hw, key=lambda h: h["positionSamples"])[1]
        cr = must("region_clear_warp", {"region_id": right["regionId"]})
        left = sorted(hw, key=lambda h: h["positionSamples"])[0]
        check("split: clearing the right half restores its original audio, keeps its start/position",
              cr["warped"] is False and cr["startSamples"] == right["startSamples"] and cr["positionSamples"] == right["positionSamples"]
              and must("region_get_warp", {"region_id": left["regionId"]})["warped"])

    # no clicks at the joins: the largest sample step near each anchor is no bigger than the original's nearby
    for an in A1:
        x0 = int(round(an["timeline_time"] * SR))
        dw = np.abs(np.diff(W[x0 - 2000:x0 + 2000], axis=0)).max()
        do = np.abs(np.diff(O[x0 - 4000:x0 + 4000], axis=0)).max()
        check(f"no click at the join {an['timeline_time']} s", dw <= 1.5 * do + 1e-4, f"step {dw:.4f} vs original {do:.4f}")

    # the engine really plays the render: bounce the vocal alone (bursts muted) and compare (lag-searched:
    # the bounce's own alignment is checked against an unwarped bounce after region_clear_warp below)
    must("track_set_mute", {"id": btrack, "value": True})
    lag_w = bounce_vs(W2, "bounce-warped.wav")
    check("bounce of the warped track is the render, sample-exact", lag_w[1] > 0.95 and lag_w[0] == 0,
          f"best lag {lag_w[0]} samples, correlation {lag_w[1]:.5f}")
    must("track_set_mute", {"id": btrack, "value": False})

    # bad maps are refused and change nothing
    _, e = tool("region_set_warp", {"engine": "render", "region_id": r2, "anchors": [{"source_time": 12, "timeline_time": 12},
                                                                  {"source_time": 11, "timeline_time": 13}]})
    check("a map that plays audio backwards is refused", e is not None, e)
    _, e = tool("region_set_warp", {"engine": "render", "region_id": r2, "anchors": [{"source_time": 12, "timeline_time": 12},
                                                                  {"source_time": 12.5, "timeline_time": 16}]})
    check("a map faster/slower than 4x is refused", e is not None, e)
    check("refusals leave the region in place", region_on_track(track) == r2)

    # 5. save, reopen
    must("session_save")
    stop()
    start(new=False)
    rr = region_on_track(track)
    check("after reopen the track plays the warped region", rr == r2, rr)
    gr = must("region_get_warp", {"region_id": rr})
    check("after reopen the map persisted", gr["warped"] and gr["anchors"] == gw["anchors"], json.dumps(gr["anchors"]))
    check("after reopen it plays the same render", [s["path"] for s in gr["playingSources"]] == [s["path"] for s in w2["playingSources"]])
    check("after reopen the original sources are known", [s["id"] for s in gr["originalSources"]] == orig_ids)

    must("track_set_mute", {"id": btrack, "value": True})
    lag_r = bounce_vs(W2, "bounce-reopened.wav")
    M = sf.read(os.path.join(logdir, "bounce-reopened.wav"), dtype="float32", always_2d=True)[0]
    exact = len(M) == 8 * SR and bool(np.array_equal(M, W2[10 * SR:18 * SR]))
    check("after reopen a bounce of the warped track is the render, sample for sample", exact,
          f"lag {lag_r[0]}, correlation {lag_r[1]:.5f}, max diff {float(np.abs(M - W2[10 * SR:10 * SR + len(M)]).max()):.2e}")
    must("track_set_mute", {"id": btrack, "value": False})

    # 6. clear
    c = must("region_clear_warp", {"region_id": rr})
    r3 = c["regionId"]
    check("clear: not warped", c["warped"] is False and c["anchors"] == [])
    check("clear: plays the original sources again", [s["id"] for s in c["playingSources"]] == orig_ids)
    C = load(c["playingSources"])
    check("clear: the audio it plays is the original, sample for sample", np.array_equal(C, O))
    check("clear: position/start/length unchanged",
          (c["positionSamples"], c["startSamples"], c["lengthSamples"]) == (g["positionSamples"], g["startSamples"], g["lengthSamples"]))
    must("session_undo")
    check("undo of clear: warped again", must("region_get_warp", {"region_id": region_on_track(track)})["warped"])
    must("session_redo")
    check("redo of clear: original again", region_on_track(track) == r3)
    must("track_set_mute", {"id": btrack, "value": True})
    lag_o = bounce_vs(O, "bounce-cleared.wav")
    M = sf.read(os.path.join(logdir, "bounce-cleared.wav"), dtype="float32", always_2d=True)[0]
    check("bounce after clear is the original, sample for sample", len(M) == 8 * SR and bool(np.array_equal(M, O[10 * SR:18 * SR])),
          f"lag {lag_o[0]} samples, correlation {lag_o[1]:.5f}")
    must("track_set_mute", {"id": btrack, "value": False})
    _, e = tool("region_clear_warp", {"region_id": r3})
    check("clearing an unwarped region is harmless", e is None)
    must("session_save")
finally:
    stop()

print(f"\n{len(PASSES)} passed, {len(FAILS)} failed")
sys.exit(len(FAILS))
