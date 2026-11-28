#!/usr/bin/env python3
"""Track MPE mode (plan step B3): track_get_mpe / track_set_mpe and what an MPE track does, on the silent backend.

  mpe_track_test.py [--engine hypnomix/engine/engine-dev] [--port 4946] --scratch DIR [--only NAME,...] [--keep]

Sessions have three MIDI tracks, Src, Mid and Rec (made by the engine), and MIDI files from the loopback harness's
spec writer (hypnomix/tests/mpe/mpe_smf.py). A track's output is tapped by recording it on another track: what
that track records is what an instrument on the upstream track would have received.

Checks, by name:
  tap         MPE on Src (Src -> Rec): the setup burst reaches Rec whole and in specification order at transport
              start and again after a locate, after the engine's controller replay (which skips the setup
              controllers and is sent once more after the burst); the setup recorded in Src's own clip is kept
              out of playback; the counter of sent bursts goes up
  capture     MPE on Mid (Src -> Mid -> Rec), Mid records: Mid's new source carries Discrete bend, pressure and
              CC 74 on all 16 channels; Mid's own setup is not in Mid's clip but reaches Rec
  glide_take  the loopback harness's glide scenario as a new take: Mid's take of a held note with one bend
              point plays back with no ramp
  refuse      the channel filter or force mode refuses MPE unless clear_channel_filter, undo and redo put both
              back, invalid arguments change nothing, resend, saved in the session, sent again at load, and a
              session with MPE and a filter loads with the filter cleared
  lua         MidiTrack:set_playback_channel_mode / set_capture_channel_mode refuse filter and force while MPE is
              on (Ardour's Lua interpreter, this tree's build; skipped when it is not built)
  plugin      adding an instrument sends the setup again; track_get_mpe names it and its MPE hint
<<<<<<< HEAD
  midnote_chase  starting playback inside held MPE notes sends each channel's chased bend, channel pressure and CC 74
                 ahead of its chased note-on (once per note); a plain track with MPE off gets just its note-on
=======
  stop_reset  transport stop on an MPE track re-centres bend and resets pressure (0) and CC 74 (64) on the zone's
              channels only; a track with MPE off receives none of them
>>>>>>> ad21c08cc9

Exit status: number of failed checks. No audio device, no MIDI device, no microphone. See hypnomix/MPE.md.
"""
import argparse, json, os, re, shutil, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
import mpe_smf, mpe_diff, mpe_engine  # noqa: E402
from mpe_engine import NAME, EngineError  # noqa: E402

PPQ = mpe_smf.PPQ
BAR = 4 * PPQ
SR = 48000
SPB = SR // 2                     # samples per beat at 120 BPM
ZONE = {"zone": "lower", "members": 15, "member_range": 48, "global_range": 2}
MIDDIR = os.path.join("interchange", NAME, "midifiles")


class Checks:
    def __init__(self):
        self.n_fail, self.n_ok, self.lines = 0, 0, []

    def ok(self, cond, what, detail=""):
        if cond:
            self.n_ok += 1
        else:
            self.n_fail += 1
        line = ("ok    " if cond else "FAIL  ") + what + (("  [" + detail + "]") if detail else "")
        print("   " + line, flush=True)
        self.lines.append(line)
        return cond


def burst_bytes(spec=ZONE):
    return [m for _, m in mpe_smf.setup_events(spec, 0)]


def find_bursts(ev, burst):
    """Ticks at which the whole burst appears, contiguous, in order, at one tick."""
    out, n, i = [], len(burst), 0
    ms = [m for _, m in ev]
    while i + n <= len(ev):
        if ms[i:i + n] == burst and ev[i][0] == ev[i + n - 1][0]:
            out.append(ev[i][0])
            i += n
        else:
            i += 1
    return out


def strip_bursts(ev, burst):
    """The events with every whole burst taken out."""
    out, n, i = [], len(burst), 0
    ms = [m for _, m in ev]
    while i < len(ev):
        if ms[i:i + n] == burst and i + n <= len(ev) and ev[i][0] == ev[i + n - 1][0]:
            i += n
            continue
        out.append(ev[i])
        i += 1
    return out


def setup_cc(m):
    return (m[0] & 0xF0) == 0xB0 and (m[1] in (6, 38, 96, 97, 98, 99, 100, 101, 121))


def make_base(eng, base):
    if os.path.exists(base):
        shutil.rmtree(base)
    os.makedirs(os.path.dirname(base), exist_ok=True)
    eng.start(["--new", "--rate", str(SR), base, NAME])
    try:
        for n in ("Src", "Mid", "Rec"):
            eng.call("tracks_add", {"type": "midi", "name": n, "count": 1})
        ids = mpe_engine.tracks(eng)
        if not all(n in ids for n in ("Src", "Mid", "Rec")):
            raise EngineError("tracks_add did not make Src, Mid and Rec: %r" % ids)
        eng.call("session_save")
    finally:
        eng.stop()


def snap(dest):
    return os.path.join(dest, NAME + ".ardour")


def edit(dest, fn):
    p = snap(dest)
    x = open(p).read()
    y = fn(x)
    open(p, "w").write(y)


def connect(x, src, dst):
    """SRC's MIDI out feeds DST's MIDI in (and nothing else)."""
    x, k = re.subn(r'<Port name="%s/midi_out 1" type="midi" direction="Output"(?:/>|>.*?</Port>)' % src,
                   '<Port name="%s/midi_out 1" type="midi" direction="Output"><Connection other="%s/midi_in 1"/></Port>'
                   % (src, dst), x, flags=re.S)
    if k != 1:
        raise EngineError("cannot find %s/midi_out 1" % src)
    return x


