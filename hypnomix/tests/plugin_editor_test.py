#!/usr/bin/env python3
"""Tests for native plug-in editor windows (r24-eng-plugin-editor-windows):
- plugin_editor_open on an LV2 without UI returns "this plug-in has no window; use its controls".
- plugin_editor_state reports open=false when no window is open.
- plugin_editor_close succeeds cleanly when no window is open.
- If a system Apple AudioUnit (e.g. AUBandpass / AUDelay) is available, tests open -> state -> close.
- Never scans user VST3/VST2 folders (HYPNOMIX_VST3_PATH and HYPNOMIX_VST2_PATH point to scratch dirs).
"""
import argparse
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5162)
ap.add_argument("--scratch", default=None)
a = ap.parse_args()
a.engine = os.path.abspath(a.engine)  # the engine runs with cwd=scratch (run_all.sh passes a relative path)

FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


scratch = os.path.abspath(a.scratch or tempfile.mkdtemp(prefix="plugin-editor-"))
os.makedirs(scratch, exist_ok=True)
home_dir = os.path.join(scratch, "home")
hx_home = os.path.join(scratch, "hx_home")
hx_app = os.path.join(scratch, "hx_app")
vst3_dir = os.path.join(scratch, "vst3")
vst2_dir = os.path.join(scratch, "vst2")
session_dir = os.path.join(scratch, "EditorDemo")
for d in (home_dir, hx_home, hx_app, vst3_dir, vst2_dir):
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d, exist_ok=True)
shutil.rmtree(session_dir, ignore_errors=True)

env = dict(os.environ)
env.update({
    "HOME": home_dir,
    "HYPNOMIX_HOME": hx_home,
    "HYPNOMIX_APP_HOME": hx_app,
    "HYPNOMIX_DISKCARE": "off",
    "HYPNOMIX_VST3_PATH": vst3_dir,
    "HYPNOMIX_VST2_PATH": vst2_dir,
    "HYPNOMIX_AU_MANU_FILTER": "appl",
    "LV2_PATH": os.path.join(TOP, "build", "libs", "LV2"),
})

out_path = os.path.join(scratch, "engine.out")
err_path = os.path.join(scratch, "engine.err")
cmd = [a.engine, "--new", "--backend", "None (Dummy)", "--port", str(a.port), "--no-websockets", session_dir, "EditorDemo"]
proc = subprocess.Popen(cmd, env=env, cwd=scratch, stdout=open(out_path, "w"), stderr=open(err_path, "w"))

N = [0]


def tool(name, arguments=None, timeout=60):
    N[0] += 1
    body = json.dumps({
        "jsonrpc": "2.0",
        "id": N[0],
        "method": "tools/call",
        "params": {"name": name, "arguments": arguments or {}},
    }).encode()
    req = urllib.request.Request(
        f"http://127.0.0.1:{a.port}/mcp",
        data=body,
        headers={"Content-Type": "application/json", "Accept": "application/json, text/event-stream"},
    )
    r = json.loads(urllib.request.urlopen(req, timeout=timeout).read())
    if "error" in r:
        return None, r["error"].get("message", str(r["error"]))
    res = r.get("result", {})
    if res.get("isError"):
        return None, json.dumps(res)[:400]
    return res.get("structuredContent", res), None


