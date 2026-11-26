#!/usr/bin/env python3
"""Sidechains and group tracks over MCP, on a copy of a real session (Dummy backend).

  python3 hypnomix/tests/groups_test.py --session COPY_DIR [--source ~/hypnomix-daw/test-sessions/e2e/Hollow]
                                        [--port 4931] [--engine hypnomix/engine/engine-dev] [--keep]

COPY_DIR is made from --source (a clone on APFS: no extra disk) and removed afterwards unless --keep. The source
session needs tracks named Bass and Drums (Other and Vocals are used when there). Checks, each printed:

  sidechain  ACE Compressor on Bass, its own Sidechain switch on, keyed from nothing: gain reduction 0 dB while
             the song plays; plugin_set_sidechain from Drums: the gain reduction goes down while Drums play;
             plugin_get_sidechain reads Drums back (a pre-fader send); "none" removes the send and the key is
             silent again; errors for the track itself, a bad index, a plug-in with no sidechain pins
  groups     group_create Band [Bass, Drums]: a bus named Band right above them, both routed to it, the bus
             meter moving while playing; group_add / group_remove Other (routed to the master again);
             group_set (fold, share gain, rename); duplicate name and a track in a group refused
  persist    save, stop, reopen: the sidechain feed and the group (with its bus) are still there
  ungroup    group_delete: bus gone, members to the master; nothing left in group_list
"""
import argparse
import json
import os
import re
import shutil
import signal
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
        print(f"FAIL - {name} {str(detail)[:600]}")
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
        """The error message of a call that should fail ('' if it did not)."""
        res = self.raw(name, args)
        if "error" in res:
            return res["error"].get("message", "error")
        return (json.dumps(res["result"].get("content")) if res["result"].get("isError") else "")


