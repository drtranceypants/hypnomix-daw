#!/usr/bin/env python3
"""Scene naming over MCP (scene_list, scene_rename): new Demo session on the Dummy backend.

  scene_tools_test.py [--engine hypnomix/engine/engine-dev] [--port 5023] [--scratch DIR]

Tests:
1. New Demo session with an audio track and two cue slots filled.
2. scene_list returns 16 scenes (0..15) with default names "Scene 1".."Scene 16" and cue marker info.
3. scene_rename sets custom names on scenes 0 and 2; scene_list reflects them.
4. session_undo reverts the last rename in one undo step; session_redo restores it.
5. Bad index (-1, 16, 1.5, missing) and empty/whitespace/missing name are refused with -32602.
6. session_save, stop engine, reopen: scene_list keeps the renamed scenes.
Exit status = number of failed checks.
"""
import argparse, json, math, os, shutil, signal, socket, struct, subprocess, sys, tempfile, time, urllib.request, wave

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5023)
ap.add_argument("--scratch", default=None, help="scratch directory (temp dir if omitted)")
ap.add_argument("--keep", action="store_true", help="keep scratch directory")
a = ap.parse_args()

FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


scratch = os.path.abspath(a.scratch) if a.scratch else tempfile.mkdtemp(prefix="hx-scene-tools-")
if a.scratch and os.path.exists(scratch):
    shutil.rmtree(scratch)
os.makedirs(scratch, exist_ok=True)
sess = os.path.join(scratch, "Demo")
home_dir = os.path.join(scratch, "home")
os.makedirs(home_dir, exist_ok=True)

# Write a short 1-second stereo WAV for cue slots
wav_path = os.path.join(scratch, "loop.wav")
sr = 48000
with wave.open(wav_path, "wb") as wf:
    wf.setnchannels(2)
    wf.setsampwidth(2)
    wf.setframerate(sr)
    frames = bytearray()
    for i in range(sr):
        v = int(8000 * math.sin(2.0 * math.pi * 440.0 * i / sr))
        frames += struct.pack("<hh", v, v)
    wf.writeframes(bytes(frames))

proc = None
req_id = 0


def wait_port_free():
    for i in range(90):
        s = socket.socket()
        try:
            s.bind(("127.0.0.1", a.port))
            return
        except OSError:
            if i == 89:
                sys.exit(f"port {a.port} is in use: pick another with --port")
            time.sleep(0.5)
        finally:
            s.close()


def start(new_session=False):
    global proc
    wait_port_free()
    out_path = os.path.join(scratch, "engine.out")
    open(out_path, "a").write("\n--- start\n")
    env = dict(os.environ)
    env["HOME"] = home_dir
    env["HYPNOMIX_HOME"] = os.path.join(home_dir, ".hypnomix")
    env["HYPNOMIX_APP_HOME"] = os.path.join(home_dir, ".hypnomix-app")
    env["HYPNOMIX_DISKCARE"] = "off"
    cmd = [a.engine]
    if new_session:
        cmd.append("--new")
    cmd += ["--backend", "None (Dummy)", "--port", str(a.port), "--no-websockets", "--parent-pid", str(os.getpid()), sess, "Demo"]
    proc = subprocess.Popen(cmd, stdout=open(out_path, "ab"), stderr=subprocess.STDOUT, env=env)
    t0 = time.time()
    while time.time() - t0 < 60:
        if proc.poll() is not None:
            sys.exit(f"engine exited early ({proc.returncode}); see {out_path}")
        txt = open(out_path, "rb").read().decode("utf-8", "replace")
        if txt.split("--- start")[-1].find("HYPNOMIX-ENGINE READY") >= 0:
            return
        time.sleep(0.25)
    sys.exit(f"engine did not become ready; see {out_path}")


def stop():
    global proc
    if proc is not None and proc.poll() is None:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(timeout=20)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
    proc = None


def mcp_raw(name, arguments=None):
    global req_id
    req_id += 1
    body = json.dumps({
        "jsonrpc": "2.0",
        "id": str(req_id),
        "method": "tools/call",
        "params": {"name": name, "arguments": arguments or {}},
    }).encode("utf-8")
    req = urllib.request.Request(
        f"http://127.0.0.1:{a.port}/mcp",
        data=body,
        headers={"Content-Type": "application/json"},
    )
    with urllib.request.urlopen(req, timeout=30) as resp:
        return json.loads(resp.read().decode("utf-8"))


def mcp(name, arguments=None):
    res = mcp_raw(name, arguments)
    if "error" in res:
        raise RuntimeError(f"{name} failed: {res['error']}")
    return res["result"]["structuredContent"]


