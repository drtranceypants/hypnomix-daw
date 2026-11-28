#!/usr/bin/env python3
"""Stress-test plugin_remove over MCP on the Dummy backend while transport rolls.

  plugin_remove_test.py [--engine hypnomix/engine/engine-dev] [--port 5074] --scratch DIR [--keep]

Checks:
  bundled   add and remove each bundled ACE and Hypnomix LV2 plug-in 20 times while the
            Dummy transport rolls; engine stays up and session stays consistent
  active    add, tweak parameters while transport rolls, and remove without crashing
  cardinal  if Cardinal FX / Cardinal Synth LV2 is installed, add and remove it while the
            transport rolls (skipped with a reason if not installed)

Exit status: number of failed checks. No audio device.
"""
import argparse
import os
import shutil
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
from mpe_engine import Engine, EngineError  # noqa: E402

NAME = "Demo"
ITERATIONS = 20

BUNDLED_PREFIXES = ("ACE ", "Hypnomix ")
CARDINAL_NAMES = ("Cardinal FX", "Cardinal Synth")


class Checks:
    def __init__(self):
        self.n_fail, self.n_ok = 0, 0

    def ok(self, cond, what, detail=""):
        if cond:
            self.n_ok += 1
        else:
            self.n_fail += 1
        msg = "   " + ("ok    " if cond else "FAIL  ") + what
        if detail:
            msg += "  [" + str(detail)[:400] + "]"
        print(msg, flush=True)
        return cond

    def skip(self, what, reason):
        print(f"   SKIP  {what}  [{reason}]", flush=True)


def list_available_plugins(eng):
    lst = eng.call("plugin_list_available", {})
    return lst.get("plugins", lst) if isinstance(lst, dict) else lst


def plugin_id_of(p):
    return p.get("pluginId") or f"{p.get('type')}:{p.get('uniqueId')}"


def create_track(eng, name="Lead"):
    eng.call("tracks_add", {"type": "audio", "name": name, "count": 1, "inputChannels": 2, "outputChannels": 2})
    tl = eng.call("tracks_list", {"includeHidden": False})
    for r in tl.get("tracks", tl):
        if r.get("name") == name:
            return r["id"]
    raise EngineError("could not find created track " + name)


def plugin_count(eng, rid):
    i = 0
    while True:
        try:
            d = eng.call("plugin_get_description", {"id": rid, "pluginIndex": i})
        except EngineError:
            return i
        if not isinstance(d, dict) or "plugin" not in d:
            return i
        i += 1


def add_and_remove_cycle(eng, rid, pid, count):
    for _ in range(count):
        eng.call("plugin_add_by_plugin_id", {"id": rid, "pluginId": pid})
        rem = eng.call("plugin_remove", {"id": rid, "pluginIndex": 0})
        if not isinstance(rem, dict) or not rem.get("removed"):
            return False, f"unexpected remove reply: {rem}"
        if rem.get("plugins"):
            return False, f"plugins not empty after remove: {rem.get('plugins')}"
    return True, ""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=5074)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    os.makedirs(args.scratch, exist_ok=True)
    sess_dir = os.path.join(args.scratch, NAME)
    if os.path.exists(sess_dir):
        shutil.rmtree(sess_dir)

    # Isolate HOME / HYPNOMIX_HOME / HYPNOMIX_APP_HOME in scratch
    iso_home = os.path.join(args.scratch, "home")
    os.makedirs(iso_home, exist_ok=True)
    os.environ["HOME"] = iso_home
    os.environ["HYPNOMIX_HOME"] = os.path.join(args.scratch, "hm_home")
    os.environ["HYPNOMIX_APP_HOME"] = os.path.join(args.scratch, "hm_app")
    os.environ["HYPNOMIX_DISKCARE"] = "off"

    ck = Checks()
    eng = Engine(args.engine, args.port, iso_home, os.path.join(args.scratch, "engine.log"))
    try:
        eng.start(["--new", "--rate", "48000", sess_dir, NAME])
        rid = create_track(eng, "Lead")
        ck.ok(bool(rid), "created audio track Lead")

        # Start Dummy transport rolling
        eng.call("transport_play", {})
        time.sleep(0.1)

        all_plugins = list_available_plugins(eng)
        lv2_plugins = [p for p in all_plugins if str(p.get("type", "")).lower() == "lv2"]

        bundled = [
            p for p in lv2_plugins
            if any(p.get("name", "").startswith(pref) for pref in BUNDLED_PREFIXES)
        ]
        ck.ok(len(bundled) > 0, f"found bundled LV2 plug-ins ({len(bundled)})")

        for p in bundled:
            pname = p.get("name", "unknown")
            pid = plugin_id_of(p)
            ok, detail = add_and_remove_cycle(eng, rid, pid, ITERATIONS)
            ck.ok(ok, f"add/remove {pname} x{ITERATIONS} while rolling", detail)

        ck.ok(plugin_count(eng, rid) == 0, "session consistent: 0 plug-ins remain after bundled stress")

        # Active parameter update + immediate remove while rolling
        if bundled:
            sample = bundled[0]
            pid = plugin_id_of(sample)
            eng.call("plugin_add_by_plugin_id", {"id": rid, "pluginId": pid})
            desc = eng.call("plugin_get_description", {"id": rid, "pluginIndex": 0})
            params = [pr for pr in desc.get("parameters", []) if pr.get("isInput")]
            if params:
                pr = params[0]
                mid = (float(pr.get("min", 0.0)) + float(pr.get("max", 1.0))) * 0.5
                eng.call("plugin_set_parameter", {
                    "id": rid, "pluginIndex": 0,
                    "parameterIndex": pr.get("index", 0), "value": mid,
                })
            rem = eng.call("plugin_remove", {"id": rid, "pluginIndex": 0})
            ck.ok(bool(rem.get("removed")) and plugin_count(eng, rid) == 0,
                  f"remove {sample.get('name')} immediately after parameter edit while rolling")

        # Guarded Cardinal test (reproduces the Studio AppKit main-thread destruction crash)
        cardinals = [p for p in lv2_plugins if p.get("name") in CARDINAL_NAMES]
        if cardinals:
            for p in cardinals:
                pname = p.get("name")
                pid = plugin_id_of(p)
                ok, detail = add_and_remove_cycle(eng, rid, pid, 5)
                ck.ok(ok, f"add/remove {pname} x5 while rolling (main-thread teardown)", detail)
            ck.ok(plugin_count(eng, rid) == 0, "session consistent after Cardinal removal")
        else:
            ck.skip("Cardinal FX/Synth remove while rolling", "Cardinal LV2 not installed in catalog")

        eng.call("transport_stop", {})
        tl = eng.call("tracks_list", {"includeHidden": False})
        ck.ok(isinstance(tl, dict) and len(tl.get("tracks", [])) >= 1, "engine responsive and session intact")
    finally:
        eng.stop()
        if not args.keep and ck.n_fail == 0:
            shutil.rmtree(args.scratch, ignore_errors=True)

    print(f"# plugin_remove_test: {ck.n_ok} ok, {ck.n_fail} failed", flush=True)
    return ck.n_fail


if __name__ == "__main__":
    sys.exit(main())
