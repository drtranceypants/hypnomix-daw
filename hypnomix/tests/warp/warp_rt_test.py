#!/usr/bin/env python3
"""Warp maps, phase B (live warp): end-to-end test through hypnomix-engine + MCP on the Dummy backend.

  warp_rt_test.py [--engine hypnomix/engine/engine-dev] [--port 4975] [--scratch DIR] [--skip-cpu]

Every clip is synthetic (warp_rt_lib.make_clip: a burst on every beat at 120 BPM over a quiet pad).
A new 44.1 kHz session "Demo" with the clip on three tracks (Live, Render, Follow):

 1. Unwarped playback: a bounce of an unwarped region is the original file, sample for sample.
 2. region_set_warp engine=live on Live (in place: same region id, nothing written to warped/) and the
    same anchors with engine=render on Render (phase A files): the two bounces are bit-identical
    (tolerance 0) and every unmoved span is the original (shifted by the whole-sample move) bit for bit.
 3. Real-time playback: a realtime bounce (the butler at real-time pace) equals the offline bounce, also
    when it starts (locates) in the middle of a stretched unit (tolerance 0 after the transport's start
    declick, whose gain ramp is checked to be the same as on an unwarped track); no read waits for a unit
    while rolling. Follow tempo on a rendered warp is one undo step back to the render.
 4. Undo / redo of the live warp (one step, in place); region_set_warp_mode crisp and back (smooth gives
    the same samples again); undo of the mode.
 5. region_set_follow_tempo: switching on changes nothing (bit-identical); after tempo_set_points 126 BPM and
    a ramp 120 -> 132 BPM the warp map puts every clip beat on its quarter of the tempo map (within 1 sample)
    and the burst onsets in the audio stay on their beats (median <= 4 ms, 90th pct <= 6 ms, max <= 16 ms: RubberBand R3 itself
    places onsets up to about 30 ms x |1 - speed| from the keyframe map, measured outside the engine too);
    the regions that do not follow do not change; undo of the tempo puts the region back exactly; moving a
    following region moves its audio by the same samples.
 6. region_bake_warp: files whose bounce equals the live bounce; undo returns to the live warp.
 7. session_save, reopen: the live regions' units render in the background at load; the live warp and the
    following region come back, the bounce is unchanged; the session XML has a warp attribute only on regions with a live warp.
 8. Loop across a warp (Dummy "Loopback" device: the master comes back on the capture ports): a track
    records the master while the transport loops over a stretched unit and a copy; every pass matches the
    offline bounce of the loop range (tolerance 0 beyond 512 samples of each loop point).
 9. CPU budget (unless --skip-cpu): 8 stereo tracks, each with 58 s of stretch (cut into several units),
    pre-rendered by the 2 prefetch threads faster than real time, then 30 s of real-time playback: no xruns,
    no renders on the butler while rolling; DSP load reported next to the same tracks unwarped.
Exit status = number of failed checks.
"""
import argparse, glob, json, os, re, shutil, sys, time

import numpy as np
import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, HERE)
from warp_rt_lib import SR, Engine, make_clip, burst_times, first_cross  # noqa: E402
import compare  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=4975)
ap.add_argument("--scratch", default=os.path.join(os.environ.get("TMPDIR", "/tmp"), "warp_rt"))
ap.add_argument("--skip-cpu", action="store_true")
a = ap.parse_args()

FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


def info(msg):
    print("  info: " + msg, flush=True)


def same(x, y):
    return x.shape == y.shape and np.array_equal(x, y)


def maxdiff(x, y):
    n = min(len(x), len(y))
    return float(np.abs(x[:n] - y[:n]).max()) if n else float("inf")


shutil.rmtree(a.scratch, ignore_errors=True)
os.makedirs(a.scratch)
SESS = os.path.join(a.scratch, "Demo")
WARPED = os.path.join(SESS, "interchange", "Demo", "audiofiles", "warped")
E = Engine(a.engine, a.port, a.scratch)
N = 30 * SR
EDGE = 256  # the region's default 64-sample fades at both ends stay out of exact comparisons

