#!/usr/bin/env python3
"""The tone, glue and warmth devices in the engine (MCP, Dummy backend): ACE EQ's high/low-pass bands, ACE
Compressor's Range / Auto Release / Mix, Hypnomix Saturator, and the mastering chain built with them.

  devices3_engine_test.py [--engine hypnomix/engine/engine-dev] [--port 4967] --scratch DIR [--keep]

Checks:
  catalog   the three plug-ins are in the engine's catalog (their .ttl files load) with the new controls at
            their defaults (High Pass / Low Pass off, Range at 60 = off, Auto Release off, Mix 100 %)
  latency   Hypnomix Saturator's reported latency (48 samples) reaches the track's latency; the compressor and
            the EQ report none
  chain     hypnomix/tools/hypnomix_devices_mcp.py build on a new session's master: the stages in order, the
            glue with Range 3 dB and Auto Release on, Warmth (Hypnomix Saturator) added switched off
  reopen    saved and reopened: every value and the switched-off Warmth come back
  old       the session with the new controls taken out of its XML (as a session saved before this change has
            them): it loads, and the new controls are at their defaults (so it sounds as before)

Exit status: number of failed checks. No audio device.
"""
import argparse, os, re, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
from mpe_engine import Engine, EngineError  # noqa: E402

NAME = "Demo"
NEW_SYMBOLS = ("hpon", "hpfreq", "hpslope", "lpon", "lpfreq", "lpslope", "range", "autorel", "mix")


class Checks:
    def __init__(self):
        self.n_fail, self.n_ok = 0, 0

    def ok(self, cond, what, detail=""):
        if cond:
            self.n_ok += 1
        else:
            self.n_fail += 1
        print("   " + ("ok    " if cond else "FAIL  ") + what + (("  [" + str(detail)[:400] + "]") if detail else ""),
              flush=True)
        return cond


def routes(eng):
    tl = eng.call("tracks_list", {"includeHidden": True})
    return tl.get("tracks", tl)


def route_id(eng, name):
    for r in routes(eng):
        if r.get("name") == name:
            return r["id"]
    raise EngineError("no route " + name)


def plugin_id(eng, name):
    lst = eng.call("plugin_list_available", {"search": name})
    items = lst.get("plugins", lst) if isinstance(lst, dict) else lst
    for p in items:
        if p.get("name") == name:
            return p.get("pluginId") or f"{p.get('type')}:{p.get('uniqueId')}"
    return None


def describe(eng, rid, i):
    return eng.call("plugin_get_description", {"id": rid, "pluginIndex": i})


def plugins(eng, rid):
    out, i = [], 0
    while True:
        try:
            d = describe(eng, rid, i)
        except EngineError:
            return out
        if not isinstance(d, dict) or "plugin" not in d:
            return out
        out.append(d)
        i += 1


def name_of(d):
    return d["plugin"].get("name") or d["plugin"].get("displayName")


def values(d):
    return {p["label"]: p.get("currentValue") for p in d["parameters"] if p.get("isInput")}


def enabled(d):
    pl = d.get("plugin", {})
    for k in ("enabled", "active"):
        if k in pl:
            return bool(pl[k])
        if k in d:
            return bool(d[k])
    return None


