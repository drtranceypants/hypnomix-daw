#!/usr/bin/env python3
"""Hypnomix Probe / Main and the mastering chain, driven over MCP (the documented recipe, runnable).

  hypnomix_devices_mcp.py readings [--route NAME]   every Hypnomix Probe / Main and its readings, now
  hypnomix_devices_mcp.py probes                    put a Hypnomix Probe last (before the fader) on every track
                                                    that has none, and Hypnomix Main on the master
  hypnomix_devices_mcp.py build                     the mastering chain before Hypnomix Main on the master
  hypnomix_devices_mcp.py match [--rounds 4]        Match target: plays, listens 8 s a round, turns Drive

Options: --url (default http://127.0.0.1:4820/mcp, or $HYPNOMIX_MCP_URL). Python 3 standard library only.

The recipe, tool by tool (what the web UI and the Assistant do):
  1. tracks_list {includeHidden: true}            the routes; the master is the "bus" named "Master"
  2. plugin_list_available {search: "Hypnomix"}   the pluginId of Hypnomix Probe / Main / Bass Mono ("Lua:...")
  3. plugin_add_by_plugin_id {id, pluginId}       with no position it goes just before the fader (pre-fader, last)
  4. plugin_get_description {id, pluginIndex}     the readings are the parameters with isOutput true; their
                                                  currentValue is the live value (refreshed every 100 ms)
  5. plugin_set_parameter_by_index_value          the song card (Target LUFS ...) and the chain's settings, by the
                                                  parameter's "index" from plugin_get_description
Match target reads Main's "Block" and "Momentary LUFS" ten times a second, gates the 400 ms values over 8 s (BS.1770:
-70 LUFS absolute, -10 LU relative), adds the master fader (track_get_fader), and moves the Drive (ACE Amplifier,
parameter "Gain") by the difference: at most +6 dB a round (1.3x after round one, like the REAPER chain), 4 rounds,
done within 0.4 LU. In Ardour itself the same is the Lua action "Hypnomix: Match target (one round)".
"""
import argparse, json, math, os, sys, time, urllib.request

URL = os.environ.get("HYPNOMIX_MCP_URL", "http://127.0.0.1:4820/mcp")

# the same chain as share/scripts/hypnomix_master_chain.lua: (stage, plug-in search, uniqueId hint, {label: value})
CHAIN = [
    ("Low cut", "ACE High/Low Pass Filter", None,
     {"High Pass Steepness": 1, "High Pass Cut off frequency": 25, "High Pass Resonance": 0.7071, "Low Pass Steepness": 0}),
    ("Tone", "ACE EQ", "urn:ardour:a-eq",
     {"Frequency L": 90, "Gain L": 0, "Frequency 1": 300, "Gain 1": 0, "Frequency 2": 3000, "Gain 2": 0,
      "Frequency H": 10000, "Gain H": 0, "Master Gain": 0, "Filter 3": 0, "Filter 4": 0}),
    ("Glue", "ACE Compressor (stereo)", "urn:ardour:a-comp#stereo",
     {"Attack": "glue_attack", "Release": 150, "Knee": 2, "Ratio": 2, "Threshold": -12, "Makeup": 0,
      "Range?": 3, "Auto Release?": 1, "Mix?": 100}),
    ("Warmth?", "Hypnomix Saturator", "urn:hypnomix:saturator", {"Drive": 0, "Curve": 0, "Output": 0, "Mix": 100}),
    ("Width", "Hypnomix Utility", "urn:hypnomix:utility", {"Bass Mono": 1, "Bass Mono Frequency": 120, "Width": 100}),
    ("Drive", "ACE Amplifier", None, {"Gain": 0}),
    ("Limiter", "Hypnomix Limiter", "urn:hypnomix:limiter",
     {"Gain": 0, "Ceiling": "ceiling", "Release": "release", "Lookahead": 1.5, "True Peak": 1}),
]
# A trailing "?" marks what an older build may lack: a control (left as it is) or a stage (left out). Warmth is
# added switched off (plugin_set_enabled false), as in the Live chain.
OFF = {"Warmth"}
# an older Hypnomix without the LV2 devices: the same fallbacks as the Lua action
FALLBACK = {
    "Hypnomix Utility": [("Hypnomix Bass Mono", {"Mono below": 120})],
    "Hypnomix Limiter": [("x42-dpl Digital Peak Limiter Stereo", {"Input Gain": 0, "Threshold": "ceiling",
                                                                   "Release": "release_s"}),
                         ("ACE Compressor (stereo)", {"Attack": 0.1, "Release": "release", "Knee": 0, "Ratio": 20,
                                                      "Threshold": "ceiling", "Makeup": 0})],
}
CHARACTER = {0: {"release": 120, "glue_attack": 30}, 1: {"release": 60, "glue_attack": 30},
             2: {"release": 20, "glue_attack": 10}}