def route_open_tag(x, name):
    m = re.search(r'<Route [^>]*?name="%s"[^>]*>' % re.escape(name), x)
    if not m:
        raise EngineError("no route " + name)
    return m


def add_route_child(x, name, child):
    m = route_open_tag(x, name)
    return x[:m.end()] + child + x[m.end():]


def set_route_attr(x, name, attr, value):
    m = route_open_tag(x, name)
    tag = m.group(0)
    if re.search(r'\s%s="[^"]*"' % attr, tag):
        tag2 = re.sub(r'(\s%s=")[^"]*"' % attr, lambda mm: mm.group(1) + value + '"', tag)
    else:
        tag2 = tag[:-1] + ' %s="%s">' % (attr, value)
    return x[:m.start()] + tag2 + x[m.end():]


def midifiles(dest):
    d = os.path.join(dest, MIDDIR)
    return {f: os.path.getmtime(os.path.join(d, f)) for f in os.listdir(d) if f.lower().endswith(".mid")} \
        if os.path.isdir(d) else {}


def new_files(before, after, prefix):
    pat = re.compile(r"(^|_)%s-\d+\.mid$" % re.escape(prefix))     # "Rec-1.mid", or "Take1_Rec-1.mid" (takes on)
    return sorted([f for f in after if f not in before and pat.search(f)], key=lambda f: after[f])


def read_events(dest, f):
    ppq, ev = mpe_smf.read(os.path.join(dest, MIDDIR, f))
    sc = PPQ / float(ppq)
    return [(int(round(t * sc)), m) for t, m in ev]


def mpe(eng, tid):
    return eng.call("track_get_mpe", {"track_id": tid})


def set_mpe(eng, tid, **kw):
    a = {"track_id": tid}
    a.update(kw)
    return eng.call("track_set_mpe", a)


def call_err(eng, name, args):
    """The error text of a call expected to fail, or None if it succeeded."""
    try:
        eng.call(name, args)
        return None
    except EngineError as e:
        return str(e)


def record(eng, ids, arm, secs, mid_action=None):
    for n in arm:
        eng.call("track_set_rec_enable", {"id": ids[n], "value": True})
    eng.call("transport_locate_sample", {"sample": 0})
    eng.call("transport_set_record_enable", {"enabled": True})
    time.sleep(0.5)
    eng.call("transport_play")
    if mid_action:
        t, fn = mid_action
        time.sleep(t)
        fn()
        time.sleep(max(0.0, secs - t))
    else:
        time.sleep(secs)
    eng.call("transport_stop")
    eng.call("transport_set_record_enable", {"enabled": False})
    for n in arm:
        eng.call("track_set_rec_enable", {"id": ids[n], "value": False})
    time.sleep(0.3)


def prepared(base, scratch, name, spec, region_at, discrete):
    d = os.path.join(scratch, name, NAME)
    mid = os.path.join(scratch, name + ".mid")
    written = mpe_smf.write(mid, spec)
    mpe_engine.prepare(base, d, mid, spec["end"], region_at, discrete)   # Src gets the region, Src -> Rec
    return d, written


def note(ch, key, on, off, bend=0.0, **kw):
    n = {"ch": ch, "key": key, "vel": 90 + ch, "on": on, "off": off, "bend": bend, "slide": 40 + ch, "pressure": 0}
    n.update(kw)
    return n


# ------------------------------------------------------------------------------------------------- checks

# ---- the tap: a test-only Lua DSP plug-in that prints every MIDI event it receives (it sits where the instrument
# would, so what it prints is what an instrument on the track gets, in buffer order); the engine runs with --verbose
# so the prints reach its log. Recording the output on another track cannot show this: a recorded clip keeps one
# value per controller per tick and sorts same-tick controllers (plan step B4), and a locate is refused while
# recording.

TAP_NAME = "HypnoMix MPE Tap"
TAP_LUA = '''ardour { ["type"] = "dsp", name = "%s", category = "Utility", license = "GPLv2", author = "HypnoMix tests",
  description = [[test only: prints every MIDI event it receives]] }
function dsp_ioconfig () return { { midi_in = 1, midi_out = 1, audio_in = -1, audio_out = -1 }, } end
function dsp_configure (ins, outs) n_out = outs end
local n = 0
function dsp_runmap (bufs, in_map, out_map, n_samples, offset)
  ARDOUR.DSP.process_map (bufs, n_out, in_map, out_map, n_samples, offset)
  local ib = in_map:get (ARDOUR.DataType ("midi"), 0)
  if ib ~= ARDOUR.ChanMapping.Invalid then
    local pos = Session:transport_sample ()
    for _, e in pairs (bufs:get_midi (ib):table ()) do
      local a = e:buffer ():get_table (e:size ())
      local s = ""
      for i = 1, e:size () do s = s .. string.format ("%%02x", a[i]) end
      n = n + 1
      print (string.format ("MPETAP %%d %%d %%d %%s", n, pos, e:time (), s))
    end
  end
end
''' % TAP_NAME


def install_tap(home):
    d = os.path.join(home, "Library", "Preferences", "Hypnomix9", "scripts")
    os.makedirs(d, exist_ok=True)
    open(os.path.join(d, "hx_mpe_tap.lua"), "w").write(TAP_LUA)


def add_tap(eng, tid):
    pl = eng.call("plugin_list_available", {"search": TAP_NAME, "includeInternal": True})
    p = [x for x in pl.get("plugins", []) if x.get("name") == TAP_NAME]
    if not p:
        raise EngineError("the tap script was not found by the engine")
    eng.call("plugin_add_by_plugin_id", {"id": tid, "pluginId": p[0]["pluginId"]})


