#!/usr/bin/env python3
"""Two-instance Ableton Link test over MCP on ports 5173 and 5174 (Dummy backend).

  link_test.py [--engine hypnomix/engine/engine-dev] [--port-a 5173] [--port-b 5174] --scratch DIR [--keep]

Exit status: number of failed checks.
"""
import argparse, json, os, shutil, signal, subprocess, sys, time, urllib.request
from pathlib import Path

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

    def raw(self, name, args=None, timeout=60):
        self.n += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.n, "method": "tools/call",
                           "params": {"name": name, "arguments": args or {}}}).encode()
        req = urllib.request.Request(self.url, body, {"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return json.loads(r.read())

    def call(self, name, args=None, timeout=60):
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


def start_engine(engine, port, tag, scratch):
    sdir = scratch / f"Demo_{tag}"
    log = scratch / f"engine_{tag}.log"
    env = os.environ.copy()
    env["HOME"] = str(scratch / f"home_{tag}")
    env["HYPNOMIX_HOME"] = str(scratch / f"hx_home_{tag}")
    env["HYPNOMIX_APP_HOME"] = str(scratch / f"hx_app_home_{tag}")
    env["HYPNOMIX_DISKCARE"] = "off"
    for k in ("HOME", "HYPNOMIX_HOME", "HYPNOMIX_APP_HOME"):
        Path(env[k]).mkdir(parents=True, exist_ok=True)
    cmd = [
        str(engine),
        "--backend", "None (Dummy)",
        "--midi", "8 in, 8 out, Loopback",
        "--port", str(port),
        "--no-websockets",
        "--new",
        str(sdir), "Demo",
    ]
    f = open(log, "w")
    proc = subprocess.Popen(cmd, stdout=f, stderr=subprocess.STDOUT, env=env)
    deadline = time.time() + 60
    while time.time() < deadline:
        if proc.poll() is not None:
            f.close()
            raise RuntimeError(f"engine {tag} exited early ({proc.returncode}): {log.read_text()[-1000:]}")
        if "HYPNOMIX-ENGINE READY" in log.read_text():
            return proc, f
        time.sleep(0.2)
    proc.terminate()
    f.close()
    raise RuntimeError(f"engine {tag} timed out: {log.read_text()[-1000:]}")


def stop_engine(proc, f):
    if proc and proc.poll() is None:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
    if f:
        f.close()


def wait_until(pred, timeout=4.0, step=0.1):
    deadline = time.time() + timeout
    val = None
    while time.time() < deadline:
        val = pred()
        if val:
            return val
        time.sleep(step)
    return val


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(TOP / "hypnomix/engine/engine-dev"))
    ap.add_argument("--port-a", type=int, default=5173)
    ap.add_argument("--port-b", type=int, default=5174)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scratch = Path(args.scratch).resolve()
    if scratch.exists():
        shutil.rmtree(scratch)
    scratch.mkdir(parents=True, exist_ok=True)

    proc_a = fa = proc_b = fb = None
    try:
        proc_a, fa = start_engine(args.engine, args.port_a, "A", scratch)
        proc_b, fb = start_engine(args.engine, args.port_b, "B", scratch)
        a = MCP(args.port_a)
        b = MCP(args.port_b)

        # 1. Enable Link on both instances
        a.call("transport_set_sync_source", {"source": "link", "enabled": True})
        b.call("transport_set_sync_source", {"source": "link", "enabled": True})

        tsa = a.call("transport_get_state")
        tsb = b.call("transport_get_state")
        check("transport_get_state reports syncSource=link externalSync=true locked=false on A and B",
              tsa.get("syncSource") == "link" and tsa.get("externalSync") is True and tsa.get("locked") is False
              and tsb.get("syncSource") == "link" and tsb.get("externalSync") is True and tsb.get("locked") is False,
              f"A={tsa} B={tsb}")

        peers_ok = wait_until(
            lambda: a.call("link_get_state").get("numPeers", 0) >= 1 and b.call("link_get_state").get("numPeers", 0) >= 1,
            timeout=5.0,
        )
        sa = a.call("link_get_state")
        sb = b.call("link_get_state")
        check("both instances discover >= 1 Link peer", bool(peers_ok), f"A={sa} B={sb}")

        # 2. Set 132 BPM on A -> B follows within 1 s (Link state + session TempoMap)
        a.call("link_set_tempo", {"bpm": 132.0})
        t_b = wait_until(lambda: abs(b.call("link_get_state").get("tempo", 0) - 132.0) <= 0.1, timeout=2.0)
        check("B follows A tempo 132 BPM", bool(t_b), b.call("link_get_state"))
        tm_b = wait_until(lambda: abs(b.call("tempo_get_map").get("tempos", [{}])[0].get("bpm", 0) - 132.0) <= 0.1, timeout=2.0)
        check("B session TempoMap follows A tempo 132 BPM", bool(tm_b), b.call("tempo_get_map"))

        # 3. Set 90 BPM on B -> A follows within 1 s (Link state + session TempoMap)
        b.call("link_set_tempo", {"bpm": 90.0})
        t_a = wait_until(lambda: abs(a.call("link_get_state").get("tempo", 0) - 90.0) <= 0.1, timeout=2.0)
        check("A follows B tempo 90 BPM", bool(t_a), a.call("link_get_state"))
        tm_a = wait_until(lambda: abs(a.call("tempo_get_map").get("tempos", [{}])[0].get("bpm", 0) - 90.0) <= 0.1, timeout=2.0)
        check("A session TempoMap follows B tempo 90 BPM", bool(tm_a), a.call("tempo_get_map"))

        # 3b. Edit session TempoMap on A via tempo_set_points -> pushed to Link and B follows
        a.call("tempo_set_points", {"points": [{"bar": 1, "beat": 1, "bpm": 115.0}]})
        t_b_map = wait_until(lambda: abs(b.call("link_get_state").get("tempo", 0) - 115.0) <= 0.1, timeout=2.0)
        check("tempo_set_points on A pushes 115 BPM to Link peer B", bool(t_b_map), b.call("link_get_state"))
        tm_b_map = wait_until(lambda: abs(b.call("tempo_get_map").get("tempos", [{}])[0].get("bpm", 0) - 115.0) <= 0.1, timeout=2.0)
        check("B session TempoMap follows A tempo_set_points 115 BPM", bool(tm_b_map), b.call("tempo_get_map"))

        # Restore 90 BPM for the remaining checks
        b.call("link_set_tempo", {"bpm": 90.0})
        wait_until(lambda: abs(a.call("link_get_state").get("tempo", 0) - 90.0) <= 0.1, timeout=2.0)

        # 4. Start/Stop Sync off (default): play on A does not start B
        check("Start/Stop Sync default off", a.call("link_get_state").get("startStopSync") is False)
        a.call("transport_play")
        time.sleep(0.3)
        check("Start/Stop Sync off: B stays stopped when A plays", b.call("transport_get_state").get("rolling") is False)
        a.call("transport_stop")
        time.sleep(0.2)

        # 5. Start/Stop Sync on: play on A starts B, Link session reports quantum 4 and 3/4 -> quantum 3, stop on A stops B
        a.call("link_set_start_stop_sync", {"enabled": True})
        b.call("link_set_start_stop_sync", {"enabled": True})
        a.call("transport_play")
        b_started = wait_until(lambda: b.call("transport_get_state").get("rolling") is True, timeout=2.0)
        check("Start/Stop Sync on: B starts when A plays", bool(b_started), b.call("transport_get_state"))

        sa4 = a.call("link_get_state")
        sb4 = b.call("link_get_state")
        check("Link session reports quantum 4 for 4/4 meter",
              sa4.get("quantum") == 4.0 and sb4.get("quantum") == 4.0,
              f"A={sa4} B={sb4}")

        # 6. Change meter to 3/4 -> Link session reports quantum 3
        a.call("tempo_set_meter", {"bar": 1, "divisions_per_bar": 3, "note_value": 4})
        b.call("tempo_set_meter", {"bar": 1, "divisions_per_bar": 3, "note_value": 4})
        sa3 = a.call("link_get_state")
        sb3 = b.call("link_get_state")
        check("3/4 meter reports Link quantum 3",
              sa3.get("quantum") == 3.0 and sb3.get("quantum") == 3.0,
              f"A={sa3} B={sb3}")

        a.call("transport_stop")
        b_stopped = wait_until(lambda: b.call("transport_get_state").get("rolling") is False, timeout=2.0)
        check("Start/Stop Sync on: B stops when A stops", bool(b_stopped), b.call("transport_get_state"))

        # 6a. A roll that does not come from transport_play (transport_set_speed, the OSC/BasicUI path)
        #     still reaches Link through Session::TransportStateChange.
        time.sleep(0.3)
        a.call("transport_set_speed", {"speed": 1.0})
        b_started2 = wait_until(lambda: b.call("transport_get_state").get("rolling") is True, timeout=2.0)
        check("Start/Stop Sync on: B starts when A rolls via transport_set_speed", bool(b_started2), b.call("transport_get_state"))
        a.call("transport_stop")
        b_stopped2 = wait_until(lambda: b.call("transport_get_state").get("rolling") is False, timeout=2.0)
        check("Start/Stop Sync on: B stops again after the transport_set_speed roll", bool(b_stopped2), b.call("transport_get_state"))

        # 6b. Multi-tempo map on A: a peer tempo change is refused, A's map keeps both points
        a.call("tempo_set_points", {"points": [{"bar": 1, "bpm": 100.0}, {"bar": 40, "bpm": 140.0}], "mode": "replace-all"})
        ref_a = [(round(t.get("bpm", 0), 2)) for t in a.call("tempo_get_map").get("tempos", [])]
        b.call("link_set_tempo", {"bpm": 125.0})
        wait_until(lambda: abs(a.call("link_get_state").get("tempo", 0) - 125.0) <= 0.1, timeout=2.0)
        time.sleep(0.5)
        got_a = [(round(t.get("bpm", 0), 2)) for t in a.call("tempo_get_map").get("tempos", [])]
        check("multi-tempo map on A is not rewritten by a Link peer tempo", ref_a == [100.0, 140.0] and got_a == ref_a,
              f"before={ref_a} after={got_a}")
        b.call("link_set_tempo", {"bpm": 90.0})
        wait_until(lambda: abs(a.call("link_get_state").get("tempo", 0) - 90.0) <= 0.1, timeout=2.0)

        # 6. Refusals
        check("link_set_tempo refuses out-of-range BPM", bool(a.error("link_set_tempo", {"bpm": 5.0})))
        check("link_set_enabled refuses non-bool", bool(a.error("link_set_enabled", {"enabled": "yes"})))

        # 7. Disable Link on B -> A sees 0 peers and keeps tempo
        b.call("link_set_enabled", {"enabled": False})
        zero_peers = wait_until(lambda: a.call("link_get_state").get("numPeers", -1) == 0, timeout=5.0)
        sa_end = a.call("link_get_state")
        check("disabling Link on B drops A peers to 0", bool(zero_peers), sa_end)
        check("A keeps tempo 90 BPM after B leaves", abs(sa_end.get("tempo", 0) - 90.0) <= 0.1, sa_end)

    finally:
        stop_engine(proc_a, fa)
        stop_engine(proc_b, fb)
        if not args.keep and fail == 0:
            shutil.rmtree(scratch, ignore_errors=True)

    print(f"# {ok} passed, {fail} failed")
    sys.exit(fail)


if __name__ == "__main__":
    main()
