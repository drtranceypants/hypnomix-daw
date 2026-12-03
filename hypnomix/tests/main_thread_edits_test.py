#!/usr/bin/env python3
"""Every tool that changes the session runs on the engine's main thread (the session's own), never on the MCP
service thread: end-to-end through hypnomix-engine + MCP on the Dummy backend.

  main_thread_edits_test.py [--engine hypnomix/engine/engine-dev] [--port 5198] --scratch DIR

The engine runs with HYPNOMIX_ENGINE_CHECK_THREADS=1: the session's own signals for edits (routes added, the
undo history, markers added/removed, state saved) log "thread check: ... fired off the main thread" when they
fire on any other thread. The test calls the upstream mutating tools (tracks, buses, track, markers, MIDI
region and note, region split/copy/move, session save/undo/redo), then 4 HTTP clients adding tracks at once while the
transport rolls. Pass: every call answers, no thread-check line, the session saves, SIGTERM exits 0 and the
reopened session has every track. Exit status = number of failed checks.
"""
import argparse, json, os, shutil, signal, socket, subprocess, sys, threading, time, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5198)
ap.add_argument("--scratch", required=True)
a = ap.parse_args()

FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + ("" if ok or not detail else f"  ({str(detail)[:600]})"), flush=True)
    return ok


scratch = os.path.abspath(a.scratch)
shutil.rmtree(scratch, ignore_errors=True)
os.makedirs(os.path.join(scratch, "home"))
sess = os.path.join(scratch, "Edits")
ENV = dict(os.environ)
ENV.update({
    "HOME": os.path.join(scratch, "home"),
    "HYPNOMIX_HOME": os.path.join(scratch, "hm"),
    "HYPNOMIX_APP_HOME": os.path.join(scratch, "app"),
    "HYPNOMIX_DISKCARE": "off",
    "HYPNOMIX_ENGINE_CHECK_THREADS": "1",
    "LV2_PATH": os.path.join(TOP, "build", "libs", "LV2"),
})


def wait_port_free(port, timeout=45):
    t0 = time.time()
    while time.time() - t0 < timeout:
        s = socket.socket()
        try:
            s.bind(("127.0.0.1", port))
            return True
        except OSError:
            time.sleep(0.3)
        finally:
            s.close()
    return False


def start(new, tag):
    if not wait_port_free(a.port):
        sys.exit(f"port {a.port} still in use")
    log = os.path.join(scratch, tag + ".log")
    p = subprocess.Popen([a.engine, "--backend", "None (Dummy)", "--port", str(a.port), "--no-websockets",
                          "--parent-pid", str(os.getpid())] + (["--new"] if new else []) + [sess],
                         stdout=subprocess.PIPE, stderr=open(log, "w"), text=True, env=ENV)
    t0 = time.time()
    while time.time() - t0 < 120:
        line = p.stdout.readline()
        if not line or line.startswith("HYPNOMIX-ENGINE ERROR"):
            break
        if line.startswith("HYPNOMIX-ENGINE READY"):
            threading.Thread(target=lambda: [None for _ in p.stdout], daemon=True).start()
            return p, log
    p.kill()
    return None, log


_n = [0]
_lock = threading.Lock()


