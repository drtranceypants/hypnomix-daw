"""Compare what was recorded with what was written, by channel and kind, allowing for a constant latency.

Both sides are in ticks at PPQ 1920 on the session timeline: a written event at source tick t in a region at
REGION_AT is expected at REGION_AT + t; the recording starts at 0. The recorder's note-ons arrive a constant
few milliseconds early (capture latency compensation), so the offset is measured from the note-ons and
subtracted before matching.

Defect tags (a scenario's expected failure names one of them):
  glide       extra bend / pressure / CC 74 events between written points (linear interpolation on playback)
  truncated   playback stopped delivering: note-offs only at stop, or written events missing after the last
              controller that did arrive
  tick0_lost  events at source tick 0 missing (outside the record-start window)
  start_lost  events in the first capture-latency window of the recording missing (the engine keeps them at the
              take's first sample since B4(b); an event due before the take's first event is expected there)
  collapsed   two values of one controller on one channel at one tick: only one survives
  order       same-tick events that must keep their order came out in another one (a controller written before
              its note-on, or the setup's RPN / configuration controllers)
  missing, extra          anything else that did not match
file_check adds, from the source file as the engine rewrote it on save (what the next load plays):
  file_tick0_lost, file_order, file_collapsed (tick 0 only: a controller's second value at one tick)
"""
from collections import defaultdict

try:
    from . import mpe_smf
except ImportError:                       # run as a plain module from this folder
    import mpe_smf

PPQ = mpe_smf.PPQ
CONT = ("bend", "pressure", "cc74")
SETUP_CC = ("cc121", "cc100", "cc101", "cc6", "cc38")
TOL = 12                                  # ticks after the offset (3 ms at 120 BPM)
START_WINDOW = 48                         # ticks from record start (12.5 ms at 120 BPM; latency here is ~5.7 ms)
LATE_OFF = 192                            # a note-off this much later than written came at stop


def _items(ev, shift=0, scale=1.0):
    out = []
    for i, (t, m) in enumerate(ev):
        out.append({"t": t * scale + shift, "src": t, "ch": (m[0] & 0x0F) + 1, "k": mpe_smf.kind(m),
                    "v": mpe_smf.value(m), "i": i})
    return out