try:
    ready = False
    t0 = time.time()
    while time.time() - t0 < 120:
        if os.path.exists(out_path) and "HYPNOMIX-ENGINE READY" in open(out_path).read():
            ready = True
            break
        if proc.poll() is not None:
            break
        time.sleep(0.2)
    check("engine starts in isolated scratch environment", ready,
          (open(out_path).read() + open(err_path).read())[-400:] if not ready else "")

    if ready:
        _, tr_err = tool("tracks_add", {"type": "audio", "name": "EdTrack", "count": 1, "inputChannels": 2, "outputChannels": 2})
        tl, tl_err = tool("tracks_list", {"includeHidden": True})
        track_id = next((t.get("id", "") for t in (tl or {}).get("tracks", []) if t.get("name") == "EdTrack"), "")
        check("created audio track", tr_err is None and tl_err is None and bool(track_id), tr_err or tl_err or "")

        # 1. Add LV2 plug-in (a-delay) -> plugin_editor_open must refuse with exact message
        _, add_err = tool("plugin_add", {"id": track_id, "uniqueId": "urn:ardour:a-delay"})
        check("added LV2 a-delay to track", add_err is None, str(add_err or ""))

        st0, st0_err = tool("plugin_editor_state", {"track": track_id, "plugin": 0})
        check("plugin_editor_state reports open=false initially",
              st0_err is None and st0 and st0.get("open") is False,
              st0_err or json.dumps(st0))

        _, open_err = tool("plugin_editor_open", {"track": track_id, "plugin": 0})
        check("plugin_editor_open refuses LV2 without window with exact message",
              open_err is not None and "this plug-in has no window; use its controls" in open_err,
              str(open_err))

        cl0, cl0_err = tool("plugin_editor_close", {"track": track_id, "plugin": 0})
        check("plugin_editor_close succeeds cleanly when closed",
              cl0_err is None and cl0 and cl0.get("open") is False,
              cl0_err or json.dumps(cl0))

        # 2. Scan Apple system AUs only (HYPNOMIX_AU_MANU_FILTER=appl) and test open/state/close/teardown
        scan_start, scan_err = tool("plugin_rescan", {"formats": ["au"], "force": True})
        if scan_err is None and scan_start and scan_start.get("started"):
            deadline = time.time() + 60.0
            while time.time() < deadline:
                st_scan, st_scan_err = tool("plugin_scan_status")
                if st_scan_err is not None or not (st_scan or {}).get("scanning"):
                    break
                time.sleep(0.1)

        au_list, au_err = tool("plugin_list_available", {"type": "au"})
        aus = (au_list or {}).get("plugins", [])
        apple_aus = [p for p in aus if "Apple" in (p.get("creator") or "")]
        check("AU list after the Apple-only scan (HYPNOMIX_AU_MANU_FILTER=appl)", au_err is None, au_err or "")
        if au_err is None and not apple_aus:
            print("skip - no Apple system AU found, so the AU open/state/close part did not run "
                  f"(creators seen: {sorted(set(p.get('creator', '') for p in aus))[:5]})", flush=True)
        elif apple_aus:
            print(f"info - {len(apple_aus)} Apple system AUs found", flush=True)
        if apple_aus:
            # Prefer a simple effect like AUDelay or AUBandpass
            au = next((p for p in apple_aus if p.get("name") in ("AUDelay", "AUBandpass", "AUHighpass")), apple_aus[0])
            _, au_add_err = tool("plugin_add", {"id": track_id, "uniqueId": au["uniqueId"]})
            check("added Apple system AU to track", au_add_err is None,
                  au_add_err or f"{au.get('name')} ({au.get('creator')})")
            if au_add_err is None:
                op, op_err = tool("plugin_editor_open", {"track": track_id, "plugin": 1})
                check("system Apple AU plugin_editor_open succeeds",
                      op_err is None and op and op.get("open") is True and "EdTrack - " in op.get("title", ""),
                      op_err or json.dumps(op))
                # Let the 16ms Cocoa pump run a few ticks while open
                time.sleep(0.15)
                st1, st1_err = tool("plugin_editor_state", {"track": track_id, "plugin": 1})
                check("system Apple AU plugin_editor_state reports open=true",
                      st1_err is None and st1 and st1.get("open") is True,
                      st1_err or json.dumps(st1))
                cl1, cl1_err = tool("plugin_editor_close", {"track": track_id, "plugin": 1})
                check("system Apple AU plugin_editor_close closes window",
                      cl1_err is None and cl1 and cl1.get("open") is False and cl1.get("closed") is True,
                      cl1_err or json.dumps(cl1))

                # Teardown on plugin_remove while editor is open
                op2, op2_err = tool("plugin_editor_open", {"track": track_id, "plugin": 1})
                _, rem_err = tool("plugin_remove", {"id": track_id, "pluginIndex": 1})
                time.sleep(0.1)
                info_after_rem, info_rem_err = tool("session_get_info")
                check("plugin_remove tears down open AU editor cleanly",
                      op2_err is None and rem_err is None and info_rem_err is None and info_after_rem is not None,
                      op2_err or rem_err or info_rem_err or "")

                # Teardown on track_remove while editor is open
                _, au_add2_err = tool("plugin_add", {"id": track_id, "uniqueId": au["uniqueId"]})
                op3, op3_err = tool("plugin_editor_open", {"track": track_id, "plugin": 1})
                _, del_err = tool("track_remove", {"id": track_id, "confirm": True})
                time.sleep(0.1)
                info_after_del, info_del_err = tool("session_get_info")
                check("track_remove tears down open AU editor cleanly",
                      au_add2_err is None and op3_err is None and del_err is None and info_del_err is None and info_after_del is not None,
                      au_add2_err or op3_err or del_err or info_del_err or "")

                # Leave an editor open for session-close teardown (verified by clean SIGTERM exit)
                _, tr2_err = tool("tracks_add", {"type": "audio", "name": "CloseTrack", "count": 1, "inputChannels": 2, "outputChannels": 2})
                tl2, _ = tool("tracks_list", {"includeHidden": True})
                track2_id = next((t.get("id", "") for t in (tl2 or {}).get("tracks", []) if t.get("name") == "CloseTrack"), "")
                if tr2_err is None and track2_id:
                    _, au_add3_err = tool("plugin_add", {"id": track2_id, "uniqueId": au["uniqueId"]})
                    op4, op4_err = tool("plugin_editor_open", {"track": track2_id, "plugin": 0})
                    check("opened AU editor before session close",
                          au_add3_err is None and op4_err is None and (op4 or {}).get("open") is True,
                          au_add3_err or op4_err or json.dumps(op4))
finally:
    if proc.poll() is None:
        proc.send_signal(signal.SIGTERM)
        try:
            rc = proc.wait(30)
            check("engine exits cleanly on SIGTERM with open AU editor", rc == 0, f"rc={rc}")
        except subprocess.TimeoutExpired:
            proc.kill()
            check("engine exits cleanly on SIGTERM with open AU editor", False, "timeout")

print(f"\n{len(PASSES)} passed, {len(FAILS)} failed  (scratch {scratch})")
sys.exit(len(FAILS))
