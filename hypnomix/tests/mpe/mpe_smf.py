"""MPE test files: build a Standard MIDI File from a small spec, and read one back.

Standard library only. Channels in a spec are 1..16 (as players and the MPE specification count them);
in the bytes they are 0..15. Times are ticks at PPQ (1920, the engine's own resolution).

A spec is a dict:

  zone            "lower" (global channel 1, members 2 up) or "upper" (global 16, members 15 down)
  members         number of member channels (1..15)
  member_range    member bend range in semitones (RPN 0), default 48
  global_range    global bend range in semitones, default 2
  setup_tick      tick of the setup burst, or None for no setup
  config_gap      ticks between the configuration message and the RPN 0s (default 0: one burst)
  end             length of the file in ticks
  marker          optional (tick, channel, cc, value): one extra controller, to see whether it survives
  notes           list of dicts:
      ch          member channel (1..16)
      key, vel    note number and velocity
      on, off     note-on and note-off ticks
      bend        initial bend in semitones (sent before the note-on), default 0
      slide       initial CC 74 (default 64), pressure: initial channel pressure (default 0)
      bend_curve, pressure_curve, slide_curve:  [(tick, value), ...] while the note sounds
                  (absolute ticks; bend in semitones, the others 0..127)
      reset       after the note-off: bend to centre, pressure 0, at off + reset_after ticks (default True, 10)

The setup burst is written in the specification's order (RP-053 sections 2.1 and 2.4): on the global
channel reset all controllers (CC 121 0), then the MPE Configuration Message (RPN 6: CC 101 0, CC 100 6,
CC 6 members), then RPN 0 (bend range) on the global channel and on each member channel
(CC 101 0, CC 100 0, CC 6 range, CC 38 0). Before each note-on, at the same tick and in this order:
bend, CC 74, channel pressure, then the note-on (section 3.3.1).
"""
import struct

PPQ = 1920


def vlq(n):
    out = [n & 0x7F]
    n >>= 7
    while n:
        out.append((n & 0x7F) | 0x80)
        n >>= 7
    return bytes(reversed(out))


def bend14(semis, rng):
    v = 8192 + int(round(semis / float(rng) * 8192))
    return max(0, min(16383, v))


def zone_channels(spec):
    """(global channel, [member channels]) as 1..16."""
    n = int(spec.get("members", 15))
    if spec.get("zone", "lower") == "upper":
        return 16, [16 - i for i in range(1, n + 1)]
    return 1, [1 + i for i in range(1, n + 1)]


def setup_events(spec, tick):
    """The setup burst, in specification order, as (tick, bytes)."""
    g, members = zone_channels(spec)
    ev = []

    def cc(ch, c, v):
        ev.append((tick, bytes([0xB0 | (ch - 1), c, v])))

    cc(g, 121, 0)
    cc(g, 101, 0); cc(g, 100, 6); cc(g, 6, len(members))
    tick += int(spec.get("config_gap", 0))
    for ch in [g] + members:
        rng = int(spec.get("global_range", 2) if ch == g else spec.get("member_range", 48))
        cc(ch, 101, 0); cc(ch, 100, 0); cc(ch, 6, rng); cc(ch, 38, 0)
    return ev


def events(spec):
    """Every event of the spec as (tick, bytes), stable-sorted by tick (same-tick order as written)."""
    ev = []
    if spec.get("setup_tick") is not None:
        ev += setup_events(spec, int(spec["setup_tick"]))
    if spec.get("marker"):
        t, ch, c, v = spec["marker"]
        ev.append((t, bytes([0xB0 | (ch - 1), c, v])))
    rng = int(spec.get("member_range", 48))
    for n in spec.get("notes", []):
        ch = n["ch"] - 1
        t0, t1 = int(n["on"]), int(n["off"])
        b = bend14(n.get("bend", 0.0), rng)
        ev.append((t0, bytes([0xE0 | ch, b & 0x7F, b >> 7])))
        ev.append((t0, bytes([0xB0 | ch, 74, int(n.get("slide", 64))])))
        ev.append((t0, bytes([0xD0 | ch, int(n.get("pressure", 0))])))
        ev.append((t0, bytes([0x90 | ch, n["key"], n.get("vel", 100)])))
        for t, s in n.get("bend_curve", []):
            bb = bend14(s, rng)
            ev.append((int(t), bytes([0xE0 | ch, bb & 0x7F, bb >> 7])))
        for t, v in n.get("pressure_curve", []):
            ev.append((int(t), bytes([0xD0 | ch, int(v)])))
        for t, v in n.get("slide_curve", []):
            ev.append((int(t), bytes([0xB0 | ch, 74, int(v)])))
        ev.append((t1, bytes([0x80 | ch, n["key"], 64])))
        if n.get("reset", True):
            tr = t1 + int(n.get("reset_after", 10))
            ev.append((tr, bytes([0xE0 | ch, 0x00, 0x40])))
            ev.append((tr, bytes([0xD0 | ch, 0])))
    ev.sort(key=lambda e: e[0])
    return ev


