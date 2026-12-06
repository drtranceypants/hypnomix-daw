#!/usr/bin/env python3
"""Cues (Session view clips) and A/B playlists: end-to-end through hypnomix-engine + MCP on a copy of the e2e Demo session.

  cues_test.py [--engine hypnomix/engine/engine-dev] [--port 4941] --session DIR [--source ~/hypnomix-daw/test-sessions/e2e/Demo]

DIR is made fresh: a copy of the source session (an APFS clone where it can be, so it takes no disk), plus a
B playlist for the Vocals track written into its .ardour (an empty copy of the Vocals playlist, as hypnomix
abset writes B versions). Then, on the Dummy backend at the session's 120 BPM in 4/4 (a bar = 2 s):

1. Two 2-bar loops cut from the Drums stems at bar lines. A new track "Drums loops"; loop A goes into slot 0 from
   its file (cue_set_clip file), loop B is imported to a scratch track and goes into slot 1 from its region
   (cue_set_clip region_id: a copy, so removing the Arrangement region later leaves the clip).
2. cue_list reads both back (name, region id, stopped, quantize bar, follow action again); cue_set_props changes
   follow count and gain and reads them back; bad arguments are refused (slot 16, an unknown quantize, a MIDI
   file, a text file named .wav (at once, and the next call answers at once), an empty slot launched, region and
   file together).
3. cue_launch slot 0 from a stopped transport at 0: it rolls and plays from bar 1. In the middle of its second
   bar, cue_launch slot 1: slot 0 waits to switch, slot 1 waits to start, and slot 1 starts ON the next bar line
   (where it starts is worked out from the transport sample and the clip's own position, read together).
   The loops track meters signal while a clip plays.
4. cue_stop the track: the clip stops at the next bar line, the meters go quiet. scene_launch 0 starts slot 0
   again; cue_stop now:true stops it at once. While an export runs, cue_launch is refused with -32003.
5. ab_list shows the Vocals track's two playlists; ab_use_playlist switches to the B one (the Vocals meter goes
   quiet while playing) and back (signal again); another track's playlist is refused.
6. A clip in the Drums track's slot 0 that nobody launched leaves the track's Arrangement alone: track_bounce
   of bars 21-22 matches the one before the clip sample for sample (triggerbox-overrides-disk-monitoring
   silences the Arrangement only while a slot plays or waits to start, as in Live; upstream Ardour silenced
   it as soon as a slot held a clip, which made sessions with filled slots play nothing). cue_set_clip
   clear:true leaves it the same.
7. session_save, stop the engine, reopen: cue_list gives the same two clips with their settings.
Exit status = number of failed checks.
"""
import argparse, json, os, re, shutil, signal, socket, subprocess, sys, time, urllib.request
import xml.etree.ElementTree as ET

import numpy as np
import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=4941)
ap.add_argument("--session", required=True, help="a folder to make (removed first)")
ap.add_argument("--source", default=os.path.expanduser("~/hypnomix-daw/test-sessions/e2e/Demo"))
ap.add_argument("--keep", action="store_true", help="keep the session copy")
a = ap.parse_args()

FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


# ---- session copy ------------------------------------------------------------
sess = os.path.abspath(a.session)
if os.path.exists(sess):
    shutil.rmtree(sess)
os.makedirs(os.path.dirname(sess), exist_ok=True)
if subprocess.run(["cp", "-cR", a.source, sess], capture_output=True).returncode:   # APFS clone
    shutil.copytree(a.source, sess)
name = os.path.basename(a.source.rstrip("/"))
snap = os.path.join(sess, name + ".ardour")
if not os.path.exists(snap):
    sys.exit(f"no {name}.ardour in {a.source}")
for f in os.listdir(sess):                     # the copy starts with no pending files of the source's runs
    if f.endswith((".pending", ".bak")) or f == "instant.xml":
        os.remove(os.path.join(sess, f))