def call(name, args=None, timeout=60):
    with _lock:
        _n[0] += 1
        n = _n[0]
    body = json.dumps({"jsonrpc": "2.0", "id": n, "method": "tools/call",
                       "params": {"name": name, "arguments": args or {}}}).encode()
    req = urllib.request.Request(f"http://127.0.0.1:{a.port}/mcp", body, {"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        res = json.loads(r.read())
    if "error" in res:
        raise RuntimeError(f"{name}: {res['error'].get('message')}")
    r = res["result"]
    if r.get("isError"):
        raise RuntimeError(f"{name}: {r.get('content')}")
    return r.get("structuredContent", r)


def tool(name, args=None):
    try:
        return call(name, args), None
    except Exception as ex:
        return None, str(ex)


def find_key(obj, keys):
    if isinstance(obj, dict):
        for k in keys:
            if k in obj and isinstance(obj[k], (str, int)):
                return str(obj[k])
        for v in obj.values():
            r = find_key(v, keys)
            if r:
                return r
    elif isinstance(obj, list):
        for v in obj:
            r = find_key(v, keys)
            if r:
                return r
    elif isinstance(obj, str):
        try:
            return find_key(json.loads(obj), keys)
        except Exception:
            return None
    return None


def tracks():
    return {t["name"]: t["id"] for t in call("tracks_list", {"includeHidden": True})["tracks"]}


def thread_lines(log):
    return [l for l in open(log, errors="replace").read().splitlines() if "thread check:" in l]


proc, log = start(True, "run1")
if not check("engine ready (new session)", proc is not None, log):
    sys.exit(1)
try:
    check("the engine's thread check is on", "[INFO]: thread check on" in open(log).read())
    steps = [
        ("tracks_add", {"type": "audio", "count": 1, "name": "A", "inputChannels": 2, "outputChannels": 2}),
        ("tracks_add", {"type": "midi", "count": 1, "name": "M"}),
        ("buses_add", {"type": "audio", "count": 1, "name": "Bus", "inputChannels": 2, "outputChannels": 2}),
    ]
    for name, args in steps:
        _, err = tool(name, args)
        check(f"{name} {args.get('name')}", err is None, err)
    ids = tracks()
    bus = next((n for n in ids if n.startswith("Bus")), "")
    check("the bus is listed", bool(bus), sorted(ids))
    for name, args in [
        ("track_rename", {"id": ids.get("A", ""), "newName": "A2"}),
        ("track_set_mute", {"id": ids.get("A", ""), "value": True}),
        ("track_set_pan", {"id": ids.get("A", ""), "position": 0.25}),
        ("track_add_send", {"id": ids.get("A", ""), "targetId": ids.get(bus, "")}),
        ("markers_add", {"name": "Verse", "bar": 2, "beat": 1}),
        ("markers_add_range_samples", {"name": "Chorus", "startSample": 96000, "endSample": 192000}),
        ("markers_rename_by_name", {"name": "Verse", "newName": "Verse 1"}),
        ("markers_delete_by_name", {"name": "Verse 1"}),
    ]:
        _, err = tool(name, args)
        check(name, err is None, err)
    reg, err = tool("midi_region_add_bbt", {"trackId": ids.get("M", ""), "name": "Riff", "startBar": 1, "startBeat": 1,
                                            "endBar": 3, "endBeat": 1})
    check("midi_region_add_bbt", err is None, err)
    rid = find_key(reg, ("regionId", "region_id", "id"))
    if check("the new MIDI region has an id", bool(rid), reg):
        for name, args in [
            ("midi_note_add_region_beat", {"regionId": rid, "note": 60, "velocity": 100, "lengthBeats": 1, "regionBeat": 0}),
            ("midi_note_add_region_beat", {"regionId": rid, "note": 64, "velocity": 90, "lengthBeats": 1, "regionBeat": 4}),
            ("region_copy_by_beats", {"regionId": rid, "deltaBeats": 8}),
            ("region_move_by_beats", {"regionId": rid, "deltaBeats": 4}),
            ("region_split", {"regionId": rid, "bar": 3, "beat": 1}),  # last: the split replaces the region
        ]:
            _, err = tool(name, args)
            check(name, err is None, err)
    for name in ("session_undo", "session_redo", "session_save"):
        _, err = tool(name)
        check(name, err is None, err)

    # 4 clients at once, adding tracks while the transport rolls, with undo/redo and saves in between
    _, err = tool("transport_play")
    check("transport_play", err is None, err)
    errors = []

    def client(k):
        for i in range(5):
            _, e = tool("tracks_add", {"type": "audio", "count": 1, "name": f"S{k}-{i}", "inputChannels": 1, "outputChannels": 2})
            if e:
                errors.append(e)
            _, e = tool("markers_add", {"name": f"m{k}-{i}", "bar": 1 + k + i, "beat": 1})
            if e:
                errors.append(e)
            if i == 2:
                tool("session_save")

    ts = [threading.Thread(target=client, args=(k,)) for k in range(4)]
    [t.start() for t in ts]
    [t.join(120) for t in ts]
    check("20 concurrent tracks_add + markers_add from 4 clients while rolling all answer", not errors, errors[:3])
    check("the engine is still running", proc.poll() is None)
    _, err = tool("transport_stop")
    check("transport_stop", err is None, err)
    names = tracks()
    want = {f"S{k}-{i}" for k in range(4) for i in range(5)}
    check("every concurrently added track exists", want <= set(names), sorted(want - set(names)))
    _, err = tool("session_save")
    check("session_save after the burst", err is None, err)
    bad = thread_lines(log)
    check("no session signal fired off the main thread", not bad, "\n".join(bad[:5]))
    proc.send_signal(signal.SIGTERM)
    rc = proc.wait(60)
    check("SIGTERM exits 0", rc == 0, f"rc={rc}")

    proc, log2 = start(False, "run2")
    if check("the saved session reopens", proc is not None, log2):
        names2 = tracks()
        check("the reopened session has every track", want <= set(names2) and "A2" in names2 and bus in names2,
              sorted((want | {"A2", bus}) - set(names2)))
        proc.send_signal(signal.SIGTERM)
        check("SIGTERM exits 0 after reopen", proc.wait(60) == 0)
finally:
    if proc and proc.poll() is None:
        proc.kill()

print(f"# main_thread_edits_test: {len(PASSES)} passed, {len(FAILS)} failed", flush=True)
sys.exit(len(FAILS))
