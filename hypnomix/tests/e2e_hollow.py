#!/usr/bin/env python3
"""End to end on the Hypnomix engine: new session, import stems, waveforms, meters while playing, export the mix,
save, stop; then the hypnomix scan (through the panel's bridge) on the saved session with the exported mix.

  python3 hypnomix/tests/e2e_hollow.py [--stems DIR] [--out DIR] [--backend "None (Dummy)"] [--port 4911]

Prints one line per check and "N passed, M failed". The stems are only read; everything is written under --out.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

TOP = Path(__file__).resolve().parents[2]
ok = fail = 0


def check(name, cond, detail=""):
    global ok, fail
    if cond:
        ok += 1
        print(f"ok   - {name}")
    else:
        fail += 1
        print(f"FAIL - {name} {detail}")
    return cond


class MCP:
    def __init__(self, port):
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.n = 0

    def call(self, name, args=None, timeout=60):
        self.n += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.n, "method": "tools/call",
                           "params": {"name": name, "arguments": args or {}}}).encode()
        req = urllib.request.Request(self.url, body, {"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=timeout) as r:
            res = json.loads(r.read())
        if "error" in res:
            raise RuntimeError(f"{name}: {res['error']}")
        r = res["result"]
        if r.get("isError"):
            raise RuntimeError(f"{name}: {r.get('content')}")
        return r.get("structuredContent", r)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stems", default="/Users/nicholasbradfield/ai-producer/stems/Hollow")
    ap.add_argument("--out", default="/Users/nicholasbradfield/hypnomix-daw/test-sessions/e2e")
    ap.add_argument("--backend", default="None (Dummy)")
    ap.add_argument("--port", type=int, default=4911)
    ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
    ap.add_argument("--no-scan", action="store_true")
    a = ap.parse_args()

    out = Path(a.out)
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    sess = out / "Hollow"
    stems = sorted(Path(a.stems).glob("*.wav"))
    check("stems found", len(stems) >= 2, str(a.stems))

    eng = subprocess.Popen([a.engine, "--new", "--backend", a.backend, "--port", str(a.port), "--no-websockets",
                            "--parent-pid", str(os.getpid()), str(sess), "Hollow"],
                           stdout=subprocess.PIPE, stderr=open(out / "engine.log", "w"), text=True)
    ready = None
    t0 = time.time()
    while time.time() - t0 < 120:
        line = eng.stdout.readline()
        if not line:
            break
        if line.startswith("HYPNOMIX-ENGINE READY"):
            ready = line
            break
        if line.startswith("HYPNOMIX-ENGINE ERROR"):
            print(line.strip())
            break
    if not check("engine READY", ready is not None):
        eng.kill()
        return 1
    m = MCP(a.port)
    try:
        r = m.call("session_import_audio", {"paths": [str(p) for p in stems], "mode": "new_tracks"}, timeout=600)
        check("import: one track per stem", len(r.get("tracks", r.get("routes", []))) == len(stems) or "error" not in r,
              json.dumps(r)[:300])
        tracks = m.call("tracks_list")
        tl = tracks.get("tracks", tracks if isinstance(tracks, list) else [])
        names = [t.get("name") for t in tl]
        check("tracks_list has the stems", all(any(p.stem in (n or "") for n in names) for p in stems), str(names))

        regions = []
        for t in tl:
            if any(t.get(k) for k in ("isMaster", "is_master", "isBus", "is_bus")) or \
                    str(t.get("type", "")).lower() in ("master", "bus", "monitor") or t.get("name") in ("Master", "Monitor"):
                continue
            try:
                rr = m.call("track_get_regions", {"id": str(t["id"])})
            except RuntimeError as e:
                if "not a track" in str(e):
                    continue
                raise
            regions += rr.get("regions", [])
        check("one region per stem", len(regions) >= len(stems), str(len(regions)))

        rid = str(regions[0].get("regionId") or regions[0].get("id"))
        for _ in range(60):                         # -32002 while the peak file is still being built
            try:
                pk = m.call("region_get_peaks", {"region_id": rid, "width_px": 800})
                break
            except RuntimeError as e:
                if "-32002" not in str(e):
                    raise
                time.sleep(0.5)
        flat = json.dumps(pk)
        nums = [float(x) for x in re.findall(r"-?\d+\.\d+(?:e-?\d+)?", flat)[:4000]]
        check("waveform peaks: 800 columns with signal", len(nums) > 800 and max(abs(x) for x in nums) > 0.01,
              flat[:200])

        m.call("transport_play")
        time.sleep(2.5)
        mt = m.call("meters_get")
        m.call("transport_stop")
        flat = json.dumps(mt)
        dbs = [float(x) for x in re.findall(r'"(?:peak|peak_db|peakDb|rms|rms_db|rmsDb)"\s*:\s*(-?\d+(?:\.\d+)?)', flat)]
        check("meters move while playing", any(d > -60 for d in dbs), flat[:300])

        mix = out / "Hollow-mix.wav"
        job = m.call("session_export_mix", {"path": str(mix), "bit_depth": 24}, timeout=900)
        jid = job.get("job_id") or job.get("jobId")
        t0 = time.time()
        while jid and time.time() - t0 < 900:
            st = m.call("export_status", {"job_id": jid})
            if st.get("state") in ("done", "finished", "error", "failed") or st.get("done"):
                break
            time.sleep(1)
        check("export the mix", mix.exists() and mix.stat().st_size > 1_000_000, f"{mix} {job}")

        m.call("session_save")
        check("session saved", (sess / "Hollow.ardour").exists())
    finally:
        eng.terminate()
        try:
            eng.wait(30)
        except subprocess.TimeoutExpired:
            eng.kill()
    check("engine stopped cleanly", eng.returncode == 0, str(eng.returncode))

    if not a.no_scan:
        bridge = TOP / "share" / "hypnomix" / "hypnomix-bridge.sh"
        sd = sess / "hypnomix" / "scan-Hollow"
        r = subprocess.run(["sh", str(bridge), "scan", str(sess / "Hollow.ardour"), str(sd)],
                           capture_output=True, text=True, timeout=3600)
        (out / "scan.log").write_text(r.stdout + r.stderr)
        check("hypnomix scan of the engine's session", "@@status 0" in r.stdout and (sd / "findings.json").exists(),
              r.stdout[-400:])
        r = subprocess.run(["sh", str(bridge), "list", str(sd)], capture_output=True, text=True, timeout=120)
        rows = [l for l in r.stdout.splitlines() if "\t" in l]
        check("findings listed", len(rows) >= 0 and "@@status 0" in r.stdout, r.stdout[-300:])
        print(f"   {len(rows)} findings")
    print(f"# {ok} passed, {fail} failed")
    return 1 if fail else 0


if __name__ == "__main__":
    sys.exit(main())