def wait_rolled_to(eng, sample, timeout=15.0):
    """Wait until the transport has played past SAMPLE (by its own position, not the wall clock: the Dummy
    backend can run slower than real time on a loaded machine, about 0.75x was seen). Returns the position."""
    t0, pos = time.time(), 0
    while time.time() - t0 < timeout:
        pos = int(eng.call("transport_get_state").get("sample", 0))
        if pos >= sample:
            break
        time.sleep(0.1)
    time.sleep(0.3)                                       # the tap's prints reach the log
    return pos


def log_mark(eng):
    return os.path.getsize(eng.log)


def tap_events(eng, since=0):
    """[(transport sample of the cycle, offset, bytes)] printed by the tap after byte offset SINCE of the log."""
    with open(eng.log, "rb") as f:
        f.seek(since)
        txt = f.read().decode("utf-8", "replace")
    out = []
    for m in re.finditer(r"MPETAP \d+ (-?\d+) (-?\d+) ([0-9a-f]+)", txt):
        out.append((int(m.group(1)), int(m.group(2)), bytes.fromhex(m.group(3))))
    return out


def as_ev(tev):
    """tap events as (tick on the timeline at 120 BPM, bytes), for the diff"""
    return [(int(round((p + o) * PPQ / SPB)), m) for p, o, m in tev]


def find_runs(ms, run):
    """indexes where the message list RUN appears whole and in order in MS"""
    n, out, i = len(run), [], 0
    while i + n <= len(ms):
        if ms[i:i + n] == run:
            out.append(i)
            i += n
        else:
            i += 1
    return out