class MCP:
    def __init__(self, url):
        self.url, self.n = url, 0

    def call(self, name, **args):
        self.n += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.n, "method": "tools/call",
                           "params": {"name": name, "arguments": args}}).encode()
        req = urllib.request.Request(self.url, body, {"Content-Type": "application/json",
                                                      "Accept": "application/json, text/event-stream"})
        with urllib.request.urlopen(req, timeout=30) as r:
            d = json.loads(r.read().decode())
        if "error" in d:
            raise RuntimeError(f"{name}: {d['error'].get('message')}")
        res = d.get("result", {})
        if res.get("isError"):
            raise RuntimeError(f"{name}: {res.get('content', [{}])[0].get('text')}")
        if "structuredContent" in res:
            return res["structuredContent"]
        txt = (res.get("content") or [{}])[0].get("text", "")
        try:
            return json.loads(txt)
        except ValueError:
            return txt


def routes(m):
    return m.call("tracks_list", includeHidden=True).get("tracks", [])


def master(m):
    # tracks_list reports the master as type "bus" (route_type_string has no "master"), and Ardour names it
    # _("Master"), which a translated build may change: take an explicit flag when the server has one, else the name
    for r in routes(m):
        if r.get("type") == "master" or r.get("isMaster") or (r.get("type") == "bus" and r.get("name") == "Master"):
            return r
    raise SystemExit('this session has no master bus (no bus in tracks_list is named "Master")')


def plugins(m, rid):
    """[(pluginIndex, description)] of a route's plug-ins."""
    out, i = [], 0
    while True:
        try:
            d = m.call("plugin_get_description", id=rid, pluginIndex=i)
        except RuntimeError:
            return out
        if not isinstance(d, dict) or "plugin" not in d:
            return out
        out.append((i, d))
        i += 1


def name_of(d):
    return d["plugin"].get("name") or d["plugin"].get("displayName")


def values(d, outputs=True):
    return {p["label"]: p.get("currentValue") for p in d["parameters"] if bool(p.get("isOutput")) == outputs}


def param_index(d, label):
    for p in d["parameters"]:
        if p["label"] == label and p.get("isInput"):
            return p["index"]
    return None


def plugin_id(m, search, required=True):
    lst = m.call("plugin_list_available", search=search)
    items = lst.get("plugins", lst) if isinstance(lst, dict) else lst
    for p in items:
        if p.get("name") == search:
            return p.get("pluginId") or f"{p.get('type')}:{p.get('uniqueId')}"
    if required:
        raise SystemExit(f"{search} is not installed")
    return None


def find(m, rid, name):
    for i, d in plugins(m, rid):
        if name_of(d) == name:
            return i, d
    return None, None


# ---------------------------------------------------------------- commands
def cmd_readings(m, a):
    for r in routes(m):
        if a.route and r.get("name") != a.route:
            continue
        for i, d in plugins(m, r["id"]):
            if name_of(d) in ("Hypnomix Probe", "Hypnomix Main"):
                v = values(d)
                card = {k: x for k, x in values(d, outputs=False).items()}
                print(f"{r['name']} [{i}] {name_of(d)}  " + json.dumps({"card": card, "readings": v}))


def cmd_probes(m, a):
    probe, main = plugin_id(m, "Hypnomix Probe"), plugin_id(m, "Hypnomix Main")
    for r in routes(m):
        if r.get("type") in ("audio", "midi", "audio_track", "midi_track") or r.get("type", "").endswith("track"):
            if find(m, r["id"], "Hypnomix Probe")[0] is None:
                m.call("plugin_add_by_plugin_id", id=r["id"], pluginId=probe)
                print(f"{r['name']}: Hypnomix Probe added")
    mr = master(m)
    if find(m, mr["id"], "Hypnomix Main")[0] is None:
        m.call("plugin_add_by_plugin_id", id=mr["id"], pluginId=main)
        print("master: Hypnomix Main added")