def smf_bytes(ev, end):
    body, last = b"", 0
    for t, m in ev:
        body += vlq(t - last) + m
        last = t
    body += vlq(max(0, end - last)) + b"\xff\x2f\x00"
    return b"MThd" + struct.pack(">IHHH", 6, 0, 1, PPQ) + b"MTrk" + struct.pack(">I", len(body)) + body


def write(path, spec):
    ev = events(spec)
    end = int(spec.get("end", (max(t for t, _ in ev) if ev else 0) + PPQ))
    with open(path, "wb") as f:
        f.write(smf_bytes(ev, end))
    return ev


def read(path):
    """(ppq, [(tick, bytes)]) for every channel event in every track, merged in file order per tick.
    Meta and sysex events are skipped. Raises ValueError on a file it cannot read."""
    d = open(path, "rb").read()
    if d[:4] != b"MThd":
        raise ValueError("not a MIDI file: " + path)
    hl, fmt, ntrk, div = struct.unpack(">IHHH", d[4:14])
    if div & 0x8000:
        raise ValueError("SMPTE time division not supported")
    i = 8 + hl
    out = []
    seq = 0
    for _ in range(ntrk):
        if d[i:i + 4] != b"MTrk":
            break
        ln = struct.unpack(">I", d[i + 4:i + 8])[0]
        j, end = i + 8, i + 8 + ln
        t, run = 0, None
        while j < end:
            v = 0
            while True:
                b = d[j]; j += 1
                v = (v << 7) | (b & 0x7F)
                if not b & 0x80:
                    break
            t += v
            s = d[j]
            if s == 0xFF:
                k = j + 2; ml = 0
                while True:
                    b = d[k]; k += 1
                    ml = (ml << 7) | (b & 0x7F)
                    if not b & 0x80:
                        break
                j = k + ml
                continue
            if s in (0xF0, 0xF7):
                k = j + 1; ml = 0
                while True:
                    b = d[k]; k += 1
                    ml = (ml << 7) | (b & 0x7F)
                    if not b & 0x80:
                        break
                j = k + ml
                continue
            if s & 0x80:
                run = s; j += 1
            if run is None:
                raise ValueError("running status without a status byte")
            n = 1 if (run & 0xF0) in (0xC0, 0xD0) else 2
            out.append((t, seq, bytes([run]) + d[j:j + n]))
            seq += 1
            j += n
        i = end
    out.sort(key=lambda e: (e[0], e[1]))
    return div, [(t, m) for t, _, m in out]


def kind(m):
    """A short name for an event's kind: on, off, bend, pressure, polyat, pc, cc<N>."""
    s = m[0] & 0xF0
    if s == 0x90:
        return "on" if m[2] else "off"
    return {0x80: "off", 0xE0: "bend", 0xD0: "pressure", 0xA0: "polyat", 0xC0: "pc"}.get(s) or "cc%d" % m[1]


def value(m):
    """The value the kind carries: key and velocity for notes, 14-bit for bend, else the data byte."""
    k = kind(m)
    if k == "on":
        return (m[1], m[2])
    if k == "off":
        return m[1]
    if k == "bend":
        return m[1] | (m[2] << 7)
    if k == "pressure":
        return m[1]
    return m[2] if len(m) > 2 else m[1]