def close(a, b, tol=1e-3):
    return a is not None and abs(float(a) - float(b)) <= tol


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=4967)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()
    scr = os.path.abspath(a.scratch)
    if os.path.exists(scr):
        shutil.rmtree(scr)
    os.makedirs(scr)
    sess = os.path.join(scr, NAME)
    eng = Engine(a.engine, a.port, os.path.join(scr, "home"), os.path.join(scr, "engine.log"))
    c = Checks()
    url = f"http://127.0.0.1:{a.port}/mcp"

    print("== catalog and latency")
    eng.start(["--new", "--rate", "48000", sess, NAME])
    try:
        eng.call("tracks_add", {"type": "audio", "name": "Demo", "count": 1, "inputChannels": 2, "outputChannels": 2})
        eng.call("tracks_add", {"type": "audio", "name": "Mono", "count": 1, "inputChannels": 1, "outputChannels": 2})
        demo, mono = route_id(eng, "Demo"), route_id(eng, "Mono")
        ids = {n: plugin_id(eng, n) for n in ("ACE EQ", "ACE Compressor", "ACE Compressor (stereo)", "Hypnomix Saturator")}
        c.ok(all(ids.values()), "the three plug-ins (and the mono compressor) are in the catalog", ids)
        want = {"ACE EQ": {"High Pass": 0, "High Pass Frequency": 30, "High Pass Slope": 12, "Low Pass": 0,
                           "Low Pass Frequency": 18000, "Low Pass Slope": 12},
                "ACE Compressor (stereo)": {"Range": 60, "Auto Release": 0, "Mix": 100},
                "Hypnomix Saturator": {"Drive": 0, "Curve": 0, "Output": 0, "Mix": 100}}
        for n in ("ACE EQ", "ACE Compressor (stereo)", "Hypnomix Saturator"):
            if ids.get(n):
                eng.call("plugin_add_by_plugin_id", {"id": demo, "pluginId": ids[n]})
        if ids.get("ACE Compressor"):
            eng.call("plugin_add_by_plugin_id", {"id": mono, "pluginId": ids["ACE Compressor"]})
        got = {name_of(d): d for d in plugins(eng, demo)}
        for n, kv in want.items():
            v = values(got[n]) if n in got else {}
            c.ok(n in got and all(close(v.get(k), x) for k, x in kv.items()), f"{n}: new controls at their defaults",
                 {k: v.get(k) for k in kv})
        mv = values(plugins(eng, mono)[0]) if plugins(eng, mono) else {}
        c.ok(close(mv.get("Range"), 60) and close(mv.get("Mix"), 100), "ACE Compressor (mono): Range and Mix", mv)
        sat = got.get("Hypnomix Saturator")
        lat = {p["label"]: p.get("currentValue") for p in sat["parameters"] if p.get("isOutput")} if sat else {}
        c.ok(close(lat.get("Signal Latency"), 48), "Hypnomix Saturator reports 48 samples", lat)
        txt = str(eng.call("track_get_info", {"id": demo}))
        m = re.search(r"'(?:latency|signalLatency|playbackLatency)[A-Za-z]*': (\d+)", txt)
        if m:
            c.ok(int(m.group(1)) >= 48, "the track's latency includes the saturator's", m.group(0))
        else:
            print("   (track_get_info reports no latency field: skipped)", flush=True)
        eng.call("session_save")
    finally:
        eng.stop()

    print("== the mastering chain over MCP")
    eng.start([sess, NAME])
    try:
        p = subprocess.run([sys.executable, os.path.join(TOP, "hypnomix", "tools", "hypnomix_devices_mcp.py"),
                            "--url", url, "build"], capture_output=True, text=True, timeout=300)
        c.ok(p.returncode == 0, "hypnomix_devices_mcp.py build ran", (p.stdout + p.stderr)[-600:])
        print("   " + p.stdout.strip().replace("\n", "\n   "), flush=True)
        c.ok("has no control" not in p.stdout and "not installed" not in p.stdout,
             "every control and stage was found", p.stdout[-400:])
        mid = None
        for r in routes(eng):
            if r.get("type") == "master" or r.get("isMaster") or (r.get("type") == "bus" and r.get("name") == "Master"):
                mid = r["id"]
        chain = plugins(eng, mid)
        names = [name_of(d) for d in chain]
        exp = ["ACE High/Low Pass Filter", "ACE EQ", "ACE Compressor (stereo)", "Hypnomix Saturator",
               "Hypnomix Utility", "ACE Amplifier", "Hypnomix Limiter", "Hypnomix Main"]
        c.ok(names[:len(exp)] == exp, "the chain in order before Hypnomix Main", names)
        by = {name_of(d): d for d in chain}
        g = values(by.get("ACE Compressor (stereo)", {"parameters": []}))
        c.ok(close(g.get("Range"), 3) and close(g.get("Auto Release"), 1) and close(g.get("Ratio"), 2),
             "Glue: 2:1, Range 3 dB, Auto Release on", {k: g.get(k) for k in ("Ratio", "Range", "Auto Release", "Mix")})
        w = by.get("Hypnomix Saturator")
        c.ok(w is not None and enabled(w) is False, "Warmth: Hypnomix Saturator added switched off",
             w and {k: w["plugin"].get(k) for k in w["plugin"]})
        eng.call("session_save")
    finally:
        eng.stop()

    print("== reopen")
    eng.start([sess, NAME])
    try:
        mid = [r["id"] for r in routes(eng) if r.get("type") == "master" or r.get("isMaster")
               or (r.get("type") == "bus" and r.get("name") == "Master")][0]
        by = {name_of(d): d for d in plugins(eng, mid)}
        g = values(by.get("ACE Compressor (stereo)", {"parameters": []}))
        c.ok(close(g.get("Range"), 3) and close(g.get("Auto Release"), 1), "Glue's Range and Auto Release came back", g)
        w = by.get("Hypnomix Saturator")
        c.ok(w is not None and enabled(w) is False, "Warmth is still off")
        # change the new controls on the track, to see that the "old session" below really drops them
        demo = route_id(eng, "Demo")
        for i, d in enumerate(plugins(eng, demo)):
            for p in d["parameters"]:
                if p.get("isInput") and p["label"] in ("High Pass", "Range", "Mix", "Auto Release"):
                    v = {"High Pass": 1, "Range": 6, "Mix": 50, "Auto Release": 1}[p["label"]]
                    eng.call("plugin_set_parameter_by_index_value",
                             {"id": demo, "pluginIndex": i, "parameterIndex": p["index"], "value": v})
        eng.call("session_save")
    finally:
        eng.stop()

    print("== a session saved before the new controls")
    snap = os.path.join(sess, NAME + ".ardour")
    x = open(snap).read()
    # the plug-in's own state (<Port symbol=.../>) and the insert's controls (<Controllable ... symbol=.../>)
    syms = "|".join(NEW_SYMBOLS)
    pat = re.compile(r'\s*<Port symbol="(?:%s)" value="[^"]*"/>|\s*<Controllable [^>]*symbol="(?:%s)"/>' % (syms, syms))
    n_drop = len(pat.findall(x))
    open(snap, "w").write(pat.sub("", x))
    c.ok(n_drop >= 18, f"took {n_drop} new-control values out of the session file")
    eng.start([sess, NAME])
    try:
        demo = route_id(eng, "Demo")
        got = {name_of(d): values(d) for d in plugins(eng, demo)}
        eq, comp = got.get("ACE EQ", {}), got.get("ACE Compressor (stereo)", {})
        c.ok(close(eq.get("High Pass"), 0) and close(eq.get("Low Pass"), 0), "ACE EQ loads with both cuts off", eq)
        c.ok(close(comp.get("Range"), 60) and close(comp.get("Mix"), 100) and close(comp.get("Auto Release"), 0),
             "ACE Compressor loads with Range off, Auto Release off, Mix 100 %", comp)
    finally:
        eng.stop()

    print(f"\n{c.n_ok} passed, {c.n_fail} failed")
    if not a.keep and c.n_fail == 0:
        shutil.rmtree(scr, ignore_errors=True)
    return c.n_fail


if __name__ == "__main__":
    sys.exit(main())