def cmd_build(m, a):
    mr = master(m)
    mi, md = find(m, mr["id"], "Hypnomix Main")
    if mi is None:
        m.call("plugin_add_by_plugin_id", id=mr["id"], pluginId=plugin_id(m, "Hypnomix Main"))
        mi, md = find(m, mr["id"], "Hypnomix Main")
    card = values(md, outputs=False)
    ch = CHARACTER.get(int(round(card.get("Limiter", 0) or 0)), CHARACTER[0])
    var = {"ceiling": card.get("Ceiling dBTP", -1), **ch}
    var["release_s"] = var["release"] / 1000.0
    if mi > 0 and not a.replace:
        raise SystemExit(f"the master has {mi} plug-in(s) before Hypnomix Main: run with --replace to remove them")
    # find every plug-in (or its fallback) before removing anything, so a missing one leaves the master as it was
    steps = []
    for stage, search, _uid, sets in CHAIN:
        optional = stage.endswith("?")
        stage = stage.rstrip("?")
        pid = plugin_id(m, search, required=False)
        for alt, alt_sets in ([] if pid else FALLBACK.get(search, [])):
            pid = plugin_id(m, alt, required=False)
            if pid:
                search, sets = alt, alt_sets
                break
        if not pid and optional:
            print(f"  {stage}: {search} is not installed, left out")
            continue
        if not pid:
            raise SystemExit(f"{search} is not installed")
        steps.append((stage, pid, sets))
    for _ in range(mi):
        m.call("plugin_remove", id=mr["id"], pluginIndex=0)
    for pos, (stage, pid, sets) in enumerate(steps):
        m.call("plugin_add_by_plugin_id", id=mr["id"], pluginId=pid, position=pos)
        d = m.call("plugin_get_description", id=mr["id"], pluginIndex=pos)
        for label, v in sets.items():
            optional = label.endswith("?")
            label = label.rstrip("?")
            idx = param_index(d, label)
            if idx is None:
                print(f"  {stage}: {name_of(d)} has no control {label!r}" + (" (an older build)" if optional else ""))
                continue
            m.call("plugin_set_parameter_by_index_value", id=mr["id"], pluginIndex=pos, parameterIndex=idx,
                   value=float(var[v] if isinstance(v, str) else v))
        if stage in OFF:
            m.call("plugin_set_enabled", id=mr["id"], pluginIndex=pos, enabled=False)
        print(f"{stage}: {name_of(d)}" + (" (off)" if stage in OFF else ""))


def gated(ms):
    lk = lambda e: -0.691 + 10 * math.log10(e) if e > 0 else -200
    g1 = [e for e in ms if lk(e) > -70]
    if not g1:
        return -120.0
    rel = lk(sum(g1) / len(g1)) - 10
    g2 = [e for e in g1 if lk(e) > rel]
    return lk(sum(g2) / len(g2)) if g2 else -120.0


def cmd_match(m, a):
    mr = master(m)
    mi, md = find(m, mr["id"], "Hypnomix Main")
    if mi is None:
        raise SystemExit("put Hypnomix Main on the master first (build)")
    di = None
    for i, d in plugins(m, mr["id"]):
        if i < mi and name_of(d) == "ACE Amplifier":
            di = i
    if di is None:
        raise SystemExit("no Drive (ACE Amplifier) before Hypnomix Main: build the chain first")
    target = values(md, outputs=False).get("Target LUFS", -14)
    started = not m.call("transport_get_state").get("rolling", False)
    if started:
        m.call("transport_play")
    try:
        for rnd in range(1, a.rounds + 1):
            seen, ms, t0 = None, [], time.time()
            while len(ms) < a.blocks and time.time() - t0 < a.blocks / 10 + 10:
                v = values(m.call("plugin_get_description", id=mr["id"], pluginIndex=mi))
                b = v.get("Block")
                if seen is not None and b != seen and v.get("Momentary LUFS", -120) > -120:   # a new 100 ms block
                    ms.append(10 ** ((v["Momentary LUFS"] + 0.691) / 10))
                seen = b
                time.sleep(0.1)
            fader = m.call("track_get_fader", id=mr["id"])
            fdb = fader.get("db", fader.get("fader", {}).get("db", 0)) if isinstance(fader, dict) else 0
            L = gated(ms[4:]) + (fdb or 0)                 # the first 400 ms window still holds the old gain
            if L < -60:
                print("the master is silent: play the song, then match again"); return 1
            dd = m.call("plugin_get_description", id=mr["id"], pluginIndex=di)
            gi = param_index(dd, "Gain")
            gain = next(p["currentValue"] for p in dd["parameters"] if p["index"] == gi)
            diff = target - L
            print(f"round {rnd}: master {L:.1f} LUFS, target {target:.1f}, Drive {gain:.1f} dB")
            if abs(diff) < 0.4:
                print("on target"); return 0
            step = min(diff * (1.3 if rnd > 1 else 1), 6) if diff > 0 else max(diff, -6)
            new = max(-20.0, min(20.0, gain + step))
            m.call("plugin_set_parameter_by_index_value", id=mr["id"], pluginIndex=di, parameterIndex=gi, value=new)
        print("not on target after the last round: the limiter may be working hard (lower the target)")
        return 2
    finally:
        if started:
            m.call("transport_stop")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--url", default=URL)
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("readings"); r.add_argument("--route")
    sub.add_parser("probes")
    b = sub.add_parser("build"); b.add_argument("--replace", action="store_true")
    mt = sub.add_parser("match"); mt.add_argument("--rounds", type=int, default=4); mt.add_argument("--blocks", type=int, default=80)
    a = ap.parse_args(argv)
    m = MCP(a.url)
    return {"readings": cmd_readings, "probes": cmd_probes, "build": cmd_build, "match": cmd_match}[a.cmd](m, a) or 0


if __name__ == "__main__":
    sys.exit(main())
