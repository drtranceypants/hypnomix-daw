#!/usr/bin/env python3
"""Isolated loopback test for the import_midi MCP tool.

Verifies:
1. import_midi is listed in tools/list.
2. Importing mpe-clean.mid (5 overlapping notes on 4 member channels, 48-semitone bend,
   channel pressure, CC 74) creates a MIDI track + region without splitting channels and
   prepares Discrete interpolation so playback through Dummy Loopback matches 10/10 probes
   exact via midi_monitor_get.
3. Importing onto an existing track_id at a non-zero position works.
4. A file not starting with MThd, or larger than the 16 MB limit, is refused in one sentence.
"""
import argparse
import json
import os
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOP = HERE.parent.parent

# ---- mpe-clean.mid generator and 10-probe oracle (from mpe_testset.py) ----
PPQ = 480
RANGE = 48
GLOBAL_RANGE = 2
MEMBERS = 15
CENTRE = 8192
SETUP_AT = 120
END = 5280
PROBES = (1000, 1500, 1950, 2500, 2900, 3000, 3400, 3700, 4000, 4500)


def bend14(semitones, rng=RANGE):
    return max(0, min(16383, int(round(CENTRE + semitones / rng * CENTRE))))


def _glide(t0, t1, st0, st1, steps):
    return [(t0 + (t1 - t0) * k // steps, st0 + (st1 - st0) * k / steps) for k in range(1, steps + 1)]


NOTES = (
    dict(ch=1, key=60, vel=100, on=960, off=2880,
         bend=[(960, 0.0), (1440, 1.0)], pressure=[(960, 0), (1200, 40), (1680, 90)], slide=[(960, 64), (1920, 100)]),
    dict(ch=2, key=64, vel=90, on=1440, off=3360,
         bend=[(1440, 0.0), (1920, -2.0)], pressure=[(1440, 0), (1500, 60)], slide=[(1440, 64), (2000, 20)]),
    dict(ch=3, key=67, vel=80, on=1920, off=3840,
         bend=[(1920, 0.0)] + _glide(2400, 3360, 0.0, 12.0, 8), pressure=[(1920, 0), (2000, 30)], slide=[(1920, 64)]),
    dict(ch=4, key=72, vel=70, on=2400, off=4320,
         bend=[(2400, 0.0)], pressure=[(2400, 0), (2880, 64), (3360, 127)], slide=[(2400, 64), (2640, 0)]),
    dict(ch=1, key=62, vel=110, on=3360, off=4800,
         bend=[(3360, -0.5)], pressure=[(3360, 0), (3600, 50)], slide=[(3360, 64)]),
)


def _b(ch, v):
    return bytes((0xE0 | ch, v & 0x7F, v >> 7))


def _cc(ch, num, val):
    return bytes((0xB0 | ch, num, val))


def _setup():
    ev = [(SETUP_AT, _cc(0, 101, 0)), (SETUP_AT, _cc(0, 100, 6)), (SETUP_AT, _cc(0, 6, MEMBERS))]
    for ch, rng in [(0, GLOBAL_RANGE)] + [(c, RANGE) for c in range(1, 1 + MEMBERS)]:
        ev += [(SETUP_AT, _cc(ch, 101, 0)), (SETUP_AT, _cc(ch, 100, 0)), (SETUP_AT, _cc(ch, 6, rng)), (SETUP_AT, _cc(ch, 38, 0))]
    return ev


def _note_events(n):
    ch = n["ch"]
    ev = [
        (n["on"], _b(ch, bend14(n["bend"][0][1]))),
        (n["on"], _cc(ch, 74, n["slide"][0][1])),
        (n["on"], bytes((0xD0 | ch, n["pressure"][0][1]))),
        (n["on"], bytes((0x90 | ch, n["key"], n["vel"]))),
    ]
    for t, st in n["bend"][1:]:
        ev.append((t, _b(ch, bend14(st))))
    for t, v in n["slide"][1:]:
        ev.append((t, _cc(ch, 74, v)))
    for t, v in n["pressure"][1:]:
        ev.append((t, bytes((0xD0 | ch, v))))
    ev += [
        (n["off"], bytes((0x80 | ch, n["key"], 64))),
        (n["off"] + 1, _b(ch, CENTRE)),
        (n["off"] + 1, bytes((0xD0 | ch, 0))),
        (n["off"] + 1, _cc(ch, 74, 64)),
    ]
    return ev


def _vlq(n):
    out = [n & 0x7F]
    n >>= 7
    while n:
        out.insert(0, 0x80 | (n & 0x7F))
        n >>= 7
    return bytes(out)


def make_mpe_clean_mid(path: Path):
    ev = _setup() + [e for n in NOTES for e in _note_events(n)]
    ev = [e for _, e in sorted(enumerate(ev), key=lambda x: (x[1][0], x[0]))]
    body, last = b"", 0
    for t, msg in ev:
        body += _vlq(t - last) + msg
        last = t
    body += _vlq(max(0, END - last)) + b"\xff\x2f\x00"
    data = (
        b"MThd"
        + (6).to_bytes(4, "big")
        + (0).to_bytes(2, "big")
        + (1).to_bytes(2, "big")
        + PPQ.to_bytes(2, "big")
        + b"MTrk"
        + len(body).to_bytes(4, "big")
        + body
    )
    path.write_bytes(data)


def _at(points, tick):
    v = None
    for t, x in points:
        if t <= tick:
            v = x
    return v


def expected(tick):
    out = []
    for n in NOTES:
        if n["on"] <= tick < n["off"]:
            st = _at(n["bend"], tick)
            out.append(dict(ch=n["ch"], key=n["key"], vel=n["vel"], bend=bend14(st),
                            pressure=_at(n["pressure"], tick), slide=_at(n["slide"], tick)))
    return sorted(out, key=lambda d: (d["ch"], d["key"]))


def state_at(events, tick):
    bend, pres, slide, on = {}, {}, {}, {}
    for t, m in events:
        if t > tick:
            break
        hi, ch = m[0] & 0xF0, m[0] & 0x0F
        if hi == 0x90 and m[2]:
            on[(ch, m[1])] = m[2]
        elif hi == 0x80 or hi == 0x90:
            on.pop((ch, m[1]), None)
        elif hi == 0xE0:
            bend[ch] = m[1] | (m[2] << 7)
        elif hi == 0xD0:
            pres[ch] = m[1]
        elif hi == 0xB0 and m[1] == 74:
            slide[ch] = m[2]
    return sorted(
        (dict(ch=ch, key=key, vel=vel, bend=bend.get(ch), pressure=pres.get(ch), slide=slide.get(ch))
         for (ch, key), vel in on.items()),
        key=lambda d: (d["ch"], d["key"]),
    )


def _is_one_sentence(msg: str) -> bool:
    s = msg.strip()
    if not s or "\n" in s:
        return False
    # Allow a single trailing period, no multiple sentences.
    body = s[:-1] if s.endswith(".") else s
    return ". " not in body


class MCPClient:
    def __init__(self, port):
        self.port = port
        self.n = 0

    def rpc(self, method, params=None, timeout=60):
        self.n += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.n, "method": method, "params": params or {}}).encode()
        req = urllib.request.Request(
            f"http://127.0.0.1:{self.port}/mcp",
            data=body,
            headers={"Content-Type": "application/json", "Accept": "application/json, text/event-stream"},
        )
        return json.loads(urllib.request.urlopen(req, timeout=timeout).read())

    def call(self, name, args=None, timeout=60):
        r = self.rpc("tools/call", {"name": name, "arguments": args or {}}, timeout=timeout)
        if "error" in r:
            raise RuntimeError(f"{name} error: {r['error']}")
        res = r.get("result", {})
        if res.get("isError"):
            raise RuntimeError(f"{name} isError: {res}")
        return res.get("structuredContent", res)

    def call_expect_error(self, name, args=None, timeout=60):
        r = self.rpc("tools/call", {"name": name, "arguments": args or {}}, timeout=timeout)
        if "error" in r:
            return r["error"].get("message", "")
        res = r.get("result", {})
        if res.get("isError"):
            content = res.get("content", [])
            return content[0].get("text", "") if content else ""
        raise AssertionError(f"Expected error from {name}({args}), got success: {res}")