clip = make_clip(os.path.join(a.scratch, "clip.wav"), 30)
for nm in ("live", "render", "follow"):  # three imports of the same clip (bounces go to out/)
    shutil.copy(os.path.join(a.scratch, "clip.wav"), os.path.join(a.scratch, nm + ".wav"))

# the anchors (source s -> timeline s, in samples): three stretched clusters, a whole-sample move (+1323)
# between the first two, unmoved spans elsewhere
A = [(4 * SR, 4 * SR), (6 * SR, 6 * SR + 1323), (9 * SR, 9 * SR + 1323), (12 * SR, 12 * SR - 2000),
     (16 * SR, 16 * SR), (20 * SR, 20 * SR), (22 * SR, 22 * SR + 3000), (25 * SR, 25 * SR)]
ANCH = [{"source_sample": s, "timeline_sample": t} for s, t in A]


OUT = os.path.join(a.scratch, "out")
os.makedirs(OUT)


def bounce(track, name, s0=0, s1=N, realtime=False):
    return E.bounce(track, os.path.join(OUT, name + ".wav"), s0, s1, realtime)


def warped_files():
    return sorted(glob.glob(os.path.join(WARPED, "*"))) if os.path.isdir(WARPED) else []


def region_of(track):
    r = E.regions(track)
    return r[0]["regionId"] if r else None


def get_warp(rid):
    return E.must("region_get_warp", {"region_id": rid})


def idle():
    return E.must("warp_status", {"wait_idle_ms": 600000}, 700)