tree = ET.parse(snap)
root = tree.getroot()
SR = int(root.get("sample-rate"))
BAR = 4 * 60 * SR // 120                       # the session: 120 BPM, 4/4
vroute = next(r for r in root.iter("Route") if r.get("name") == "Vocals")
vid = vroute.get("id")
pls = root.find("Playlists")
apl = next(p for p in pls if p.get("orig-track-id") == vid)
ids = [int(x) for x in re.findall(r'\bid="(\d+)"', open(snap).read())] + [int(root.get("id-counter", "0"))]
bpl = ET.SubElement(pls, "Playlist", dict(apl.attrib))
bpl.set("id", str(max(ids) + 1))
root.set("id-counter", str(max(ids) + 2))          # no later object gets the B playlist's id
bpl.set("name", "Vocals.B test")
tree.write(snap, encoding="UTF-8", xml_declaration=True)

# the two loops: 2 bars of the drum stems each, cut on bar lines
af = os.path.join(sess, "interchange", name, "audiofiles")
L, _ = sf.read(os.path.join(af, "Drums%L.wav"), dtype="float32")
R, _ = sf.read(os.path.join(af, "Drums%R.wav"), dtype="float32")
loops = os.path.join(sess, "loops-in")
os.makedirs(loops)
paths = []
for nm, bar in (("Loop A", 20), ("Loop B", 40)):
    s0 = bar * BAR
    y = np.stack([L[s0:s0 + 2 * BAR], R[s0:s0 + 2 * BAR]], 1)
    p = os.path.join(loops, nm + ".wav")
    sf.write(p, y, SR, subtype="PCM_24")
    paths.append(p)
check("loops cut at bar lines have sound", all(np.abs(sf.read(p)[0]).max() > 0.05 for p in paths))

# ---- engine ---------------------------------------------------------------------
proc = None


def start():
    global proc
    for i in range(90):            # the engine binds without SO_REUSEADDR: wait out TIME_WAIT (up to 30 s on macOS)
        s = socket.socket()
        try:
            s.bind(("127.0.0.1", a.port))
            break
        except OSError:
            if i == 89:
                sys.exit(f"port {a.port} is in use: pick another with --port")
            time.sleep(0.5)
        finally:
            s.close()
    out = os.path.join(sess, "..", os.path.basename(sess) + "-engine.out")
    open(out, "a").write("\n--- start\n")
    proc = subprocess.Popen([a.engine, "--backend", "None (Dummy)", "--port", str(a.port), "--no-websockets",
                             "--parent-pid", str(os.getpid()), snap],
                            stdout=open(out, "a"), stderr=subprocess.STDOUT)
    t0 = time.time()
    while time.time() - t0 < 120:
        txt = open(out).read().split("--- start")[-1]
        if "HYPNOMIX-ENGINE READY" in txt:
            return
        if proc.poll() is not None:
            sys.exit("engine exited: " + txt[-800:])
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


def call(name, args=None, timeout=120):
    N[0] += 1
    body = json.dumps({"jsonrpc": "2.0", "id": N[0], "method": "tools/call",
                       "params": {"name": name, "arguments": args or {}}}).encode()
    req = urllib.request.Request(f"http://127.0.0.1:{a.port}/mcp", data=body,
                                 headers={"Content-Type": "application/json", "Accept": "application/json, text/event-stream"})
    r = json.loads(urllib.request.urlopen(req, timeout=timeout).read())
    if "error" in r:
        return None, r["error"]
    res = r.get("result", {})
    if res.get("isError"):
        return None, {"code": 0, "message": json.dumps(res)[:400]}
    return res.get("structuredContent", res), None


def must(name, args=None, timeout=120):
    r, e = call(name, args, timeout)
    if e:
        stop()
        sys.exit(f"{name} failed: {e}")
    return r


def refused(what, name, args, code=-32602):
    r, e = call(name, args)
    return check(what, e is not None and e.get("code") == code, (e or {}).get("message", "accepted"))