def pick_free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(TOP / "hypnomix/engine/engine-dev"))
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--scratch", default="")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    port = args.port or pick_free_port()
    scratch = Path(args.scratch) if args.scratch else Path(tempfile.mkdtemp(prefix="hx-import-midi-"))
    if args.scratch and scratch.exists():
        shutil.rmtree(scratch)
    scratch.mkdir(parents=True, exist_ok=True)

    home = scratch / "home"
    app_home = scratch / "app_home"
    user_home = scratch / "user_home"
    session_dir = scratch / "session"
    for d in (home, app_home, user_home):
        d.mkdir(parents=True, exist_ok=True)
    log_path = scratch / "engine.log"

    env = dict(
        os.environ,
        HOME=str(home),
        XDG_CONFIG_HOME=str(home / ".config"),
        HYPNOMIX_HOME=str(home),
        HYPNOMIX_APP_HOME=str(app_home),
        HYPNOMIX_USER_HOME=str(user_home),
        HYPNOMIX_DISKCARE="off",
    )

    cmd = [
        args.engine,
        "--backend", "None (Dummy)",
        "--midi", "8 in, 8 out, Loopback",
        "--rate", "48000",
        "--buffer", "256",
        "--port", str(port),
        "--no-websockets",
        "--parent-pid", str(os.getpid()),
        "--new",
        str(session_dir),
    ]
    log_f = open(log_path, "w")
    proc = subprocess.Popen(cmd, stdout=log_f, stderr=subprocess.STDOUT, env=env)
    try:
        t0 = time.time()
        ready = False
        while time.time() - t0 < 90:
            txt = log_path.read_text(errors="replace")
            if "HYPNOMIX-ENGINE READY" in txt:
                ready = True
                break
            if "HYPNOMIX-ENGINE ERROR" in txt or proc.poll() is not None:
                raise RuntimeError("Engine failed to start:\n" + txt[-1000:])
            time.sleep(0.2)
        if not ready:
            raise RuntimeError("Engine did not become ready in 90s")

        mcp = MCPClient(port)

        # 1. Check tools/list contains import_midi
        tl = mcp.rpc("tools/list")
        names = [t["name"] for t in tl["result"]["tools"]]
        assert "import_midi" in names, "import_midi missing from tools/list"
        print("PASS: import_midi listed in tools/list")

        # 2. Refusal checks
        bad_hdr = scratch / "bad.mid"
        bad_hdr.write_bytes(b"RIFF\x00\x00\x00\x00WAVEfmt ")
        msg = mcp.call_expect_error("import_midi", {"path": str(bad_hdr)})
        assert _is_one_sentence(msg), f"Bad header refusal not one sentence: {msg!r}"
        print(f"PASS: bad header refused in one sentence: {msg}")

        big_mid = scratch / "oversized.mid"
        with open(big_mid, "wb") as f:
            f.write(b"MThd\x00\x00\x00\x06\x00\x00\x00\x01\x01\xe0")
            f.seek(17 * 1024 * 1024)
            f.write(b"\x00")
        msg = mcp.call_expect_error("import_midi", {"path": str(big_mid)})
        assert _is_one_sentence(msg), f"Oversized refusal not one sentence: {msg!r}"
        print(f"PASS: oversized file refused in one sentence: {msg}")

        # 3. Import mpe-clean.mid into a new track
        clean_mid = scratch / "mpe-clean.mid"
        make_mpe_clean_mid(clean_mid)
        res = mcp.call("import_midi", {"path": str(clean_mid)})
        assert res.get("trackId") and res.get("regionId"), f"Missing trackId/regionId: {res}"
        assert res.get("newTrack") is True, f"Expected newTrack=True: {res}"
        src_track_id = res["trackId"]
        src_track_name = res["trackName"]
        print(f"PASS: import_midi created track {src_track_id} ({src_track_name}) region {res['regionId']}")

        def track_id_by_name(name):
            tl_res = mcp.call("tracks_list")
            for t in tl_res.get("tracks", tl_res):
                if t["name"] == name:
                    return t["id"]
            raise AssertionError(f"Track {name!r} not found in tracks_list")

        # 4. Import into an existing MIDI track at non-zero position
        mcp.call("tracks_add", {"type": "midi", "name": "ExistingMidi", "count": 1})
        existing_id = track_id_by_name("ExistingMidi")
        res2 = mcp.call("import_midi", {"path": str(clean_mid), "track_id": existing_id, "position": 48000})
        assert res2["trackId"] == existing_id and res2["newTrack"] is False
        assert res2["positionSample"] == 48000, f"Unexpected positionSample: {res2}"
        # Mute the second track so it doesn't interfere
        mcp.call("track_set_mute", {"id": existing_id, "value": True})
        print(f"PASS: import_midi onto existing track at position 48000 (region {res2['regionId']})")

        # 5. Save session, wire mpe-clean MIDI out -> system:midi_playback_dummy_1, restart,
        #    connect Rec MIDI in -> system:midi_capture_dummy_1, play and verify 10/10 probes.
        mcp.call("midi_track_disconnect_input", {"track_id": src_track_id, "port": "system:midi_capture_dummy_1"})
        mcp.call("tracks_add", {"type": "midi", "name": "Rec", "count": 1})
        rec_id = track_id_by_name("Rec")
        mcp.call("midi_track_connect_input", {"track_id": rec_id, "port": "system:midi_capture_dummy_1", "exclusive": True})
        mcp.call("session_save")

        # Stop engine cleanly so we can wire mpe-clean's MIDI output to Dummy Loopback 1 in the snapshot.
        proc.send_signal(signal.SIGTERM)
        proc.wait(30)

        snap_files = list(session_dir.glob("*.ardour"))
        assert snap_files, f"No .ardour snapshot found in {session_dir}"
        snap_path = snap_files[0]
        xml = snap_path.read_text()
        out_port_pat = f'<Port name="{src_track_name}/midi_out 1" type="midi" direction="Output"/>'
        out_port_rep = (
            f'<Port name="{src_track_name}/midi_out 1" type="midi" direction="Output">\n'
            f'          <Connection other="system:midi_playback_dummy_1"/>\n'
            f'        </Port>'
        )
        assert out_port_pat in xml, f"Could not find {out_port_pat} in {snap_path}"
        snap_path.write_text(xml.replace(out_port_pat, out_port_rep, 1))

        # Restart engine on the saved session (also verifies Discrete styles survived save/reload).
        cmd2 = [
            args.engine,
            "--backend", "None (Dummy)",
            "--midi", "8 in, 8 out, Loopback",
            "--rate", "48000",
            "--buffer", "256",
            "--port", str(port),
            "--no-websockets",
            "--parent-pid", str(os.getpid()),
            str(snap_path),
        ]
        log_f.write("\n--- restart ---\n")
        log_f.flush()
        proc = subprocess.Popen(cmd2, stdout=log_f, stderr=subprocess.STDOUT, env=env)
        t0 = time.time()
        ready = False
        while time.time() - t0 < 90:
            txt = log_path.read_text(errors="replace").split("--- restart ---")[-1]
            if "HYPNOMIX-ENGINE READY" in txt:
                ready = True
                break
            if "HYPNOMIX-ENGINE ERROR" in txt or proc.poll() is not None:
                raise RuntimeError("Engine failed to restart:\n" + txt[-1000:])
            time.sleep(0.2)
        if not ready:
            raise RuntimeError("Engine did not become ready on restart")

        # Attach monitor tap, locate to 0, play past END (5280 ticks @ 120 BPM = 5.5s).
        m0 = mcp.call("midi_monitor_get", {"track_id": rec_id})
        since = m0.get("nextSince", 0)
        mcp.call("transport_locate_sample", {"sample": 0})
        time.sleep(0.2)
        mcp.call("transport_play", {})

        ring = []
        t_play = time.time()
        while time.time() - t_play < 6.0:
            m = mcp.call("midi_monitor_get", {"track_id": rec_id, "since": since, "max_events": 4096})
            ring.extend(m.get("recent", []))
            since = m.get("nextSince", since)
            time.sleep(0.05)
        m = mcp.call("midi_monitor_get", {"track_id": rec_id, "since": since, "max_events": 4096})
        ring.extend(m.get("recent", []))
        mcp.call("transport_stop", {})

        assert ring, "No MIDI events captured on loopback recorder track"

        # Convert captured events to (tick, bytes).
        # At 120 BPM, 480 PPQ, 48000 Hz: 1 beat = 24000 samples, 1 tick = 50 samples.
        # Align the first note-on (key 60, ch 1) to tick 960 to remove loopback latency.
        parsed = []
        first_note_sample = None
        for ev in ring:
            b_val = ev.get("bytes", ev.get("hex", ""))
            raw_bytes = bytes.fromhex(b_val) if isinstance(b_val, str) else bytes(b_val)
            samp = ev.get("time", ev.get("sample", 0))
            if (raw_bytes[0] & 0xF0) == 0x90 and raw_bytes[1] == 60 and raw_bytes[2] > 0 and first_note_sample is None:
                first_note_sample = samp
            parsed.append((samp, raw_bytes))

        assert first_note_sample is not None, f"First note-on (key 60) not found in loopback capture (got {len(ring)} events)"
        latency_samples = first_note_sample - (960 * 50)
        tick_events = [((samp - latency_samples) / 50.0, b) for samp, b in parsed]

        exact = 0
        for p in PROBES:
            got = state_at(tick_events, p)
            exp = expected(p)
            if got == exp:
                exact += 1
            else:
                print(f"FAIL probe {p}:\n  got={got}\n  exp={exp}")
        print(f"Probes exact: {exact}/{len(PROBES)} (captured {len(ring)} events, latency {latency_samples} samples)")
        assert exact == len(PROBES), f"Expected {len(PROBES)}/{len(PROBES)} probes exact, got {exact}"
        print("PASS: 10/10 probes exact on mpe-clean.mid loopback")
    finally:
        if proc.poll() is None:
            proc.send_signal(signal.SIGTERM)
            try:
                proc.wait(30)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
        log_f.close()
        if not args.keep and scratch.exists():
            shutil.rmtree(scratch, ignore_errors=True)


if __name__ == "__main__":
    main()