try:
    # 1. Start new Demo session and add a track with cue slots
    start(new_session=True)
    tr = mcp("tracks/add", {"name": "Lead", "type": "audio"})
    tid = tr.get("trackId") or tr.get("id") or (tr.get("track") or {}).get("id")
    if not tid:
        tl = mcp("tracks/list")
        tid = next(t["id"] for t in tl["tracks"] if t["name"] == "Lead")
    check("created audio track Lead", bool(tid), tid)

    mcp("cue_set_clip", {"track_id": tid, "slot": 0, "file": wav_path})
    mcp("cue_set_clip", {"track_id": tid, "slot": 1, "file": wav_path})
    cl = mcp("cue_list", {"track_id": tid})
    check("cue slots 0 and 1 populated", len(cl["tracks"]) == 1 and not cl["tracks"][0]["slots"][0]["empty"] and not cl["tracks"][0]["slots"][1]["empty"])

    # 2. scene_list defaults
    sl = mcp("scene_list")
    scenes = sl.get("scenes", [])
    check("scene_list returns 16 scenes", sl.get("count") == 16 and len(scenes) == 16, f"count={sl.get('count')}")
    check("default scene names are Scene 1..Scene 16",
          len(scenes) == 16 and scenes[0]["name"] == "Scene 1" and scenes[15]["name"] == "Scene 16" and scenes[0]["customName"] is None)
    check("default cueMarkerSamples is null", scenes[0].get("cueMarkerSamples") is None and scenes[0].get("cueMarkers") == [])

    # 3. scene_rename
    r0 = mcp("scene_rename", {"index": 0, "name": "Intro"})
    check("scene_rename 0 -> Intro", r0.get("name") == "Intro" and r0.get("previousName") == "Scene 1" and r0.get("changed") is True and r0.get("undoable") is True, str(r0))
    r2 = mcp("scene_rename", {"index": 2, "name": "  Chorus  "})
    check("scene_rename 2 -> trimmed Chorus", r2.get("name") == "Chorus" and r2.get("previousName") == "Scene 3" and r2.get("changed") is True, str(r2))

    sl2 = mcp("scene_list")["scenes"]
    check("scene_list shows renamed scenes", sl2[0]["name"] == "Intro" and sl2[0]["customName"] == "Intro" and sl2[1]["name"] == "Scene 2" and sl2[2]["name"] == "Chorus")

    # 4. Undo / redo
    mcp("session/undo")
    sl_undo = mcp("scene_list")["scenes"]
    check("session_undo reverts scene 2 to Scene 3", sl_undo[2]["name"] == "Scene 3" and sl_undo[2]["customName"] is None and sl_undo[0]["name"] == "Intro")

    mcp("session/redo")
    sl_redo = mcp("scene_list")["scenes"]
    check("session_redo restores scene 2 to Chorus", sl_redo[2]["name"] == "Chorus" and sl_redo[2]["customName"] == "Chorus" and sl_redo[0]["name"] == "Intro")

    # 5. Refusals
    for label, args in (
        ("negative index", {"index": -1, "name": "Bad"}),
        ("index 16 out of range", {"index": 16, "name": "Bad"}),
        ("non-integer index", {"index": 1.5, "name": "Bad"}),
        ("missing index", {"name": "Bad"}),
        ("empty name", {"index": 0, "name": ""}),
        ("whitespace name", {"index": 0, "name": "   "}),
        ("missing name", {"index": 0}),
    ):
        err = mcp_raw("scene_rename", args).get("error")
        check(f"refuses {label}", isinstance(err, dict) and err.get("code") == -32602, str(err))

    # 6. Save and reopen
    mcp("session/save")
    stop()
    start(new_session=False)
    sl_reopen = mcp("scene_list")["scenes"]
    check("reopened session keeps scene names",
          sl_reopen[0]["name"] == "Intro" and sl_reopen[0]["customName"] == "Intro"
          and sl_reopen[1]["name"] == "Scene 2" and sl_reopen[1]["customName"] is None
          and sl_reopen[2]["name"] == "Chorus" and sl_reopen[2]["customName"] == "Chorus",
          f"0={sl_reopen[0]['name']}, 1={sl_reopen[1]['name']}, 2={sl_reopen[2]['name']}")

finally:
    stop()
    if not a.keep and not FAILS and not a.scratch:
        shutil.rmtree(scratch, ignore_errors=True)

print(f"\n# {len(PASSES)} passed, {len(FAILS)} failed", flush=True)
sys.exit(len(FAILS))