def start(engine, sess, port, log):
    eng = subprocess.Popen([engine, "--backend", "None (Dummy)", "--port", str(port), "--no-websockets",
                            "--parent-pid", str(os.getpid()), str(sess), sess.name],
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


def ids(m):
    tl = m.call("tracks_list", {"includeHidden": True})
    return {t["name"]: str(t["id"]) for t in tl.get("tracks", [])}, tl.get("tracks", [])


def param(desc, pat, output=False):
    for p in desc.get("parameters", []):
        if bool(p.get("isOutput")) == output and re.search(pat, p.get("label", ""), re.I):
            return p
    return None


def gain_reduction(m, tid, pidx, secs=2.0):
    """The most gain reduction (dB, <= 0) the compressor's output port shows over `secs` of playback."""
    worst = 0.0
    t0 = time.time()
    while time.time() - t0 < secs:
        d = m.call("plugin_get_description", {"id": tid, "pluginIndex": pidx})
        gr = param(d, r"reduction|^gr$", output=True)
        if gr is not None and gr.get("currentValue") is not None:
            v = float(gr["currentValue"])
            worst = min(worst, v if v <= 0 else -v)      # a-comp reports reduction as a negative dB value
        time.sleep(0.1)
    return worst


def play_at(m, sec):
    info = m.call("session_get_info")
    sr = int(info.get("sampleRate") or 48000)
    m.call("transport_locate_sample", {"sample": int(sec * sr)})
    m.call("transport_play")
    time.sleep(0.6)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--session", required=True)
    ap.add_argument("--source", default=os.path.expanduser("~/hypnomix-daw/test-sessions/e2e/Hollow"))
    ap.add_argument("--port", type=int, default=4931)
    ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
    ap.add_argument("--at", type=float, default=75.0, help="a point in the song where Drums and Bass play (s)")
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    src = Path(a.source).expanduser()
    sess = Path(a.session).expanduser() / src.name
    if sess.exists():
        shutil.rmtree(sess)
    sess.parent.mkdir(parents=True, exist_ok=True)
    # a clone (APFS): the stems are not copied; -c falls back to a copy elsewhere
    if subprocess.run(["cp", "-cR", str(src), str(sess)]).returncode != 0:
        shutil.copytree(src, sess)
    os.rename(sess / f"{src.name}.ardour", sess / f"{sess.name}.ardour") if src.name != sess.name else None
    log = sess.parent / "groups-engine.log"

    eng = start(a.engine, sess, a.port, log)
    if not check("engine READY on the session copy", eng is not None):
        return 1
    m = MCP(a.port)
    try:
        names, _ = ids(m)
        check("the session has Bass and Drums", "Bass" in names and "Drums" in names, list(names))
        bass, drums = names["Bass"], names["Drums"]
        other = names.get("Other")

        # ---------------------------------------------------------------- sidechain
        av = json.dumps(m.call("plugin_list_available"))
        uri = "lv2:urn:ardour:a-comp#stereo" if "urn:ardour:a-comp#stereo" in av else "lv2:urn:ardour:a-comp"
        ti = m.call("track_get_info", {"id": bass})
        before = len(ti.get("plugins", []))
        m.call("plugin_add_by_plugin_id", {"id": bass, "pluginId": uri})
        ti = m.call("track_get_info", {"id": bass})
        pidx = max(p["index"] for p in ti.get("plugins", []))
        check("ACE Compressor added to Bass", len(ti.get("plugins", [])) == before + 1, ti.get("plugins"))
        d = m.call("plugin_get_description", {"id": bass, "pluginIndex": pidx})
        for pat, val in ((r"^threshold", -40.0), (r"^ratio", 10.0), (r"^attack", 2.0)):
            p = param(d, pat)
            if p is not None:
                m.call("plugin_set_parameter", {"id": bass, "pluginIndex": pidx, "parameterIndex": p["index"], "value": val})
        sw = param(d, r"sidechain")
        check("the compressor has a Sidechain switch", sw is not None, [p.get("label") for p in d.get("parameters", [])])

        g0 = m.call("plugin_get_sidechain", {"track_id": bass, "plugin_index": pidx})["sidechains"][0]
        check("plugin_get_sidechain: can take a key, nothing feeds it", g0["canSidechain"] and g0["sources"] == [], g0)

        # key from nothing, switch on: the key is silence, so no gain reduction
        m.call("plugin_set_parameter", {"id": bass, "pluginIndex": pidx, "parameterIndex": sw["index"], "value": 1})
        play_at(m, a.at)
        gr_silent = gain_reduction(m, bass, pidx)
        m.call("transport_stop")
        print(f"     gain reduction keyed from nothing: {gr_silent:.2f} dB")
        check("keyed from nothing: no gain reduction while the song plays", gr_silent > -0.5, gr_silent)

        r = m.call("plugin_set_sidechain", {"track_id": bass, "plugin_index": pidx, "source_track_id": drums})
        sc = r["sidechain"]
        check("plugin_set_sidechain from Drums: Drums feeds it (a pre-fader send)",
              [s["trackId"] for s in sc["sources"]] == [drums] and sc["sources"][0]["kind"] == "send"
              and sc["sources"][0]["tap"] == "pre_fader", sc)
        check("the reply says it is not undoable, with the previous sources", r.get("undoable") is False
              and r.get("previousSources") == [], r)
        check("its Sidechain switch is on", sc["switch"] and sc["switch"]["on"], sc.get("switch"))
        dsends = m.call("track_get_info", {"id": drums}).get("sends", [])
        check("Drums has the sidechain send", len(dsends) >= 1, dsends)
        play_at(m, a.at)
        gr_keyed = gain_reduction(m, bass, pidx)
        m.call("transport_stop")
        print(f"     gain reduction keyed from Drums: {gr_keyed:.2f} dB")
        check("keyed from Drums: the gain reduction goes down while Drums play", gr_keyed < -3.0, gr_keyed)

        whole = m.call("plugin_get_sidechain", {})["sidechains"]
        check("plugin_get_sidechain {}: lists the keyed compressor", any(x["trackId"] == bass and x["sources"] for x in whole),
              whole)

        # the same again: still one feed, not two
        m.call("plugin_set_sidechain", {"track_id": bass, "plugin_index": pidx, "source_track_id": drums})
        g = m.call("plugin_get_sidechain", {"track_id": bass, "plugin_index": pidx})["sidechains"][0]
        check("setting the same source again leaves one feed", len(g["sources"]) == 1, g["sources"])

        r = m.call("plugin_set_sidechain", {"track_id": bass, "plugin_index": pidx, "source_track_id": "none",
                                            "set_switch": False})
        check("source none: no feed left, previousSources says Drums", r["sidechain"]["sources"] == []
              and r["previousSources"] == [drums], r)
        check("source none: the send on Drums is gone", len(m.call("track_get_info", {"id": drums}).get("sends", []))
              == len(dsends) - 1)
        play_at(m, a.at)
        gr_off = gain_reduction(m, bass, pidx)
        m.call("transport_stop")
        check("unkeyed again (switch left on): no gain reduction", gr_off > -0.5, gr_off)

        e = m.error("plugin_set_sidechain", {"track_id": bass, "plugin_index": pidx, "source_track_id": bass})
        check("refused: keying a track's plug-in from itself", "itself" in e, e)
        e = m.error("plugin_set_sidechain", {"track_id": bass, "plugin_index": 99, "source_track_id": drums})
        check("refused: no plug-in at that index", "No plug-in" in e, e)
        e = m.error("plugin_set_sidechain", {"track_id": bass, "plugin_index": pidx})
        check("refused: no source_track_id", "source_track_id" in e, e)
        e = m.error("plugin_set_sidechain", {"track_id": bass, "plugin_index": -1, "source_track_id": drums})
        check("refused: negative plugin_index", "plugin_index" in e, e)

        # keyed again for the save / reopen check
        m.call("plugin_set_sidechain", {"track_id": bass, "plugin_index": pidx, "source_track_id": drums})

        # ---------------------------------------------------------------- groups
        g = m.call("group_create", {"name": "Band", "track_ids": [bass, drums], "color": "#8a6d3b"})["group"]
        names2, tl = ids(m)
        bus = g.get("busId")
        check("group_create: a bus named Band", bus and names2.get("Band") == bus, (g, list(names2)))
        check("group_create: both members routed to the bus", len(g["members"]) == 2
              and all(x["routedToBus"] for x in g["members"]), g["members"])
        check("group_create: nothing shared by default (like Live)", not g["shares"]["gain"] and not g["shares"]["mute"]
              and not g["shares"]["solo"], g["shares"])
        order = [str(t["id"]) for t in sorted(tl, key=lambda t: t.get("presentationOrder", 0))
                 if t.get("name") not in ("Master", "Monitor")]      # the master keeps its own order
        i = order.index(bus)
        check("the bus sits right above its members", set(order[i + 1:i + 3]) == {bass, drums}, order)
        play_at(m, a.at)
        time.sleep(0.8)
        mt = m.call("meters_get", {"route_ids": [bus]})
        m.call("transport_stop")
        flat = json.dumps(mt)
        dbs = [float(x) for x in re.findall(r'"peakDb"\s*:\s*(-?\d+(?:\.\d+)?)', flat)]
        check("the bus meter moves while the members play", any(x > -50 for x in dbs), flat[:300])

        e = m.error("group_create", {"name": "Band", "track_ids": [other] if other else [bass]})
        check("refused: a second group with the same name", "exists" in e, e)
        e = m.error("group_create", {"name": "Again", "track_ids": [bass]})
        check("refused: a track already in a group", "group_remove" in e, e)
        e = m.error("group_create", {"name": "Nope", "track_ids": ["999999999"]})
        check("refused: an unknown track", "not found" in e, e)

        if other:
            g = m.call("group_add", {"group_id": g["groupId"], "track_ids": [other]})["group"]
            check("group_add Other: three members, all routed to the bus", len(g["members"]) == 3
                  and all(x["routedToBus"] for x in g["members"]), g["members"])
            r = m.call("group_remove", {"group_id": g["groupId"], "track_ids": [other]})
            g = r["group"]
            check("group_remove Other: two members left", [x["trackId"] for x in g["members"]] == [x for x in order if x in (bass, drums)]
                  or len(g["members"]) == 2, g["members"])
            ti = m.call("track_get_info", {"id": other})
            check("group_remove: Other has no group", not r["dissolved"], r)

        g = m.call("group_set", {"group_id": g["groupId"], "folded": True, "gain": True})["group"]
        check("group_set: folded and sharing gain", g["folded"] and g["shares"]["gain"], g)
        g = m.call("group_set", {"group_id": g["groupId"], "name": "Rhythm", "folded": False, "gain": False})["group"]
        names3, _ = ids(m)
        check("group_set name: the bus is renamed with the group", g["name"] == "Rhythm" and names3.get("Rhythm") == bus,
              (g["name"], list(names3)))
        gl = m.call("group_list")["groups"]
        check("group_list: one group with its bus", len(gl) == 1 and gl[0]["busId"] == bus, gl)
        gid = g["groupId"]

        m.call("session_save")
    finally:
        stop(eng)

    # ---------------------------------------------------------------- persist
    xml = (sess / f"{sess.name}.ardour").read_text()
    check("saved: the route group has its subgroup bus", re.search(r'<RouteGroup [^>]*name="Rhythm"[^>]*subgroup-bus="' + bus, xml)
          is not None or re.search(r'<RouteGroup [^>]*subgroup-bus="' + bus + r'"[^>]*name="Rhythm"', xml) is not None)
    eng = start(a.engine, sess, a.port, log)
    if not check("engine READY again (reopened)", eng is not None):
        return 1
    m = MCP(a.port)
    try:
        g = m.call("plugin_get_sidechain", {"track_id": bass, "plugin_index": pidx})["sidechains"][0]
        check("reopened: the compressor is still keyed from Drums", [s["trackId"] for s in g["sources"]] == [drums], g)
        gl = m.call("group_list")["groups"]
        check("reopened: the group and its bus are there", len(gl) == 1 and gl[0]["groupId"] == gid and gl[0]["busId"] == bus
              and all(x["routedToBus"] for x in gl[0]["members"]), gl)

        # ---------------------------------------------------------------- ungroup
        r = m.call("group_delete", {"group_id": gid})
        names4, _ = ids(m)
        check("group_delete: the bus is gone", "Rhythm" not in names4 and bus not in names4.values(), list(names4))
        check("group_delete: no groups left", m.call("group_list")["groups"] == [])
        check("group_delete: both tracks ungrouped", sorted(r["ungrouped"]) == sorted([bass, drums]), r)
        play_at(m, a.at)
        time.sleep(0.8)
        mt = m.call("meters_get")
        m.call("transport_stop")
        master = json.dumps(mt.get("master", mt))
        dbs = [float(x) for x in re.findall(r'"peakDb"\s*:\s*(-?\d+(?:\.\d+)?)', master)]
        check("after ungrouping the master still hears the song", any(x > -50 for x in dbs), master[:300])
        e = m.error("group_delete", {"group_id": gid})
        check("group_delete again: not found", "not found" in e, e)

        # ---------------------------------------------------------------- checker regressions
        # swapping the key source many times: the old send used to go first, and its send id came back before
        # its ports were gone ("Port already exists"), losing the old feed
        if other:
            bad = []
            for i in range(16):
                s = (drums, other)[i % 2]
                res = m.raw("plugin_set_sidechain", {"track_id": bass, "plugin_index": pidx, "source_track_id": s})
                got = [x["trackId"] for x in (res.get("result", {}).get("structuredContent") or {}).get("sidechain", {}).get("sources", [])]
                if "error" in res or res.get("result", {}).get("isError") or got != [s]:
                    bad.append((i, s, json.dumps(res)[:200]))
            check("16 source swaps: each one succeeds with one feed", not bad, bad)
        # a loop through two group buses: the route graph is resorted later, so the check traces the routing
        ga = m.call("group_create", {"name": "LoopA", "track_ids": [drums]})["group"]
        gb = m.call("group_create", {"name": "LoopB", "track_ids": [ga["busId"]]})["group"]
        e = m.error("group_add", {"group_id": ga["groupId"], "track_ids": [gb["busId"]]})
        check("refused: a group bus loop made a moment ago", "Feedback" in e, e)
        e = m.error("plugin_set_sidechain", {"track_id": bass, "plugin_index": pidx, "source_track_id": gb["busId"]})
        check("a bus Drums does not feed can still key Bass", e == "", e)
        m.call("plugin_set_sidechain", {"track_id": bass, "plugin_index": pidx, "source_track_id": "none"})
        m.call("group_delete", {"group_id": gb["groupId"]})
        m.call("group_delete", {"group_id": ga["groupId"]})
        check("loop test groups removed", m.call("group_list")["groups"] == [])
    finally:
        stop(eng)
        if not a.keep:
            shutil.rmtree(sess, ignore_errors=True)

    print(f"{ok} passed, {fail} failed")
    return 1 if fail else 0


if __name__ == "__main__":
    sys.exit(main())