def beat_samples(quarters):
    """timeline sample of each quarter (fractional) on the session's tempo map, as the engine places it"""
    out = []
    for q in quarters:
        bar = int(q // 4) + 1
        beat = 1 + (q - (bar - 1) * 4)
        out.append(E.must("transport_locate_bbt", {"bar": bar, "beat": beat})["requestedSample"])
    return np.array(out)


def burst_errors(y, quarters, offset):
    """|onset - expected| in ms for bursts at clip quarters, expected where the tempo map puts that quarter"""
    want = beat_samples(quarters) / SR + offset
    errs = []
    for w in want:
        if w > len(y) / SR - 0.2:
            continue
        c = first_cross(y, w, win=0.06)
        errs.append(abs(c - w) * 1000 if c is not None else 99.0)
    return np.array(errs)


E.start(SESS, True)
try:
    imp = E.must("session_import_audio", {"paths": [os.path.join(a.scratch, n + ".wav") for n in ("live", "render", "follow")],
                                          "names": ["Live", "Render", "Follow"]})
    T = {i["trackName"]: i["trackId"] for i in imp["imported"]}
    R = {i["trackName"]: i["regionId"] for i in imp["imported"]}
    orig = clip
    # burst timing offset (threshold crossing after the burst start) measured on the original
    bt = burst_times(30)
    off0 = np.median([first_cross(orig, t, win=0.06) - t for t in bt[:8]])

    # ---- 1. unwarped playback
    P = bounce(T["Follow"], "plain")
    check("unwarped region: the bounce is the original sample for sample", same(P[EDGE:-EDGE], orig[EDGE:N - EDGE]),
          "max diff %.3g" % maxdiff(P[EDGE:-EDGE], orig[EDGE:N - EDGE]))

    # ---- 2. live vs render
    wr = E.must("region_set_warp", {"region_id": R["Render"], "anchors": ANCH, "engine": "render"})
    check("render warp: new region playing files in warped/", wr["regionId"] != R["Render"] and wr["engine"] == "render"
          and len(warped_files()) == 2, "%d files" % len(warped_files()))
    R["Render"] = wr["regionId"]
    files0 = warped_files()
    w = E.must("region_set_warp", {"region_id": R["Live"], "anchors": ANCH})
    check("live warp is in place (same region id, engine live)", w["regionId"] == R["Live"] and w["previousRegionId"] == R["Live"]
          and w["engine"] == "live", "%s -> %s %s" % (w["previousRegionId"], w["regionId"], w["engine"]))
    check("live warp: 3 stretched units", w["units"]["count"] == 3, json.dumps(w["units"]))
    check("live warp writes no files", warped_files() == files0, ", ".join(map(os.path.basename, warped_files())))
    st = idle()
    check("prefetch rendered the units", st["idle"] and st["renders"]["prefetch"] >= 3 and st["renders"]["failed"] == 0,
          json.dumps(st["renders"]))
    info("render cost: %.2f s for %.1f s of stretched stereo (%.3f s per s), worst unit %.0f ms" % (
        st["renders"]["renderSeconds"], w["units"]["stretchedSeconds"],
        st["renders"]["renderSeconds"] / max(1e-9, w["units"]["stretchedSeconds"]), st["renders"]["worstRenderMs"]))
    Y = bounce(T["Live"], "live")
    YR = bounce(T["Render"], "render")
    check("live bounce == render bounce (tolerance 0)", same(Y, YR), "max diff %.3g" % maxdiff(Y, YR))
    spans = [((EDGE, 4 * SR), 0), ((6 * SR + 1323, 9 * SR + 1323), -1323), ((16 * SR, 20 * SR), 0), ((25 * SR, N - EDGE), 0)]
    ok = all(same(Y[t0:t1], orig[t0 + o:t1 + o]) for (t0, t1), o in spans)
    check("unmoved spans are the original bit for bit (incl. the +1323 sample move)", ok,
          "; ".join("%.2f-%.2f s: %.3g" % (t0 / SR, t1 / SR, maxdiff(Y[t0:t1], orig[t0 + o:t1 + o])) for (t0, t1), o in spans))

    # ---- 3. real time, locate
    # a realtime export starts with the transport's start declick (a gain ramp of a few thousand samples, the
    # same on any track): HEAD samples are compared as a ratio to an unwarped track's realtime export instead
    HEAD = 4096
    Prt = bounce(T["Follow"], "plain_rt", 0, SR, realtime=True)
    Yrt = bounce(T["Live"], "live_rt", 0, 12 * SR, realtime=True)
    check("realtime bounce == offline bounce (0-12 s, tolerance 0 after the %d-sample start declick)" % HEAD,
          same(Yrt[HEAD:], Y[HEAD:12 * SR]), "max diff %.3g" % maxdiff(Yrt[HEAD:], Y[HEAD:12 * SR]))

    def declick_same(rt, off, prt, poff):
        nz = (np.abs(off[:HEAD, 0]) > 1e-3) & (np.abs(poff[:HEAD, 0]) > 1e-3)
        g1, g2 = rt[:HEAD, 0][nz] / off[:HEAD, 0][nz], prt[:HEAD, 0][nz] / poff[:HEAD, 0][nz]
        return bool(nz.sum() > 100) and float(np.abs(g1 - g2).max()) < 1e-4
    check("realtime start declick is the engine's (the same gain ramp as on an unwarped track)", declick_same(Yrt, Y, Prt, P))
    m0, m1 = int(10.7 * SR), 14 * SR
    Ym = bounce(T["Live"], "live_mid", m0, m1)
    check("bounce starting inside a stretched unit == the same span of the full bounce", same(Ym, Y[m0:m1]), "max diff %.3g" % maxdiff(Ym, Y[m0:m1]))
    Ymr = bounce(T["Live"], "live_mid_rt", m0, m1, realtime=True)
    check("realtime bounce starting inside a stretched unit (locate) == offline after the start declick",
          same(Ymr[HEAD:], Y[m0 + HEAD:m1]), "max diff %.3g" % maxdiff(Ymr[HEAD:], Y[m0 + HEAD:m1]))
    st1 = E.must("warp_status", {})
    check("no units rendered on the butler while rolling", st1["renders"]["inlineWhileRolling"] == 0, json.dumps(st1["renders"]))
    check("no reads waited on the butler for a unit while rolling", st1["renders"]["waitedWhileRolling"] == 0, json.dumps(st1["renders"]))

    # follow tempo on a rendered warp: one region on the original files, one undo step back to the render
    fr = E.must("region_set_follow_tempo", {"region_id": R["Render"]})
    check("follow on a rendered warp: a live region that follows", fr["regionId"] != R["Render"] and fr["followTempo"] and fr["engine"] == "live",
          json.dumps({k: fr.get(k) for k in ("regionId", "followTempo", "engine")}))
    YRf = bounce(T["Render"], "render_follow")

    def env(y):
        h = SR // 100
        m = (len(y) // h) * h
        return np.sqrt((y[:m, 0].reshape(-1, h) ** 2).mean(axis=1))
    eR, eF = env(YR), env(YRf)
    k = min(len(eR), len(eF))
    corr = float(np.corrcoef(eR[:k], eF[:k])[0, 1])
    check("follow on a rendered warp: it plays what the render played (10 ms envelope correlation >= 0.98)", corr >= 0.98, "corr %.4f" % corr)
    E.must("session_undo", {})
    check("follow on a rendered warp: one undo returns the render", region_of(T["Render"]) == R["Render"] and get_warp(R["Render"])["engine"] == "render")
    YRu = bounce(T["Render"], "render_undo")
    check("follow on a rendered warp: after undo the bounce is the render's", same(YRu, YR), "max diff %.3g" % maxdiff(YRu, YR))

    # ---- 4. undo / redo, mode
    E.must("session_undo", {})
    check("undo: the live region plays the original again (same id)", region_of(T["Live"]) == R["Live"] and not get_warp(R["Live"])["warped"])
    Yu = bounce(T["Live"], "live_undo")
    check("undo: bounce == unwarped bounce", same(Yu, P), "max diff %.3g" % maxdiff(Yu, P))
    E.must("session_redo", {})
    Yr = bounce(T["Live"], "live_redo")
    check("redo: bounce == live bounce", get_warp(R["Live"])["engine"] == "live" and same(Yr, Y), "max diff %.3g" % maxdiff(Yr, Y))
    m = E.must("region_set_warp_mode", {"region_id": R["Live"], "mode": "crisp"})
    idle()
    Yc = bounce(T["Live"], "live_crisp")
    ok = all(same(Yc[t0:t1], orig[t0 + o:t1 + o]) for (t0, t1), o in spans)
    check("crisp mode: unmoved spans still the original, stretched spans differ", m["mode"] == "crisp" and ok and not same(Yc, Y))
    # repitch (Live's Re-Pitch): varispeed, no stretcher. Inside a stretched span every output sample is the
    # original read at the warp map's source position (4-point cubic), so the pitch follows the speed
    m = E.must("region_set_warp_mode", {"region_id": R["Live"], "mode": "repitch"})
    idle()
    Yp = bounce(T["Live"], "live_repitch")
    ok = all(same(Yp[t0:t1], orig[t0 + o:t1 + o]) for (t0, t1), o in spans)
    (sa, ta), (sb, tb) = A[3], A[4]  # 12 s -> 12 s - 2000 samples, 16 s -> 16 s: played slightly fast
    tt = np.arange(ta + SR, tb - SR)
    x = sa + (tt - ta) * (sb - sa) / (tb - ta)
    k = np.floor(x).astype(int)
    f = (x - k).reshape(-1, *([1] * (orig.ndim - 1)))
    y0, y1, y2, y3 = orig[k - 1], orig[k], orig[k + 1], orig[k + 2]
    ref = y1 + 0.5 * f * (y2 - y0 + f * (2 * y0 - 5 * y1 + 4 * y2 - y3 + f * (3 * (y1 - y2) + y3 - y0)))
    dev = float(np.max(np.abs(Yp[tt] - ref)))
    check("repitch mode: unmoved spans the original, a stretched span is the original resampled along the map",
          m["mode"] == "repitch" and get_warp(R["Live"])["mode"] == "repitch" and ok and dev < 1e-4 and not same(Yp, Y),
          "max deviation %.3g" % dev)
    E.must("session_undo", {})
    E.must("region_set_warp_mode", {"region_id": R["Live"], "mode": "smooth"})
    Ys = bounce(T["Live"], "live_smooth")
    check("back to smooth: the same samples as before", same(Ys, Y), "max diff %.3g" % maxdiff(Ys, Y))
    E.must("session_undo", {})
    check("undo of the mode: crisp again", get_warp(R["Live"])["mode"] == "crisp")
    E.must("session_undo", {})
    check("undo again: smooth", get_warp(R["Live"])["mode"] == "smooth")

    # ---- 5. follow the tempo map
    # the clip is percussive: Crisp, as WARP.md advises for drums (Smooth's longer window softens some attacks)
    f = E.must("region_set_follow_tempo", {"region_id": R["Follow"], "mode": "crisp"})
    check("follow on: in place, following, clip tempo 120, nothing stretched", f["regionId"] == R["Follow"] and f["followTempo"]
          and abs(f["clipBpm"] - 120) < 1e-9 and f["units"]["count"] == 0, "bpm %s units %s" % (f.get("clipBpm"), f["units"]))
    F0 = bounce(T["Follow"], "follow_on")
    check("follow on: bounce unchanged (bit-identical)", same(F0, P), "max diff %.3g" % maxdiff(F0, P))
    pos0 = E.regions(T["Follow"])[0]
    tq = [k + 0.5 for k in range(len(bt))]
    for label, pts in (("126 BPM", [{"bar": 1, "bpm": 126}]),
                       ("ramp 120 -> 132 BPM", [{"bar": 1, "bpm": 120, "bpm_end": 132}, {"bar": 9, "bpm": 132}])):
        t = E.must("tempo_set_points", {"points": pts, "mode": "replace-all"})
        fr = {x["regionId"]: x for x in t.get("followRegions", [])}
        check("%s: tempo_set_points lists the following region" % label, R["Follow"] in fr, json.dumps(t.get("followRegions"))[:200])
        idle()
        # the map itself: every effective anchor on a whole clip beat sits on that quarter of the tempo map
        g = get_warp(R["Follow"])
        qa = [(x["source_sample"] // (SR // 2), x["timeline_sample"]) for x in g["effectiveAnchors"] if x["source_sample"] % (SR // 2) == 0]
        dev = [abs(t - beat_samples([q])[0]) for q, t in qa]
        check("%s: the warp map puts every clip beat on its quarter (within 1 sample)" % label,
              len(qa) >= (1 if "bpm_end" not in pts[0] else 20) and max(dev) <= 1,
              "%d beats, worst %d samples" % (len(qa), max(dev) if dev else -1))
        # the audio: burst onsets vs the beat (RubberBand R3 places onsets within about 30 ms x |1 - speed| of the map)
        F = bounce(T["Follow"], "follow_" + label.split()[0])
        e = burst_errors(F, tq, off0)
        check("%s: bursts stay on their beats (median <= 4 ms, 90th pct <= 6 ms, max <= 16 ms)" % label,
              len(e) > 20 and np.median(e) <= 4.0 and np.percentile(e, 90) <= 6.0 and e.max() <= 16.0, "n %d median %.2f ms 90th pct %.2f ms max %.2f ms" % (
                  len(e), np.median(e), np.percentile(e, 90), e.max()))
        rg = E.regions(T["Follow"])[0]
        info("%s: region now %d..%d samples (was %d..%d)" % (label, rg["startSample"], rg["endSample"], pos0["startSample"], pos0["endSample"]))
        Yl = bounce(T["Live"], "live_tempo")
        check("%s: a region that does not follow is unchanged" % label, same(Yl, Y), "max diff %.3g" % maxdiff(Yl, Y))
        E.must("session_undo", {})
        rg = E.regions(T["Follow"])[0]
        Fu = bounce(T["Follow"], "follow_undo")
        check("%s: undo puts the following region back exactly" % label, rg["startSample"] == pos0["startSample"]
              and rg["endSample"] == pos0["endSample"] and same(Fu, P), "%d..%d, max diff %.3g" % (rg["startSample"], rg["endSample"], maxdiff(Fu, P)))
    E.must("region_move_by_samples", {"regionId": R["Follow"], "deltaSamples": SR // 2})
    Fm = bounce(T["Follow"], "follow_moved", 0, N + SR // 2)
    d = SR // 2
    check("moving a following region by a beat moves its audio by the same samples", same(Fm[d + EDGE:d + N - EDGE], P[EDGE:N - EDGE]),
          "max diff %.3g" % maxdiff(Fm[d + EDGE:d + N - EDGE], P[EDGE:N - EDGE]))
    E.must("session_undo", {})
    check("undo of the move", E.regions(T["Follow"])[0]["startSample"] == pos0["startSample"])

    # ---- 6. bake
    nf = len(warped_files())
    b = E.must("region_bake_warp", {"region_id": R["Live"]})
    check("bake: a new region playing files, no live warp", b["regionId"] != R["Live"] and b["engine"] == "render" and len(warped_files()) == nf + 2)
    Yb = bounce(T["Live"], "live_baked")
    check("bake: bounce == live bounce", same(Yb, Y), "max diff %.3g" % maxdiff(Yb, Y))
    E.must("session_undo", {})
    check("undo of bake: the live region is back", region_of(T["Live"]) == R["Live"] and get_warp(R["Live"])["engine"] == "live")

    # ---- 7. save, reopen
    E.must("session_save", {})
    xml = open(os.path.join(SESS, "Demo.ardour")).read()
    # on the tracks' playlists (the session's region list also keeps the live region that the undone follow on the
    # rendered warp made: it is not on a track and keeps its own warp, for redo)
    pls = xml[xml.find("<Playlists>"):xml.find("</Playlists>")]
    live_attr = len(re.findall(r'<Region [^>]*warp="v=2;', pls))
    E.stop()
    E.start(SESS, False)
    sto = E.must("warp_status", {"wait_idle_ms": 600000}, 700)
    check("reopen: the live regions' units render in the background before any read", sto["renders"]["prefetch"] > 0
          and sto["renders"]["inline"] == 0, json.dumps(sto["renders"]))
    g = get_warp(R["Live"])
    gf = get_warp(R["Follow"])
    check("reopen: the live warp is back (same anchors, live)", g["engine"] == "live"
          and [(x["source_sample"], x["timeline_sample"]) for x in g["anchors"]] == A)
    check("reopen: the region still follows the tempo map", gf["followTempo"] and gf["engine"] == "live")
    Y2 = bounce(T["Live"], "live_reopen")
    check("reopen: bounce unchanged", same(Y2, Y), "max diff %.3g" % maxdiff(Y2, Y))
    F2 = bounce(T["Follow"], "follow_reopen")
    check("reopen: the following region plays as before", same(F2, P), "max diff %.3g" % maxdiff(F2, P))
    check("session XML: on the tracks, a warp attribute on the live regions only", live_attr == 2, "%d" % live_attr)
    E.stop()

    # ---- 8. loop across a warp, recorded through the Dummy loopback (a new session made with that device, so
    # the master is connected to the loopback's playback ports and the new track's inputs to its capture ports)
    LS = os.path.join(a.scratch, "loop", "Demo")
    os.makedirs(os.path.dirname(LS))
    E.device = "Loopback"
    E.start(LS, True)
    # the recording track first: it gets capture 1/2, which the loopback fills from playback 1/2 (the master)
    E.must("tracks_add", {"type": "audio", "name": "Rec", "inputChannels": 2, "outputChannels": 2})
    imp = E.must("session_import_audio", {"paths": [os.path.join(a.scratch, "live.wav")], "names": ["Live"]})
    lt, lr = imp["imported"][0]["trackId"], imp["imported"][0]["regionId"]
    E.must("region_set_warp", {"region_id": lr, "anchors": ANCH})
    idle()
    YL = bounce(lt, "loop_ref")
    check("loop session: the live warp plays as in the first session", same(YL, Y), "max diff %.3g" % maxdiff(YL, Y))
    rec = None
    for tr in E.must("tracks_list", {})["tracks"]:
        if tr.get("name") == "Rec":
            rec = tr.get("id")
    E.must("track_set_mute", {"id": rec, "value": True})
    E.must("track_set_rec_enable", {"id": rec, "value": True})
    l0, l1 = int(7.5 * SR), int(11.5 * SR)
    E.must("transport_loop_location_samples", {"startSample": l0, "endSample": l1})
    E.must("transport_locate_sample", {"sample": l0})
    AF = os.path.join(LS, "interchange", "Demo", "audiofiles")
    before = set(glob.glob(os.path.join(AF, "*")))
    E.must("warp_status", {"reset": True})
    E.must("transport_set_record_enable", {"enabled": True})
    E.must("transport_loop_toggle", {"enabled": True})
    time.sleep(13.5)
    E.must("transport_stop", {})
    E.must("transport_set_record_enable", {"enabled": False})
    time.sleep(1.0)
    stl = E.must("warp_status", {})
    E.stop()
    E.device = None
    recs = sorted(p for p in set(glob.glob(os.path.join(AF, "*"))) - before if os.path.basename(p).lower().startswith("rec"))
    x = np.concatenate([sf.read(p, dtype="float32", always_2d=True)[0] for p in recs[:2]], axis=1)[:, :2] if recs else np.zeros((0, 2), np.float32)
    if not check("loop: the master was recorded through the loopback", len(recs) >= 2 and len(x) > 2 * SR and np.abs(x).max() > 0.1,
                 "%s, %.1f s, peak %.3f" % (", ".join(map(os.path.basename, recs)), len(x) / SR, float(np.abs(x).max()) if len(x) else 0)):
        raise RuntimeError("no recording")
    Lp = l1 - l0
    # the capture is aligned with the timeline (latency compensated): pass p starts at lag + p * Lp. Excluded:
    # the transport's start declick (pass 0) and the engine's declick before each loop point (the same on
    # unwarped audio); everything else must be the offline bounce, tolerance 0
    TAIL = 2048
    lag = None
    for cand in range(-8192, 8193):
        if 0 <= cand and cand + SR + 4096 <= len(x) and np.array_equal(x[cand + SR:cand + SR + 4096], Y[l0 + SR:l0 + SR + 4096]):
            lag = cand
            break
    passes, worst, bad = 0, 0.0, 0
    if lag is not None:
        for p in range(4):
            s0 = lag + p * Lp
            seg = x[s0:min(s0 + Lp, len(x))]
            if len(seg) < SR:
                break
            h, t = (HEAD if p == 0 else 0), min(len(seg), Lp - TAIL)
            d = np.abs(seg[h:t] - Y[l0 + h:l0 + t]).max(axis=1)
            worst = max(worst, float(d.max()))
            bad += int((d > 0).sum())
            passes += 1
    check("loop: every pass over the warp matches the offline bounce (tolerance 0 outside the engine's declicks)",
          lag is not None and passes >= 2 and worst == 0.0, "lag %s, %d passes, %d samples differ, worst %.3g" % (lag, passes, bad, worst))
    check("loop: no units rendered or waited for on the butler while rolling, no xruns", stl["renders"]["inlineWhileRolling"] == 0
          and stl["renders"]["waitedWhileRolling"] == 0 and stl["xruns"] == 0,
          "inline rolling %d waited rolling %d xruns %d" % (stl["renders"]["inlineWhileRolling"], stl["renders"]["waitedWhileRolling"], stl["xruns"]))

    # ---- 9. CPU budget
    if not a.skip_cpu:
        CS = os.path.join(a.scratch, "cpu", "Demo")
        os.makedirs(os.path.dirname(CS))
        paths = []
        for i in range(8):
            p = os.path.join(a.scratch, "cpu", "c%d.wav" % i)
            make_clip(p, 60, bpm=96 + 4 * i, seed=11 + i)
            paths.append(p)
        E.start(CS, True)
        imp = E.must("session_import_audio", {"paths": paths, "names": ["T%d" % i for i in range(8)]})
        E.must("warp_set_options", {"cache_mb": 1024})

        def play(seconds):
            E.must("warp_status", {"reset": True})
            E.must("transport_locate_sample", {"sample": 0})
            E.must("transport_play", {})
            loads = []
            for _ in range(seconds):
                time.sleep(1.0)
                loads.append(E.must("warp_status", {})["dspLoad"])
            E.must("transport_stop", {})
            return loads, E.must("warp_status", {})

        base, stb = play(10)
        t0 = time.time()
        units = 0
        stretched = 0.0
        for i, it in enumerate(imp["imported"]):
            an = [{"source_sample": SR, "timeline_sample": SR}]
            for k in range(1, 15):
                an.append({"source_sample": (1 + 4 * k) * SR, "timeline_sample": (1 + 4 * k) * SR + (441 if (k + i) % 2 else -441)})
            an.append({"source_sample": 59 * SR, "timeline_sample": 59 * SR})
            r = E.must("region_set_warp", {"region_id": it["regionId"], "anchors": an})
            units += r["units"]["count"]
            stretched += r["units"]["stretchedSeconds"]
        st = idle()
        warm = time.time() - t0
        check("cpu: long clusters are cut into units", units >= 8 * 6, "%d units" % units)
        what = "cpu: each of the 2 prefetch threads renders faster than real time (%.0f s of stretched stereo)" % stretched
        detail = "%.1f s wall, %.1f s render time on 2 threads, worst unit %.0f ms, machine load %.0f on %d cores" % (
            warm, st["renders"]["renderSeconds"], st["renders"]["worstRenderMs"], os.getloadavg()[0], os.cpu_count() or 1)
        check("cpu: the pre-render finished, none failed", st["idle"] and st["renders"]["failed"] == 0, detail)
        if not warm < stretched / 2 and os.getloadavg()[0] > (os.cpu_count() or 1):
            # a speed budget missed means nothing on a machine already running more work than it has cores (one met is judged)
            print("SKIP - " + what + "  (" + detail + ": the machine is overloaded, not judged)", flush=True)
        else:
            check(what, warm < stretched / 2, detail)
        loads, st = play(30)
        check("cpu: 30 s of real-time playback of 8 live-warped tracks: no xruns", st["xruns"] == 0, "xruns %d" % st["xruns"])
        check("cpu: no renders on the butler while rolling, none failed", st["renders"]["inlineWhileRolling"] == 0
              and st["renders"]["waitedWhileRolling"] == 0 and st["renders"]["failed"] == 0,
              json.dumps(st["renders"]))
        info("cpu: DSP load while rolling, unwarped %.1f%% (max %.1f%%), live-warped %.1f%% (max %.1f%%); cache %.0f MB; machine load %.1f" % (
            np.median(base), max(base), np.median(loads), max(loads), st["cache"]["mb"], os.getloadavg()[0]))
        E.stop()
finally:
    E.stop()

print(f"\n{len(PASSES)} passed, {len(FAILS)} failed")
sys.exit(len(FAILS))