def slot_of(tr, n):
    c = must("cue_list", {"track_id": tr, "all_slots": True})
    return next(s for s in c["tracks"][0]["slots"] if s["slot"] == n), c


def peak_db(rid):
    m = must("meters_get", {"route_ids": [rid]})
    rs = m.get("routes") or m.get("meters") or []
    r = rs[0] if rs else {}
    v = r.get("peakDb", r.get("peak_db", r.get("peak")))
    if isinstance(v, list):
        v = max([x for x in v if x is not None] or [None]) if v else None
    return -200.0 if v is None else float(v)


def start_of(sl, sample):
    """where the running clip started: the transport sample minus how far into the clip it is (read together)"""
    return sample - sl["positionFraction"] * sl["lengthSamples"]


try:
    start()
    tl = must("tracks_list")
    tracks = tl.get("tracks", tl)
    by = {t["name"]: t["id"] for t in tracks}
    must("meters_get", {"ensure_rms": True})

    # 1. a loops track; A from its file, B from a region
    must("tracks_add", {"type": "audio", "name": "Drums loops", "count": 1, "inputChannels": 2, "outputChannels": 2})
    must("tracks_add", {"type": "audio", "name": "scratch", "count": 1, "inputChannels": 2, "outputChannels": 2})
    tl = must("tracks_list")
    by = {t["name"]: t["id"] for t in tl.get("tracks", tl)}
    lt, sc = by["Drums loops"], by["scratch"]
    must("session_import_audio", {"paths": [paths[1]], "mode": "to_track", "track_id": sc, "position_samples": 0}, 600)
    regs = must("track_get_regions", {"id": sc})
    regs = regs.get("regions", regs)
    rb = regs[0].get("id") or regs[0].get("regionId")

    r = must("cue_set_clip", {"track_id": lt, "slot": 0, "file": paths[0], "beats": 8, "stretchable": True})
    check("cue_set_clip file: slot 0 holds loop A", not r["empty"] and r["name"].startswith("Loop A"), r["name"])
    check("its length is 2 bars", abs(r.get("lengthSamples", 0) - 2 * BAR) <= 2, r.get("lengthSamples"))
    r = must("cue_set_clip", {"track_id": lt, "slot": 1, "region_id": rb, "name": "Loop B", "quantize": "bar",
                              "follow_action": "again", "beats": 8})
    check("cue_set_clip region: slot 1 holds a copy of loop B", not r["empty"] and r["regionId"] != rb and r["name"] == "Loop B",
          f'{r["name"]} {r["regionId"]} vs {rb}')

    # 2. read back, settings, refusals
    c = must("cue_list", {"track_id": lt})
    sl = {s["slot"]: s for s in c["tracks"][0]["slots"]}
    check("cue_list: two filled slots, both stopped", sorted(sl) == [0, 1] and all(s["state"] == "stopped" for s in sl.values()),
          json.dumps({k: v["state"] for k, v in sl.items()}))
    check("defaults: quantize bar, loop (follow again), oneshot",
          all(s["quantize"] == "bar" and s["followAction"] == "again" and s["launchStyle"] == "oneshot" for s in sl.values()))
    check("the track shows on the Cue page", c["tracks"][0]["cueVisible"] is True)
    call_all = must("cue_list")
    check("cue_list of every track lists the session tracks too", {"Drums", "Vocals", "Drums loops"} <= {t["name"] for t in call_all["tracks"]})
    r = must("cue_set_props", {"track_id": lt, "slot": 1, "follow_count": 2, "gain_db": -3})
    check("cue_set_props: follow count 2, gain -3 dB read back", r["followCount"] == 2 and abs(r["gainDb"] + 3) < 0.05, f'{r["followCount"]} {r["gainDb"]}')
    must("cue_set_props", {"track_id": lt, "slot": 1, "follow_count": 1, "gain_db": 0})
    refused("slot 16 is refused", "cue_set_clip", {"track_id": lt, "slot": 16, "file": paths[0]})
    refused("an unknown quantize is refused", "cue_set_props", {"track_id": lt, "slot": 0, "quantize": "3bars"})
    refused("region and file together are refused", "cue_set_clip", {"track_id": lt, "slot": 2, "file": paths[0], "region_id": rb})
    mid = os.path.join(loops, "x.mid")
    open(mid, "wb").write(b"MThd\x00\x00\x00\x06\x00\x00\x00\x01\x01\xe0")
    refused("a MIDI file in an audio slot is refused", "cue_set_clip", {"track_id": lt, "slot": 2, "file": mid})
    junk = os.path.join(loops, "not-audio.wav")      # no reader opens it: refused at once, not after the 60 s wait
    open(junk, "w").write("this is text, not audio\n" * 100)
    t0 = time.time()
    refused("a file no audio reader opens is refused", "cue_set_clip", {"track_id": lt, "slot": 2, "file": junk})
    t1 = time.time()
    must("cue_list", {"track_id": lt})
    t2 = time.time()
    check("... at once, and a cue_list right after answers at once", t1 - t0 < 2 and t2 - t1 < 2, f"{t1 - t0:.3f} s, then {t2 - t1:.3f} s")
    refused("launching an empty slot is refused", "cue_launch", {"track_id": lt, "slot": 5})
    refused("a bus has no cue slots", "cue_list", {"track_id": next(t["id"] for t in tl.get("tracks", tl) if t["name"] == "Master")})

    # remove the scratch region: the slot keeps its copy
    must("region_remove", {"region_id": rb})
    s1, _ = slot_of(lt, 1)
    check("slot 1 keeps its clip after the Arrangement region is removed", not s1["empty"])

    # 3. launch, switch on the bar
    must("transport_locate_sample", {"sample": 0})
    time.sleep(0.3)
    must("cue_launch", {"track_id": lt, "slot": 0})
    t0 = time.time()
    s0 = None
    while time.time() - t0 < 5:
        s0, c = slot_of(lt, 0)
        if s0["state"] == "running" and c["rolling"]:
            break
        time.sleep(0.02)
    check("cue_launch from a stopped transport: it rolls and slot 0 runs", s0["state"] == "running" and c["rolling"], s0["state"])
    st = start_of(s0, c["sample"])
    check("slot 0 started on bar 1 (sample 0)", abs(st) < 2048, f"{st:.0f}")
    loud = max(peak_db(lt) for _ in range(5) if time.sleep(0.1) is None)
    check("the loops track has signal while slot 0 plays", loud > -40, f"{loud:.1f} dB")

    # wait for the middle of its second bar (beat 2 of bar 2), then launch slot 1
    while True:
        c = must("cue_list", {"track_id": lt})
        if c["sample"] >= BAR + BAR // 4:
            break
        time.sleep(0.01)
    launched_at = c["sample"]
    must("cue_launch", {"track_id": lt, "slot": 1})
    s0, c = slot_of(lt, 0)
    s1 = next(s for s in c["tracks"][0]["slots"] if s["slot"] == 1)
    check("right after the launch: slot 0 waits to switch, slot 1 is queued",
          s0["state"] == "waiting_to_switch" and (s1["queued"] or s1["state"] == "waiting_to_start") and c["tracks"][0]["queuedSlot"] == 1,
          f'{s0["state"]} / {s1["state"]} queued={s1["queued"]}')
    next_bar = (launched_at // BAR + 1) * BAR
    t0 = time.time()
    while time.time() - t0 < 6:
        s1, c = slot_of(lt, 1)
        if s1["state"] == "running" and s1.get("positionFraction") is not None:
            break
        time.sleep(0.02)
    st = start_of(s1, c["sample"])
    check("slot 1 runs after the switch", s1["state"] == "running" and c["tracks"][0]["playingSlot"] == 1, s1["state"])
    check(f"slot 1 started on the next bar line (bar {next_bar // BAR + 1}, sample {next_bar})", abs(st - next_bar) < 2048,
          f"started at {st:.0f}, launched at {launched_at}")
    s0 = next(s for s in c["tracks"][0]["slots"] if s["slot"] == 0)
    check("slot 0 stopped at the switch", s0["state"] == "stopped", s0["state"])

    # 4. stop at the bar; scene launch; stop now; refused while exporting
    c = must("cue_list", {"track_id": lt})
    stop_at = c["sample"]
    must("cue_stop", {"track_id": lt})
    nb = (stop_at // BAR + 1) * BAR
    seen = None
    t0 = time.time()
    while time.time() - t0 < 6:
        c = must("cue_list", {"track_id": lt})
        if c["tracks"][0]["playingSlot"] == -1:
            seen = c["sample"]
            break
        time.sleep(0.01)
    check("cue_stop: the clip stops at the next bar line", seen is not None and nb - 1024 <= seen <= nb + 0.12 * SR,
          f"asked at {stop_at}, seen stopped at {seen}, bar line {nb}")
    q = 0.0                                           # the meter's peak falls back slowly (dB per second)
    t0 = time.time()
    while time.time() - t0 < 10 and q >= -60:
        time.sleep(0.25)
        q = peak_db(lt)
    check("the loops track is quiet after the stop", q < -60, f"{q:.1f} dB")
    must("scene_launch", {"scene": 0})
    t0 = time.time()
    while time.time() - t0 < 5:
        c = must("cue_list", {"track_id": lt})
        if c["tracks"][0]["playingSlot"] == 0:
            break
        time.sleep(0.02)
    check("scene_launch 0 starts slot 0", c["tracks"][0]["playingSlot"] == 0)
    must("cue_stop", {"now": True})
    time.sleep(0.2)
    c = must("cue_list", {"track_id": lt})
    check("cue_stop now:true (every track) stops it at once", c["tracks"][0]["playingSlot"] == -1)
    must("transport_stop")
    time.sleep(0.3)
    r, e = call("session_export_mix", {"path": os.path.join(sess, "export", "cue-guard.wav"), "format": "wav",
                                       "start_samples": 0, "end_samples": 20 * BAR, "wait_ms": 0}, 60)
    if e is None:
        refused("cue_launch while an export runs is refused (-32003)", "cue_launch", {"track_id": lt, "slot": 0}, -32003)
        jid = r.get("jobId") or r.get("job_id")
        t0 = time.time()
        while time.time() - t0 < 120:
            st_, _ = call("export_status", {"job_id": jid})
            if st_ and st_.get("state") not in ("running", "queued", None):
                break
            time.sleep(0.3)
    else:
        check("export for the guard check starts", False, e.get("message"))
    must("track_remove", {"track_id": sc, "confirm": True})

    # 5. A/B playlists (before the save: Ardour does not save an empty playlist no track uses)
    v = by["Vocals"]
    ab = must("ab_list", {"track_id": v})["tracks"][0]
    names = [p["name"] for p in ab["playlists"]]
    check("ab_list: the Vocals track has its playlist and the B one", len(ab["playlists"]) == 2 and "Vocals.B test" in names, names)
    a_pl = ab["activePlaylist"]["id"]
    must("transport_locate_sample", {"sample": 60 * SR})
    must("transport_play")
    time.sleep(1.0)
    va = max(peak_db(v) for _ in range(8) if time.sleep(0.1) is None)
    r = must("ab_use_playlist", {"track_id": v, "playlist_name": "Vocals.B test"})
    check("ab_use_playlist: Vocals plays the B playlist", r["changed"] and r["activePlaylist"]["name"] == "Vocals.B test")
    vb = 0.0                                          # the peak meter falls back slowly: wait for it
    t0 = time.time()
    while time.time() - t0 < 10 and vb >= -60:
        time.sleep(0.25)
        vb = peak_db(v)
    check("the B playlist (empty here) is what plays", va > -40 and vb < -60, f"A {va:.1f} dB, B {vb:.1f} dB")
    r = must("ab_use_playlist", {"track_id": v, "playlist_id": a_pl})
    time.sleep(0.8)
    va2 = max(peak_db(v) for _ in range(8) if time.sleep(0.1) is None)
    check("switched back: the original plays again", r["activePlaylist"]["id"] == a_pl and va2 > -40, f"{va2:.1f} dB")
    must("transport_stop")
    other = must("ab_list", {"track_id": by["Drums"]})["tracks"][0]["activePlaylist"]["id"]
    refused("another track's playlist is refused", "ab_use_playlist", {"track_id": v, "playlist_id": other})
    refused("no playlist given is refused", "ab_use_playlist", {"track_id": v})

    # 6. an unlaunched clip on a track with regions keeps its Arrangement playing; clearing the slot too
    d = by["Drums"]
    os.makedirs(os.path.join(sess, "export"), exist_ok=True)

    def bounce(tag):
        out = os.path.join(sess, "export", f"drums-{tag}.wav")
        b = must("track_bounce", {"track_id": d, "path": out, "start_samples": 20 * BAR, "end_samples": 22 * BAR,
                                  "wait_ms": 120000}, 180)
        if b.get("state") != "done" or not os.path.exists(out):
            check(f"bounce {tag} finished", False, json.dumps(b)[:300])
            return -200.0, None
        y, _ = sf.read(out, dtype="float32")
        pk = float(np.abs(y).max()) if y.size else 0.0
        return (20 * np.log10(pk) if pk > 0 else -200.0), y

    base_db, base = bounce("before")
    check("Drums bounce (bars 21-22) has its Arrangement audio", base_db > -30, f"{base_db:.1f} dB")
    must("cue_set_clip", {"track_id": d, "slot": 0, "file": paths[0], "show": False})
    clip_db, clip = bounce("with-clip")
    same_clip = base is not None and clip is not None and base.shape == clip.shape and float(np.abs(base - clip).max()) < 1e-4
    check("with a clip in slot 0 (not launched), the Drums bounce still has its Arrangement audio (sample for sample)",
          clip_db > -30 and same_clip, f"{clip_db:.1f} dB, same as before: {same_clip}")
    r = must("cue_set_clip", {"track_id": d, "slot": 0, "clear": True})
    check("cue_set_clip clear: Drums slot 0 is empty", r["empty"])
    back_db, back = bounce("cleared")
    same = base is not None and back is not None and base.shape == back.shape and float(np.abs(base - back).max()) < 1e-4
    check("after the clear, without reopening: the Drums bounce has the Arrangement audio (sample for sample)",
          back_db > -30 and same, f"{back_db:.1f} dB, same as before: {same}")

    # 7. save, reopen
    must("session_save")
    stop()
    start()
    tl = must("tracks_list")
    by = {t["name"]: t["id"] for t in tl.get("tracks", tl)}
    lt = by.get("Drums loops")
    c = must("cue_list", {"track_id": lt}) if lt else {"tracks": [{"slots": []}]}
    sl = {s["slot"]: s for s in c["tracks"][0]["slots"]}
    check("after save and reopen: both clips are in their slots", sorted(sl) == [0, 1] and sl[1]["name"] == "Loop B",
          json.dumps({k: v["name"] for k, v in sl.items()}))
    check("... with their settings (stretchable, 8 beats, loop)",
          sl.get(0, {}).get("stretchable") is True and abs(sl.get(1, {}).get("beats", 0) - 8) < 0.01 and sl.get(1, {}).get("followAction") == "again",
          json.dumps({k: [v.get("stretchable"), v.get("beats"), v.get("followAction")] for k, v in sl.items()}))

finally:
    stop()
    if not a.keep:
        shutil.rmtree(sess, ignore_errors=True)

print(f"\n{len(PASSES)} passed, {len(FAILS)} failed")
for f in FAILS:
    print("  FAIL", f)
sys.exit(len(FAILS))