def offset_of(W, R):
    """The constant capture offset, from the note-ons and note-offs. Notes the engine kept from the record-start
    window sit at the take's first event time, not at their own: they are left out when other notes remain."""
    first = min([r["t"] for r in R] or [0])
    d, at_start = [], []
    key = lambda e: e["v"][0] if e["k"] == "on" else e["v"]
    for kind in ("on", "off"):
        by = defaultdict(list)
        for r in R:
            if r["k"] == kind:
                by[(r["ch"], key(r))].append(r["t"])
        for w in W:
            if w["k"] == kind and by.get((w["ch"], key(w))):
                t = by[(w["ch"], key(w))].pop(0)
                (at_start if t <= first + TOL else d).append(t - w["t"])
    d = [x for x in d if abs(x) < 200] or [x for x in at_start if abs(x) < 200]
    if not d:                             # no note-on came through: use the nearest same-value event of any kind
        wk = defaultdict(list)
        for w in W:
            wk[(w["ch"], w["k"], w["v"])].append(w["t"])
        for r in R:
            c = [r["t"] - t for t in wk.get((r["ch"], r["k"], r["v"]), []) if abs(r["t"] - t) < 200]
            if c:
                d.append(min(c, key=abs))
    if not d:
        return 0.0, False
    d.sort()
    return d[len(d) // 2], True


def compare(written, region_at, rec_ppq, recorded, global_ch=1):
    W = _items(written, shift=region_at)
    R = _items(recorded, scale=PPQ / float(rec_ppq))
    off, measured = offset_of(W, R)
    for r in R:
        r["t"] -= off
    # the engine keeps what arrives in the record-start window (before the take's first sample) at that first
    # sample: an event due in that window before the take's first event is expected there
    floor = min([r["t"] for r in R] or [0])
    gw, gr = defaultdict(list), defaultdict(list)
    for w in W:
        gw[(w["ch"], w["k"])].append(w)
    for r in R:
        gr[(r["ch"], r["k"])].append(r)
    missing, extra, late, match = [], [], [], {}
    for key in sorted(set(gw) | set(gr)):
        ws, rs = gw.get(key, []), gr.get(key, [])
        used = [False] * len(rs)
        p = 0
        for w in ws:
            wt = max(w["t"], floor) if w["t"] < START_WINDOW else w["t"]
            j, hit = p, None
            while j < len(rs):
                r = rs[j]
                if r["t"] > wt + TOL:
                    break
                if not used[j] and r["v"] == w["v"] and abs(r["t"] - wt) <= TOL:
                    hit = j
                    break
                j += 1
            if hit is None:
                missing.append(w)
            else:
                used[hit] = True
                match[w["i"]] = rs[hit]
                p = hit + 1
        for j, r in enumerate(rs):
            if not used[j]:
                extra.append(r)
    # a missing note-off that arrived much later (resolved at stop) is "late", not missing and extra
    for w in [m for m in missing if m["k"] == "off"]:
        for r in extra:
            if r["k"] == "off" and r["ch"] == w["ch"] and r["v"] == w["v"] and r["t"] > w["t"] + LATE_OFF:
                late.append((w, r))
                missing.remove(w)
                extra.remove(r)
                break

    tags = set()
    # glide: extra continuous events whose values lie between the written values of that channel and kind
    wvals = defaultdict(list)
    for w in W:
        if w["k"] in CONT:
            wvals[(w["ch"], w["k"])].append(w["v"])
    glide = [r for r in extra if r["k"] in CONT and wvals.get((r["ch"], r["k"]))
             and min(wvals[(r["ch"], r["k"])]) <= r["v"] <= max(wvals[(r["ch"], r["k"])])]
    if glide:
        tags.add("glide")
    if late:
        tags.add("truncated")
    last_ctrl = max([r["t"] for r in R if r["k"] in CONT] or [0])
    after = [m for m in missing if m["k"] in CONT and m["t"] > last_ctrl + TOL]
    if len(after) >= 5:
        tags.add("truncated")
    # collapsed: two values of one controller on one channel at the same tick; the engine's lists keep one
    # point per time, so the earlier value is gone (the configuration message and RPN 0 on the global channel)
    same = defaultdict(int)
    for w in W:
        same[(w["ch"], w["k"], w["src"])] += 1
    collapsed = [m for m in missing if m["k"] not in ("on", "off") and same[(m["ch"], m["k"], m["src"])] > 1]
    if collapsed:
        tags.add("collapsed")
    missing_rest = [m for m in missing if m not in collapsed]
    start_lost = [m for m in missing_rest if m["t"] < START_WINDOW]
    if start_lost:
        tags.add("start_lost")
    tick0 = [m for m in missing_rest if m["src"] == 0 and m["t"] >= START_WINDOW]
    if tick0:
        tags.add("tick0_lost")
    # order: per channel, among matched events written at the same tick
    order = []
    bytick = defaultdict(list)
    for w in W:
        if w["i"] in match:
            bytick[(w["ch"], w["src"])].append(w)
    for (ch, t), ws in bytick.items():
        for a in range(len(ws)):
            for b in range(a + 1, len(ws)):
                x, y = ws[a], ws[b]
                notes = x["k"] in ("on", "off") or y["k"] in ("on", "off")
                setup = x["k"] in SETUP_CC and y["k"] in SETUP_CC
                if (notes or setup) and match[x["i"]]["i"] > match[y["i"]]["i"]:
                    order.append((x, y))
    # the global channel's setup (reset, configuration message, its RPN 0) must reach the receiver before any
    # member channel's RPN 0 written at the same tick (the configuration message resets the members' ranges)
    gsetup = defaultdict(list)
    for w in W:
        if w["i"] in match and w["k"] in SETUP_CC:
            gsetup[w["src"]].append(w)
    for t, ws in gsetup.items():
        g = [w for w in ws if w["ch"] == global_ch]
        mem = [w for w in ws if w["ch"] != global_ch]
        if g and mem:
            last_g = max(g, key=lambda w: match[w["i"]]["i"])
            first_m = min(mem, key=lambda w: match[w["i"]]["i"])
            if match[last_g["i"]]["i"] > match[first_m["i"]]["i"] and last_g["i"] < first_m["i"]:
                order.append((last_g, first_m))
    if order:
        tags.add("order")
    other_missing = [m for m in missing_rest if m not in start_lost and m not in tick0 and m not in after]
    other_extra = [r for r in extra if r not in glide]
    if other_missing:
        tags.add("missing")
    if other_extra:
        tags.add("extra")

    counts = {}
    for key in sorted(set(gw) | set(gr)):
        counts["ch%d %s" % key] = (len(gw.get(key, [])), len(gr.get(key, [])))
    ok = not (missing or extra or late or order)
    return {
        "ok": ok, "tags": sorted(tags), "offset_ticks": round(off, 1), "offset_measured": measured,
        "written": len(W), "recorded": len(R), "missing": len(missing), "extra": len(extra), "late_offs": len(late),
        "glide_events": len(glide), "collapsed": len(collapsed), "start_lost": len(start_lost), "tick0_lost": len(tick0),
        "order_inversions": len(order), "truncated_after": round(last_ctrl / PPQ, 3) if after else None,
        "counts": counts,
        "examples": _examples(missing, extra, late, order),
    }


def _fmt(e):
    return "ch%d %s %s @%.0f" % (e["ch"], e["k"], e["v"], e["t"])


def _examples(missing, extra, late, order):
    out = []
    if missing:
        out.append("missing: " + "; ".join(_fmt(m) for m in missing[:4]))
    if extra:
        out.append("extra: " + "; ".join(_fmt(r) for r in extra[:4]))
    if late:
        out.append("late note-offs: " + "; ".join("%s -> @%.0f" % (_fmt(w), r["t"]) for w, r in late[:3]))
    if order:
        out.append("order: " + "; ".join("%s then %s, came reversed" % (_fmt(x), _fmt(y)) for x, y in order[:3]))
    return out


def file_check(written, path):
    """What the engine left in the source file (it rewrites it from its model on save): events at tick 0
    lost, and same-tick setup order. Returns (tags, details)."""
    try:
        ppq, ev = mpe_smf.read(path)
    except (OSError, ValueError) as e:
        return ["unreadable"], [str(e)]
    rewritten = ev != list(written)
    tags, det = [], []
    if not rewritten:
        return [], ["source file unchanged by the engine"]
    det.append("source file rewritten by the engine (%d events written, %d now)" % (len(written), len(ev)))
    scale = PPQ / float(ppq)
    have = defaultdict(int)
    for t, m in ev:
        have[(round(t * scale), m)] += 1
    # a controller written twice at one tick on one channel keeps one value (see compare: "collapsed")
    same = defaultdict(int)
    for t, m in written:
        if mpe_smf.kind(m) not in ("on", "off"):
            same[(t, m[0], mpe_smf.kind(m))] += 1
    lost0 = coll0 = 0
    for t, m in written:
        if t == 0:
            if have[(0, m)]:
                have[(0, m)] -= 1
            elif same.get((0, m[0], mpe_smf.kind(m)), 0) > 1:
                coll0 += 1
            else:
                lost0 += 1
    if lost0:
        tags.append("file_tick0_lost")
        det.append("%d tick-0 events lost from the file" % lost0)
    if coll0:
        tags.append("file_collapsed")
        det.append("%d tick-0 events collapsed in the file (a second value of a controller at one tick)" % coll0)
    # setup order per channel: the sequence of setup CC numbers at each tick
    def seqs(evs, sc):
        d = defaultdict(list)
        for t, m in evs:
            k = mpe_smf.kind(m)
            if k in SETUP_CC:
                d[(round(t * sc), m[0] & 0x0F)].append(k)
        return d
    a, b = seqs(written, 1.0), seqs(ev, scale)
    bad = [k for k in a if k in b and a[k] != b[k] and sorted(a[k]) == sorted(b[k])]
    if bad:
        tags.append("file_order")
        t, ch = bad[0]
        det.append("setup order changed in the file on %d channel(s), e.g. ch%d tick %d: %s -> %s"
                   % (len(bad), ch + 1, t, ",".join(a[bad[0]]), ",".join(b[bad[0]])))
    return tags, det
