#!/usr/bin/env python3
"""Named serial racks over MCP (RACKS_MAP step 2): rack_create, rack_list, rack_set, rack_delete.

  racks_serial_test.py [--engine hypnomix/engine/engine-dev] [--port 5042] --scratch DIR [--keep]

A new session "Demo" on the Dummy backend. Checks:
  create     wrap 3 ACE plug-ins into a named rack and verify rack_list order
  refuse     non-contiguous indices are refused with a plain sentence
  bypass     rack_set enabled=false turns all 3 off (plugin_get_description)
  undo/redo  session_undo and session_redo flip the rack and all 3 plug-ins cleanly
  persist    save, stop, reopen keeps the rack grouping and state
  reorder    plugin_reorder keeps the rack consistent in rack_list
  remove     plugin_remove shrinks the rack and never points at a missing plug-in
  delete     rack_delete (default keep_plugins=true) unwraps the rack and leaves plug-ins active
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


def start(engine, args, port, log):
    eng = subprocess.Popen([engine, "--backend", "None (Dummy)", "--port", str(port), "--no-websockets",
                            "--parent-pid", str(os.getpid())] + args,
                           stdout=subprocess.PIPE, stderr=open(log, "a"), text=True)
    t0 = time.time()
    while time.time() - t0 < 180:
        line = eng.stdout.readline()
        if not line:
            break
        if line.startswith("HYPNOMIX-ENGINE READY"):
            return eng
        if line.startswith("HYPNOMIX-ENGINE ERROR"):
            print(line.strip())
            break
    eng.kill()
    return None


def stop(eng):
    if eng and eng.poll() is None:
        eng.send_signal(signal.SIGTERM)
        try:
            eng.wait(60)
        except subprocess.TimeoutExpired:
            eng.kill()


def plugin_active(mcp, track_id, idx):
    d = mcp.call("plugin_get_description", {"id": track_id, "pluginIndex": idx})
    p = d.get("plugin", d)
    return bool(p.get("active", p.get("enabled")))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--port", type=int, default=5042)
    ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    scr = Path(a.scratch)
    if scr.exists():
        shutil.rmtree(scr)
    scr.mkdir(parents=True)
    sdir = scr / "Demo"
    log = scr / "engine.log"

    eng = start(a.engine, ["--new", str(sdir), "Demo"], a.port, log)
    if not check("engine starts (new session)", eng is not None, str(log)):
        return 1

    try:
        mcp = MCP(a.port)

        # Create a stereo audio track "Lead"
        tr = mcp.call("tracks_add", {"name": "Lead", "type": "audio", "inputChannels": 2, "outputChannels": 2})
        tid = tr.get("id") or (tr.get("tracks") or tr.get("routes") or tr.get("added") or [{}])[0].get("id")
        if not tid:
            tl = mcp.call("tracks_list")
            lead = next((r for r in tl.get("tracks", tl.get("routes", [])) if r.get("name") == "Lead"), None)
            tid = lead["id"] if lead else ""
        check("track created", bool(tid), tr)

        # Add 3 ACE LV2 plug-ins (discovered via plugin_list_available)
        avail = mcp.call("plugin_list_available", {"search": "ACE"})
        ace_plugins = [p for p in avail.get("plugins", []) if p.get("type", "").lower() == "lv2" and "ACE" in p.get("name", "")]
        check("at least 3 ACE LV2 plug-ins available", len(ace_plugins) >= 3, len(ace_plugins))
        for p in ace_plugins[:3]:
            mcp.call("plugin_add_by_unique_id", {"id": tid, "uniqueId": p["uniqueId"], "type": p["type"]})

        # Refuse non-contiguous indices [0, 2]
        err = mcp.error("rack_create", {"track_id": tid, "name": "Bad Rack", "plugin_indices": [0, 2]})
        check("non-contiguous indices refused", "contiguous" in err.lower(), err)

        # Wrap all 3 plug-ins in a named serial rack
        rk = mcp.call("rack_create", {"track_id": tid, "name": "Vocal Chain", "plugin_indices": [0, 1, 2]})
        rid = rk["rackId"]
        check("rack created with 3 members", len(rk["members"]) == 3 and rk["memberPluginIndices"] == [0, 1, 2], rk)

        # Check rack_list order
        rl = mcp.call("rack_list", {"track_id": tid})
        check("rack_list returns 1 rack in order",
              len(rl["racks"]) == 1 and rl["racks"][0]["rackId"] == rid and
              [m["pluginIndex"] for m in rl["racks"][0]["members"]] == [0, 1, 2], rl)

        # Bypass rack: enabled=false turns all 3 off
        st = mcp.call("rack_set", {"rack_id": rid, "enabled": False, "collapsed": True, "name": "Vocal Strip"})
        check("rack_set returns undoable=true", st.get("undoable") is True and st["enabled"] is False and st["collapsed"] is True and st["name"] == "Vocal Strip", st)
        actives_off = [plugin_active(mcp, tid, i) for i in (0, 1, 2)]
        check("all 3 plug-ins inactive after rack_set enabled=false", actives_off == [False, False, False], actives_off)

        # Undo flips all 3 back on + restores name/collapsed
        mcp.call("session_undo")
        actives_undo = [plugin_active(mcp, tid, i) for i in (0, 1, 2)]
        rl_undo = mcp.call("rack_list", {"track_id": tid})["racks"][0]
        check("session_undo restores rack and all 3 plug-ins active",
              actives_undo == [True, True, True] and rl_undo["enabled"] is True and rl_undo["name"] == "Vocal Chain",
              (actives_undo, rl_undo))

        # Redo flips them off again
        mcp.call("session_redo")
        actives_redo = [plugin_active(mcp, tid, i) for i in (0, 1, 2)]
        rl_redo = mcp.call("rack_list", {"track_id": tid})["racks"][0]
        check("session_redo re-applies rack bypass",
              actives_redo == [False, False, False] and rl_redo["enabled"] is False and rl_redo["name"] == "Vocal Strip",
              (actives_redo, rl_redo))

        # Re-enable before persistence test
        mcp.call("rack_set", {"rack_id": rid, "enabled": True})
        mcp.call("session_save")
        stop(eng)
        eng = None

        # Reopen session and verify rack persists
        eng = start(a.engine, [str(sdir), "Demo"], a.port, log)
        if not check("engine restarts (reopen session)", eng is not None, str(log)):
            return max(1, fail)

        rl_reopen = mcp.call("rack_list", {"track_id": tid})
        check("rack persists across save/reopen",
              len(rl_reopen["racks"]) == 1 and rl_reopen["racks"][0]["rackId"] == rid and
              rl_reopen["racks"][0]["name"] == "Vocal Strip" and
              rl_reopen["racks"][0]["memberPluginIndices"] == [0, 1, 2], rl_reopen)

        # Reorder within rack (move index 0 to index 2) and verify rack_list stays consistent
        orig_pids = [m["processorId"] for m in rl_reopen["racks"][0]["members"]]
        mcp.call("plugin_reorder", {"id": tid, "fromIndex": 0, "toIndex": 2})
        rl_reord = mcp.call("rack_list", {"track_id": tid})["racks"][0]
        reord_pids = [m["processorId"] for m in rl_reord["members"]]
        check("plugin_reorder keeps rack consistent and updates member order",
              rl_reord["memberPluginIndices"] == [0, 1, 2] and reord_pids == [orig_pids[1], orig_pids[2], orig_pids[0]],
              (orig_pids, reord_pids))

        # Test rack_delete with keep_plugins (default true) leaves all 3 active
        dl = mcp.call("rack_delete", {"rack_id": rid})
        check("rack_delete unwraps rack and keeps plug-ins",
              dl.get("deleted") is True and dl.get("keptPlugins") is True and dl.get("removedPlugins") == 0, dl)
        check("rack_list empty after rack_delete", len(mcp.call("rack_list", {"track_id": tid})["racks"]) == 0)
        actives_after_del = [plugin_active(mcp, tid, i) for i in (0, 1, 2)]
        check("all 3 plug-ins remain active after rack_delete keep_plugins", actives_after_del == [True, True, True], actives_after_del)

        # Create a new rack on [0, 1, 2] and test plugin_remove shrinks it, then dissolves when empty
        rk2 = mcp.call("rack_create", {"track_id": tid, "name": "Shrink Test", "plugin_indices": [0, 1, 2]})
        rid2 = rk2["rackId"]
        mcp.call("plugin_remove", {"id": tid, "pluginIndex": 1})
        rl_shrunk = mcp.call("rack_list", {"track_id": tid})["racks"]
        check("plugin_remove shrinks rack to 2 contiguous members",
              len(rl_shrunk) == 1 and rl_shrunk[0]["rackId"] == rid2 and len(rl_shrunk[0]["members"]) == 2 and
              rl_shrunk[0]["memberPluginIndices"] == [0, 1], rl_shrunk)

        mcp.call("plugin_remove", {"id": tid, "pluginIndex": 0})
        mcp.call("plugin_remove", {"id": tid, "pluginIndex": 0})
        rl_dissolved = mcp.call("rack_list", {"track_id": tid})["racks"]
        check("rack dissolves when all members are removed", len(rl_dissolved) == 0, rl_dissolved)

    finally:
        stop(eng)
        if not a.keep and fail == 0:
            shutil.rmtree(scr, ignore_errors=True)

    print(f"# racks_serial_test: {ok} passed, {fail} failed")
    return fail


if __name__ == "__main__":
    sys.exit(main())