def t_tap(eng, base, scratch, C):
    # a clip with its own setup burst (at tick 240; its own setup is kept out of playback on an MPE track) and one
    # held note with an initial bend of -1 (Discrete, so the replayed value at a locate is exact)
    spec = dict(ZONE, setup_tick=PPQ // 8, end=3 * BAR, notes=[note(2, 60, PPQ, 6 * PPQ, -1.0)])
    d, written = prepared(base, scratch, "tap", spec, BAR, True)
    # two of Src's MIDI controls exist (as after a controller was touched): CC 100 on channel 1 (a setup
    # controller: the locate replay must skip it) and the bend on channel 2 (replayed at a locate, and sent once
    # more after the burst, since the burst starts with reset all controllers)
    edit(d, lambda x: add_route_child(add_route_child(x, "Src",
         '<Controllable name="midicc-0-100" id="990301" flags="" value="0"/>'),
         "Src", '<Controllable name="midi-pitch-bender-1" id="990302" flags="" value="8192"/>'))
    eng.start(["--verbose", snap(d)])
    burst = burst_bytes(spec)
    want = mpe_smf.bend14(-1.0, 48)
    bend = bytes([0xE1, want & 0x7F, want >> 7])
    try:
        ids = mpe_engine.tracks(eng)
        sid = ids["Src"]
        add_tap(eng, sid)
        g0 = mpe(eng, sid)
        C.ok(g0["on"] is False and g0["zone"] == "off" and g0["memberChannels"] == [] and g0["setupsSent"] == 0,
             "tap: get_mpe on a new track: off, nothing sent", json.dumps(g0)[:200])
        time.sleep(0.3)
        m0 = log_mark(eng)
        r = set_mpe(eng, sid, zone="lower")
        C.ok(r["changed"] and r["on"] and r["members"] == 15 and r["memberBendRange"] == 48 and r["globalBendRange"] == 2
             and r["globalChannel"] == 1 and r["memberChannels"] == list(range(2, 17)) and r["undoable"]
             and r["recordedSetupFiltered"] and r["setupQueued"], "tap: set_mpe lower (defaults 15, 48, 2)",
             json.dumps(r)[:300])
        time.sleep(0.4)
        ms = [m for _, _, m in tap_events(eng, m0)]
        C.ok(ms == burst, "tap: on the change the instrument gets exactly the setup, whole and in specification order "
             "(reset, RPN 6, RPN 0 on the global and the 15 members: %d messages)" % len(burst),
             "%d messages: %s" % (len(ms), " ".join(m.hex() for m in ms[:10])))
        s = mpe(eng, sid)["setupsSent"]
        # transport start
        m1 = log_mark(eng)
        eng.call("transport_play")
        pos1 = wait_rolled_to(eng, int(3.1 * SR))         # past the clip's own setup (2.06 s) and the note-on (2.5 s)
        t1 = tap_events(eng, m1)
        ms1 = [m for _, _, m in t1]
        st = find_runs(ms1, burst)
        C.ok(len(st) == 1 and st[0] == 0, "tap: transport start: the setup first, once", "runs at %s" % st)
        rest = [m for i, m in enumerate(ms1) if not any(k <= i < k + len(burst) for k in st)]
        stray = [m.hex() for m in rest if setup_cc(m)]
        C.ok(not stray, "tap: the clip's own setup is kept out of playback",
             "stray %s" % stray[:6])
        C.ok(bytes.fromhex("913c5c") in rest, "tap: the clip's note still plays (channel 2, key 60)",
             "transport at sample %d when read" % pos1)
        # locate while rolling, then while stopped, both inside the held note
        for label, stop_first, to in (("rolling", False, 168000), ("stopped", True, 156000)):
            if stop_first:
                eng.call("transport_stop")
                time.sleep(0.4)
            s_before = mpe(eng, sid)["setupsSent"]
            mk = log_mark(eng)
            eng.call("transport_locate_sample", {"sample": to})
            time.sleep(0.6)
            s_after = mpe(eng, sid)["setupsSent"]
            msl = [m for _, _, m in tap_events(eng, mk)]
            runs = find_runs(msl, burst)
            around = [(msl[k - 1] if k else b"", msl[k + len(burst)] if k + len(burst) < len(msl) else b"") for k in runs]
            pre = [m for m in msl[:runs[0]]] if runs else msl
            C.ok(len(runs) >= 1 and s_after > s_before, "tap: locate while %s: the setup is sent again, whole and in "
                 "order" % label, "runs %s, setupsSent %d -> %d" % (runs, s_before, s_after))
            C.ok(bool(runs) and bend in pre and around[0][1] == bend and not [m for m in pre if setup_cc(m)],
                 "tap: locate while %s: the controller replay comes first (bend ch2 %d, CC 100 skipped), then the "
                 "setup, then the replayed bend again" % (label, want),
                 "before the burst: %s; right after: %s" % (" ".join(m.hex() for m in pre[-4:]),
                                                           around[0][1].hex() if around else "-"))
        eng.call("transport_stop")
        time.sleep(0.3)
    finally:
        eng.stop()


def t_capture_and_glide(eng, base, scratch, C):
    # the loopback harness's glide scenario: one held note, a single initial bend of -1, reset after the note-off
    spec = dict(ZONE, setup_tick=None, end=2 * BAR, notes=[note(2, 60, PPQ // 2, 3 * PPQ, -1.0)])
    d, written = prepared(base, scratch, "capture", spec, BAR, True)
    edit(d, lambda x: connect(connect(x, "Src", "Mid"), "Mid", "Rec"))
    before = midifiles(d)
    secs = (BAR + spec["end"]) / PPQ * 0.5 + 1.0
    burst = burst_bytes(spec)
    eng.start(["--verbose", snap(d)])
    try:
        ids = mpe_engine.tracks(eng)
        add_tap(eng, ids["Mid"])
        set_mpe(eng, ids["Mid"], zone="lower")
        time.sleep(0.3)
        m1 = log_mark(eng)
        record(eng, ids, ["Mid"], secs)
        t1 = [m for _, _, m in tap_events(eng, m1)]
        eng.call("session_save")
        mid_take = new_files(before, midifiles(d), "Mid")
        # phase 2: Src's region off the timeline; Mid plays its new take to its instrument (the tap)
        eng.call("region_remove", {"region_id": str(mpe_engine.REG_ID)})
        eng.call("transport_locate_sample", {"sample": 0})
        time.sleep(0.5)
        m2 = log_mark(eng)
        eng.call("transport_play")
        time.sleep(secs)
        eng.call("transport_stop")
        time.sleep(0.3)
        t2 = tap_events(eng, m2)
    finally:
        eng.stop()
    C.ok(len(find_runs(t1, burst)) >= 1 and find_runs(t1, burst)[0] == 0, "capture: while Mid records, its "
         "instrument gets the setup at transport start", "runs %s" % find_runs(t1, burst))
    if not C.ok(bool(mid_take), "capture: Mid recorded", ",".join(mid_take)):
        return
    # every new source of Mid's in the session file: Discrete bend, pressure, CC 74 on all 16 channels
    x = open(snap(d)).read()
    want = ["midi-pitch-bender-%d" % c for c in range(16)] + ["midi-channel-pressure-%d" % c for c in range(16)] + \
           ["midicc-%d-74" % c for c in range(16)]
    bad, found = {}, []
    for f in mid_take:                                    # the files the session uses (empty spares are not saved)
        m = re.search(r'<Source name="%s"[^>]*?(?:/>|>(.*?)</Source>)' % re.escape(f), x, flags=re.S)
        if not m:
            continue
        found.append(f)
        styles = dict(re.findall(r'<InterpolationStyle parameter="([^"]+)" style="([^"]+)"/>', m.group(1) or ""))
        miss = [p for p in want if styles.get(p) != "Discrete"]
        if miss:
            bad[f] = "%d of 48 not Discrete, e.g. %s" % (len(miss), miss[:3])
    C.ok(found and not bad, "capture: Mid's new source(s) carry Discrete bend, pressure and CC 74 on all 16 channels",
         "%s; %s" % (found, bad or "all 48 Discrete"))
    allev = []
    for f in mid_take:
        try:
            allev += read_events(d, f)
        except (OSError, ValueError):
            pass
    C.ok(allev and not [m for _, m in allev if setup_cc(m)], "capture: the setup the engine sent is not in Mid's "
         "recorded clip", "%d events, %d setup messages" % (len(allev), len([m for _, m in allev if setup_cc(m)])))
    # glide_take: what Mid's instrument got from its new take, against the written file (the setup bursts out)
    # (and the engine's own stop messages: sustain off and all notes off on every channel, plus on an MPE track
    # bend centre, pressure 0 and CC 74 = 64 in the same tap cycle as the stop's CC 123s). The stop messages are
    # taken out first: a burst the engine sends at a stop shares one buffer with them and arrives interleaved,
    # channel by channel, so it is found whole only without them (otherwise 68 "extra" setup events, now and then)
    stop_pos = {p for p, _, m in t2 if (m[0] & 0xF0) == 0xB0 and (m[1], m[2]) == (123, 0)}

    def _is_stop_msg(p, m):
        if (m[0] & 0xF0) == 0xB0 and (m[1], m[2]) in ((64, 0), (123, 0)):
            return True
        if p in stop_pos:
            st = m[0] & 0xF0
            if (st == 0xE0 and m[1:] == b"\x00\x40") or (st == 0xD0 and m[1:] == b"\x00") \
                    or (st == 0xB0 and m[1:] == b"\x4a\x40"):
                return True
        return False

    ev2 = strip_bursts(as_ev([(p, o, m) for p, o, m in t2 if not _is_stop_msg(p, m)]), burst)
    res = mpe_diff.compare(written, BAR, PPQ, ev2, global_ch=1)
    C.ok(res["ok"], "glide_take: the loopback harness's glide scenario as a new take on an MPE track plays back "
         "1:1, no ramp", "written %s, played %s, glide events %s, tags %s %s"
         % (res["written"], res["recorded"], res["glide_events"], res["tags"], res["examples"][:2]))


def t_refuse(eng, base, scratch, C):
    d = os.path.join(scratch, "refuse", NAME)
    shutil.copytree(base, d)
    # Rec filters to channel 1 on playback and forces channel 1 on capture
    edit(d, lambda x: set_route_attr(set_route_attr(set_route_attr(set_route_attr(x, "Rec",
         "playback-channel-mode", "FilterChannels"), "Rec", "playback-channel-mask", "0x1"),
         "Rec", "capture-channel-mode", "ForceChannel"), "Rec", "capture-channel-mask", "0x1"))
    eng.start([snap(d)])
    try:
        ids = mpe_engine.tracks(eng)
        rid = ids["Rec"]
        g = mpe(eng, rid)
        C.ok(g["playbackChannelMode"] == "filter" and g["captureChannelMode"] == "force", "refuse: the session's "
             "filter and force modes are loaded", "%s %s" % (g["playbackChannelMode"], g["captureChannelMode"]))
        e = call_err(eng, "track_set_mpe", {"track_id": rid, "zone": "lower"})
        C.ok(e is not None and "clear_channel_filter" in e, "refuse: MPE refused on a track with a channel filter",
             (e or "succeeded")[:160])
        g = mpe(eng, rid)
        C.ok(not g["on"] and g["playbackChannelMode"] == "filter", "refuse: nothing changed")
        r = set_mpe(eng, rid, zone="upper", members=7, member_bend_range=24, global_bend_range=12,
                    clear_channel_filter=True)
        C.ok(r["on"] and r["channelModesCleared"] and r["playbackChannelMode"] == "all" and r["captureChannelMode"] == "all"
             and r["globalChannel"] == 16 and r["memberChannels"] == list(range(15, 8, -1)) and r["memberBendRange"] == 24
             and r["globalBendRange"] == 12, "refuse: clear_channel_filter: MPE on (upper, 7 members, 24/12), both "
             "modes back to all", json.dumps(r)[:300])
        u = eng.call("session_undo")
        g = mpe(eng, rid)
        C.ok(not g["on"] and g["playbackChannelMode"] == "filter" and g["captureChannelMode"] == "force",
             "refuse: undo: MPE off, filter and force back", "%s %s %s; %s" % (g["zone"], g["playbackChannelMode"],
                                                                          g["captureChannelMode"], u.get("nextRedo")))
        eng.call("session_redo")
        g = mpe(eng, rid)
        C.ok(g["on"] and g["zone"] == "upper" and g["members"] == 7 and g["playbackChannelMode"] == "all",
             "refuse: redo: MPE on again, modes all", "%s %s" % (g["zone"], g["playbackChannelMode"]))
        bad_calls = [
            ({"track_id": rid, "zone": "middle"}, "zone"),
            ({"track_id": rid, "zone": "lower", "members": 0}, "members"),
            ({"track_id": rid, "zone": "lower", "members": 16}, "members"),
            ({"track_id": rid, "zone": "lower", "members": 2.5}, "members"),
            ({"track_id": rid, "zone": "lower", "member_bend_range": 97}, "member_bend_range"),
            ({"track_id": rid, "zone": "lower", "global_bend_range": -1}, "global_bend_range"),
            ({"track_id": rid, "zone": "off", "members": 4}, "members"),
            ({"track_id": rid, "zone": "lower", "colour": "red"}, "Unknown argument"),
            ({"track_id": rid, "zone": "lower", "resend": "maybe"}, "resend"),
            ({"zone": "lower"}, "track_id"),
            ({"track_id": "999999999", "zone": "lower"}, "not found"),
        ]
        for args, want in bad_calls:
            e = call_err(eng, "track_set_mpe", args)
            C.ok(e is not None and want.lower() in e.lower(), "refuse: invalid track_set_mpe %s" % json.dumps(args)[:90],
                 (e or "succeeded")[:140])
        e = call_err(eng, "track_get_mpe", {"track_id": rid, "x": 1})
        C.ok(e is not None and "Unknown argument" in e, "refuse: track_get_mpe takes only track_id", (e or "")[:100])
        g2 = mpe(eng, rid)
        C.ok(g2["zone"] == "upper" and g2["members"] == 7, "refuse: the invalid calls changed nothing")
        eng.call("buses_add", {"name": "Bus", "count": 1})
        tl = eng.call("tracks_list")
        bid = next((t["id"] for t in tl.get("tracks", tl) if str(t.get("name", "")).startswith("Bus")), None)
        if C.ok(bid is not None, "refuse: a bus was added for the next check", json.dumps(tl)[:200]):
            e = call_err(eng, "track_get_mpe", {"track_id": bid})
            C.ok(e is not None and "not a MIDI track" in e, "refuse: a bus is not a MIDI track", (e or "")[:100])
        time.sleep(0.5)
        s0 = mpe(eng, rid)["setupsSent"]
        r = set_mpe(eng, rid, zone="upper", resend=True)
        time.sleep(0.3)
        s1 = mpe(eng, rid)["setupsSent"]
        C.ok(not r["changed"] and r["setupQueued"] and not r["undoable"] and s1 == s0 + 1,
             "refuse: unchanged + resend: no undo step, the setup is sent once more", "setupsSent %d -> %d" % (s0, s1))
        eng.call("session_save")
    finally:
        eng.stop()
    x = open(snap(d)).read()
    m = route_open_tag(x, "Rec")
    end = x.find("</Route>", m.end())
    node = re.search(r'<MPE [^>]*/>', x[m.end():end])
    C.ok(node and 'zone="upper"' in node.group(0) and 'members="7"' in node.group(0)
         and 'member-bend-range="24"' in node.group(0) and 'global-bend-range="12"' in node.group(0),
         "refuse: the setting is saved in the session (<MPE> under the route)", node.group(0) if node else "none")
    # clearing the filter for MPE sets the masks back to all 16 channels too (the playback mask is also the mute
    # mask: all-notes-off and sustain off go only to the channels in it); undo puts the old masks back (above)
    C.ok('playback-channel-mask="0xffff"' in m.group(0) and 'capture-channel-mask="0xffff"' in m.group(0),
         "refuse: clear_channel_filter also sets both channel masks back to all channels",
         " ".join(re.findall(r'\w+-channel-mask="[^"]*"', m.group(0))))
    # a hand-edited session: MPE on Src and a playback filter on Src: loads with the filter cleared
    edit(d, lambda x: add_route_child(set_route_attr(x, "Src", "playback-channel-mode", "FilterChannels"), "Src",
                                      '<MPE zone="lower" members="15" member-bend-range="48" global-bend-range="2"/>'))
    eng.start([snap(d)])
    try:
        ids = mpe_engine.tracks(eng)
        time.sleep(0.5)
        g = mpe(eng, ids["Rec"])
        C.ok(g["on"] and g["zone"] == "upper" and g["setupsSent"] >= 1, "refuse: reopened: MPE on, and the setup "
             "was sent at session start", "%s setupsSent %s" % (g["zone"], g["setupsSent"]))
        s = mpe(eng, ids["Src"])
        C.ok(s["on"] and s["playbackChannelMode"] == "all", "refuse: a session with MPE and a filter on one track "
             "loads with MPE on and the filter cleared", "%s %s" % (s["zone"], s["playbackChannelMode"]))
        eng.call("session_save")
    finally:
        eng.stop()
    return d


LUA = r'''
local dir, name = os.getenv ("HM_DIR"), os.getenv ("HM_NAME")
AudioEngine:set_backend ("None (Dummy)", "", "")
AudioEngine:start (false)
local s = load_session (dir, name)
if not s then print ("E no session") return end
for _, n in ipairs ({"Rec", "Mid"}) do
  local t = Session:route_by_name (n):to_track ():to_midi_track ()
  t:set_playback_channel_mode (ARDOUR.ChannelMode.FilterChannels, 1)
  t:set_capture_channel_mode (ARDOUR.ChannelMode.ForceChannel, 1)
  print (string.format ("R %s pb=%d cap=%d", n, t:get_playback_channel_mode (), t:get_capture_channel_mode ()))
end
close_session ()
print ("OK")
'''


def t_lua(scratch, d, C):
    lua = os.path.join(TOP, "build", "luasession", "luasession")
    if not (d and os.path.exists(lua) and os.path.exists(os.path.join(TOP, "build", "gtk2_ardour", "ardev_common_waf.sh"))):
        print("   skip  lua: no luasession in this tree's build (or no session from refuse)")
        return
    script = os.path.join(scratch, "mpe_lua.lua")
    open(script, "w").write(LUA)
    home = os.path.join(scratch, "lua-home")
    os.makedirs(home, exist_ok=True)
    env = dict(os.environ, HM_DIR=d, HM_NAME=NAME, HOME=home, XDG_CONFIG_HOME=os.path.join(home, ".config"))
    p = subprocess.run(["sh", "-c", 'TOP="$0"; . "$TOP/build/gtk2_ardour/ardev_common_waf.sh"; exec "$TOP/build/luasession/luasession" "$@"',
                        TOP, script], env=env, capture_output=True, text=True, timeout=240)
    out = p.stdout + p.stderr
    got = dict(re.findall(r"R (\w+) (pb=\d+ cap=\d+)", out))
    # Rec has MPE on (upper, from refuse): refused, stays all/all (0); Mid has MPE off: the modes are taken
    C.ok(got.get("Rec") == "pb=0 cap=0", "lua: on an MPE track the filter and force modes are refused", got.get("Rec", out[-300:]))
    C.ok(got.get("Mid") == "pb=1 cap=2", "lua: on a track without MPE they are taken (control)", got.get("Mid", ""))
    C.ok("MPE is on: the playback channel filter" in out, "lua: the refusal is logged with its reason")


def t_plugin(eng, base, scratch, C):
    d = os.path.join(scratch, "plugin", NAME)
    shutil.copytree(base, d)
    eng.start([snap(d)])
    try:
        ids = mpe_engine.tracks(eng)
        sid = ids["Src"]
        set_mpe(eng, sid, zone="lower")
        av = eng.call("plugin_list_available")
        plugs = av.get("plugins", av) if isinstance(av, dict) else av
        inst = [p for p in plugs if p.get("isInstrument")]
        pick = None
        for want in ("DLSMusicDevice", "AUSampler", "Reasonable", "General MIDI"):
            pick = next((p for p in inst if want.lower() in json.dumps(p).lower()), None)
            if pick:
                break
        pick = pick or (inst[0] if inst else None)
        if not C.ok(pick is not None, "plugin: an instrument plug-in is available", "%d instruments" % len(inst)):
            return
        time.sleep(0.3)
        s0 = mpe(eng, sid)["setupsSent"]
        pid = pick.get("pluginId") or pick.get("id") or pick.get("plugin_id")
        print("       adding %s (%s)" % (pick.get("name"), pick.get("typeLabel")))
        eng.call("plugin_add_by_plugin_id", {"id": sid, "pluginId": pid}, timeout=120)
        time.sleep(0.5)
        g = mpe(eng, sid)
        C.ok(g["setupsSent"] > s0, "plugin: adding %s sent the setup again" % pick.get("name"),
             "setupsSent %d -> %d" % (s0, g["setupsSent"]))
        inst_info = g.get("instrument") or {}
        C.ok(bool(inst_info.get("name")) and "hint" in inst_info, "plugin: track_get_mpe names the instrument and "
             "gives a hint", json.dumps(inst_info))
        print("       instrument: %s" % json.dumps(inst_info))
        # a MIDI region made on the MPE track gets the Discrete styles too
        rg = eng.call("midi_region_add_samples", {"trackId": sid, "name": "mpe-made", "startSample": 0, "endSample": SR})
        eng.call("session_save")
    finally:
        eng.stop()
    x = open(snap(d)).read()
    srcs = re.findall(r'<Source name="([^"]*)"[^>]*?type="midi"[^>]*?(?:/>|>(.*?)</Source>)', x, flags=re.S)
    made = [(n, body) for n, body in srcs if re.search(r"(^|_)Src-\d+\.mid$", n)]
    ok = [n for n, body in made if len([1 for st in re.findall(r'style="Discrete"', body or "")]) >= 48]
    C.ok(bool(ok), "plugin: a MIDI region created on the MPE track (midi_region_add_samples) has Discrete bend, "
         "pressure and CC 74 on all 16 channels", "sources %s, with all 48: %s" % ([n for n, _ in made], ok))


def t_midnote_chase(eng, base, scratch, C):
    # (a) MPE on: one held note per member channel (ch 2, 3, 4), each with non-zero bend, pressure and CC 74
    notes = [
        note(2, 60, PPQ, 6 * PPQ, -1.0, slide=42, pressure=45),
        note(3, 64, PPQ, 6 * PPQ,  2.0, slide=68, pressure=70),
        note(4, 67, PPQ, 6 * PPQ, -3.5, slide=100, pressure=95),
    ]
    spec = dict(ZONE, setup_tick=None, end=3 * BAR, notes=notes)
    d, _ = prepared(base, scratch, "midnote_chase", spec, BAR, True)
    # hand-add a Controllable for ch 2's bend so the locate replay also runs (harmless duplicate at end of cycle)
    edit(d, lambda x: add_route_child(x, "Src",
         '<Controllable name="midi-pitch-bender-1" id="990310" flags="" value="8192"/>'))
    eng.start(["--verbose", snap(d)])
    try:
        ids = mpe_engine.tracks(eng)
        sid = ids["Src"]
        add_tap(eng, sid)
        set_mpe(eng, sid, zone="lower")
        time.sleep(0.4)
        # locate inside the held notes (region at BAR=96000, notes at BAR+PPQ=120000 .. BAR+6*PPQ=240000)
        eng.call("transport_locate_sample", {"sample": 156000})
        time.sleep(0.5)
        mk = log_mark(eng)
        eng.call("transport_play")
        wait_rolled_to(eng, 180000)
        eng.call("transport_stop")
        time.sleep(0.3)
        tev = tap_events(eng, mk)
    finally:
        eng.stop()
    ms = [m for _, _, m in tev]
    all_ok, bad = True, []
    for n in notes:
        ch0 = n["ch"] - 1
        note_on = bytes([0x90 | ch0, n["key"], n["vel"]])
        w = mpe_smf.bend14(n["bend"], 48)
        bend = bytes([0xE0 | ch0, w & 0x7F, w >> 7])
        pres = bytes([0xD0 | ch0, n["pressure"]])
        cc74 = bytes([0xB0 | ch0, 74, n["slide"]])
        nidxs = [i for i, m in enumerate(ms) if m == note_on]
        if len(nidxs) != 1:
            all_ok = False
            bad.append("ch%d: note-on count=%d" % (n["ch"], len(nidxs)))
            continue
        ni = nidxs[0]
        pre = ms[:ni]
        miss = [lbl for lbl, msg in (("bend", bend), ("pressure", pres), ("cc74", cc74)) if msg not in pre]
        if miss:
            all_ok = False
            bad.append("ch%d: missing before note-on: %s" % (n["ch"], ",".join(miss)))
    C.ok(all_ok, "midnote_chase: MPE on: every member channel gets bend, pressure and CC 74 before its chased note-on, "
         "and no chased note twice", "; ".join(bad) if bad else "%d channels verified, %d tap events" % (len(notes), len(ms)))

    # (b) MPE off: an ordinary note (no controllers) gets just its note-on
    d2 = os.path.join(scratch, "midnote_chase_plain", NAME)
    mid2 = os.path.join(scratch, "midnote_chase_plain.mid")
    plain_note = bytes([0x90, 60, 90])
    open(mid2, "wb").write(mpe_smf.smf_bytes([(PPQ, plain_note), (6 * PPQ, bytes([0x80, 60, 64]))], 3 * BAR))
    mpe_engine.prepare(base, d2, mid2, 3 * BAR, BAR, True)
    eng.start(["--verbose", snap(d2)])
    try:
        ids = mpe_engine.tracks(eng)
        sid = ids["Src"]
        add_tap(eng, sid)
        time.sleep(0.3)
        eng.call("transport_locate_sample", {"sample": 156000})
        time.sleep(0.5)
        mk = log_mark(eng)
        eng.call("transport_play")
        wait_rolled_to(eng, 180000)
        eng.call("transport_stop")
        time.sleep(0.3)
        tev2 = tap_events(eng, mk)
    finally:
        eng.stop()
    ms2 = [m for _, _, m in tev2]
    nidxs2 = [i for i, m in enumerate(ms2) if m == plain_note]
    pre2 = ms2[:nidxs2[0]] if nidxs2 else ms2
    C.ok(len(nidxs2) == 1 and not pre2, "midnote_chase: MPE off: ordinary note with no controllers gets just its "
         "chased note-on once", "note-on count=%d, before=%s" % (len(nidxs2), [m.hex() for m in pre2[:6]]))


def t_stop_reset(eng, base, scratch, C):
    d = os.path.join(scratch, "stop_reset", NAME)
    shutil.copytree(base, d)
    eng.start(["--verbose", snap(d)])
    try:
        ids = mpe_engine.tracks(eng)
        sid, rid = ids["Src"], ids["Rec"]
        # 1. Track with MPE off (Rec): stop sends CC 64 / CC 123, and no bend centre, pressure 0, or CC 74 = 64
        add_tap(eng, rid)
        eng.call("transport_play")
        time.sleep(0.3)
        m_off = log_mark(eng)
        eng.call("transport_stop")
        time.sleep(0.4)
        ms_off = [m for _, _, m in tap_events(eng, m_off)]
        off_bends = [m[0] & 0x0F for m in ms_off if (m[0] & 0xF0) == 0xE0 and m[1:] == b"\x00\x40"]
        off_press = [m[0] & 0x0F for m in ms_off if (m[0] & 0xF0) == 0xD0 and m[1:] == b"\x00"]
        off_cc74 = [m[0] & 0x0F for m in ms_off if (m[0] & 0xF0) == 0xB0 and m[1:] == b"\x4a\x40"]
        off_ano = {m[0] & 0x0F for m in ms_off if (m[0] & 0xF0) == 0xB0 and m[1:] == b"\x7b\x00"}
        C.ok(off_ano == set(range(16)) and not off_bends and not off_press and not off_cc74,
             "stop_reset: MPE off track receives CC 123 on all 16 channels and no bend/pressure/CC 74 reset",
             "ano=%d bend=%s press=%s cc74=%s" % (len(off_ano), off_bends, off_press, off_cc74))
        # 2. Track with MPE on (Src, lower zone, 4 members -> channels 0..4): stop sends bend centre,
        # pressure 0 and CC 74 = 64 on channels 0..4 only (channels 5..15 get none of them)
        add_tap(eng, sid)
        set_mpe(eng, sid, zone="lower", members=4)
        time.sleep(0.4)
        eng.call("transport_play")
        time.sleep(0.3)
        m_on = log_mark(eng)
        eng.call("transport_stop")
        time.sleep(0.4)
        ms_on = [m for _, _, m in tap_events(eng, m_on)]
        want_chs = [0, 1, 2, 3, 4]
        on_bends = [m[0] & 0x0F for m in ms_on if (m[0] & 0xF0) == 0xE0 and m[1:] == b"\x00\x40"]
        on_press = [m[0] & 0x0F for m in ms_on if (m[0] & 0xF0) == 0xD0 and m[1:] == b"\x00"]
        on_cc74 = [m[0] & 0x0F for m in ms_on if (m[0] & 0xF0) == 0xB0 and m[1:] == b"\x4a\x40"]
        C.ok(on_bends == want_chs and on_press == want_chs and on_cc74 == want_chs,
             "stop_reset: MPE on track (lower, 4 members) receives bend centre, pressure 0 and CC 74 = 64 on zone "
             "channels 0..4 only",
             "bend=%s press=%s cc74=%s" % (on_bends, on_press, on_cc74))
    finally:
        eng.stop()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=4946)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--only", help="tap,capture,refuse,lua,plugin,midnote_chase,stop_reset")
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()
    only = set(a.only.split(",")) if a.only else None
    scratch = os.path.abspath(a.scratch)
    if os.path.exists(scratch):
        shutil.rmtree(scratch)
    os.makedirs(scratch)
    eng = mpe_engine.Engine(a.engine, a.port, os.path.join(scratch, "home"), os.path.join(scratch, "engine.out"))
    C = Checks()
    t0 = time.time()
    try:
        install_tap(eng.home)
        base = os.path.join(scratch, "base", NAME)
        make_base(eng, base)
        for name, fn in (("tap", lambda: t_tap(eng, base, scratch, C)),
                         ("capture", lambda: t_capture_and_glide(eng, base, scratch, C)),
                         ("refuse", lambda: t_refuse(eng, base, scratch, C)),
                         ("plugin", lambda: t_plugin(eng, base, scratch, C)),
                         ("midnote_chase", lambda: t_midnote_chase(eng, base, scratch, C)),
                         ("stop_reset", lambda: t_stop_reset(eng, base, scratch, C))):
            if only and name not in only and not (name == "refuse" and "lua" in only):
                continue
            print("== " + name, flush=True)
            try:
                r = fn()
                if name == "refuse" and (not only or "lua" in only):
                    print("== lua", flush=True)
                    t_lua(scratch, r, C)
            except Exception as e:                       # one check's trouble must not hide the others
                eng.stop()
                C.ok(False, name + ": ran to the end", repr(e)[:400])
    finally:
        eng.stop()
        if not a.keep:
            shutil.rmtree(scratch, ignore_errors=True)
    print("\n# %d check(s) passed, %d failed (%.0f s)" % (C.n_ok, C.n_fail, time.time() - t0))
    return C.n_fail


if __name__ == "__main__":
    sys.exit(main())
