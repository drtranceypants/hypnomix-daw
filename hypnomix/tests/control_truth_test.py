#!/usr/bin/env python3
"""Control truth over MCP: plugin/set_enabled (Enable/bypass port), automation-guarded setters,
and per-control automation state in track/get_info.

  control_truth_test.py [--engine hypnomix/engine/engine-dev] [--port 5070] --scratch DIR [--keep]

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

    def raw(self, name, args=None, timeout=120):
        self.n += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.n, "method": "tools/call",
                           "params": {"name": name, "arguments": args or {}}}).encode()
        req = urllib.request.Request(self.url, body, {"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return json.loads(r.read())

    def call(self, name, args=None, timeout=120):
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
    raise RuntimeError(f"engine did not start (see {log})")


def stop(eng):
    if eng and eng.poll() is None:
        eng.send_signal(signal.SIGTERM)
        try:
            eng.wait(timeout=15)
        except subprocess.TimeoutExpired:
            eng.kill()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(TOP / "hypnomix/engine/engine-dev"))
    ap.add_argument("--port", type=int, default=5070)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    scr = Path(a.scratch).resolve()
    if scr.exists():
        shutil.rmtree(scr)
    scr.mkdir(parents=True)
    sess = scr / "Demo"
    log = scr / "engine.log"

    eng = start(a.engine, ["--new", str(sess), "Demo"], a.port, log)
    try:
        mcp = MCP(a.port)

        # Create a track ("Lead") and a bus ("FX") with a send from Lead -> FX.
        mcp.call("tracks_add", {"type": "audio", "name": "Lead", "count": 1})
        mcp.call("buses_add", {"type": "audio", "name": "FX", "count": 1})
        tl = mcp.call("tracks_list", {"includeHidden": False}).get("tracks", [])
        lead_id = next(t["id"] for t in tl if t["name"] == "Lead")
        bus_id = next(t["id"] for t in tl if t["name"] == "FX")
        mcp.call("track_add_send", {"id": lead_id, "targetId": bus_id, "db": -6.0})

        # ------------------------------------------------------------------
        # 1. plugin/set_enabled with a plug-in that has an Enable port
        # ------------------------------------------------------------------
        av = mcp.call("plugin_list_available", {"search": "ACE Amplifier"}).get("plugins", [])
        check("found_ace_amplifier", len(av) > 0, av)
        uri = av[0]["pluginId"]
        mcp.call("plugin_add_by_plugin_id", {"id": lead_id, "pluginId": uri})
        desc = mcp.call("plugin_get_description", {"id": lead_id, "pluginIndex": 0})
        enable_param = None
        for p in desc.get("parameters", []):
            if p.get("label", "").lower() in ("enable", "enabled"):
                enable_param = p
                break
        check("plugin_has_enable_port", enable_param is not None, desc.get("parameters"))

        if enable_param is not None:
            pidx = enable_param["index"]
            # Turn the Enable port to 0 directly (simulating a saved-off or panel-off plug-in).
            mcp.call("plugin/set_parameter", {"id": lead_id, "pluginIndex": 0, "parameterIndex": pidx, "value": 0.0})
            val0 = mcp.call("plugin_get_description", {"id": lead_id, "pluginIndex": 0})
            p0 = next(p for p in val0["parameters"] if p["index"] == pidx)
            check("plugin_enable_port_set_0", abs(p0["currentValue"] - 0.0) < 1e-3, p0)

            # Now call plugin/set_enabled(True): must report enabled:true AND port reads 1.
            r_on = mcp.call("plugin/set_enabled", {"id": lead_id, "pluginIndex": 0, "enabled": True})
            val1 = mcp.call("plugin_get_description", {"id": lead_id, "pluginIndex": 0})
            p1 = next(p for p in val1["parameters"] if p["index"] == pidx)
            check("plugin_set_enabled_on_truth", r_on.get("enabled") is True and abs(p1["currentValue"] - 1.0) < 1e-3, (r_on, p1))

            # Round trip: off then on.
            r_off = mcp.call("plugin/set_enabled", {"id": lead_id, "pluginIndex": 0, "enabled": False})
            val_off = mcp.call("plugin_get_description", {"id": lead_id, "pluginIndex": 0})
            poff = next(p for p in val_off["parameters"] if p["index"] == pidx)
            check("plugin_set_enabled_off_truth", r_off.get("enabled") is False and abs(poff["currentValue"] - 0.0) < 1e-3, (r_off, poff))

            r_on2 = mcp.call("plugin/set_enabled", {"id": lead_id, "pluginIndex": 0, "enabled": True})
            val_on2 = mcp.call("plugin_get_description", {"id": lead_id, "pluginIndex": 0})
            pon2 = next(p for p in val_on2["parameters"] if p["index"] == pidx)
            check("plugin_set_enabled_on_roundtrip", r_on2.get("enabled") is True and abs(pon2["currentValue"] - 1.0) < 1e-3, (r_on2, pon2))

        # ------------------------------------------------------------------
        # 2. Automation-guarded setters: gain, pan, mute, send
        # ------------------------------------------------------------------
        send_ctrl = None
        alist = mcp.call("automation_list", {"track_id": lead_id})
        for lane in alist.get("controls", []):
            if lane.get("kind") == "send":
                send_ctrl = lane["control"]
                break
        check("found_send_control", send_ctrl is not None, alist)

        # Write short automation lanes and set state to play for gain, pan_azimuth, mute, send.
        mcp.call("automation_write", {
            "track_id": lead_id, "control": "gain", "state": "play", "force": True,
            "points": [[0.0, -3.0], [4.0, -6.0]]
        })
        mcp.call("automation_write", {
            "track_id": lead_id, "control": "pan_azimuth", "state": "play", "force": True,
            "points": [[0.0, 0.0], [4.0, 0.5]]
        })
        mcp.call("automation_write", {
            "track_id": lead_id, "control": "mute", "state": "play", "force": True,
            "points": [[0.0, 0.0], [4.0, 1.0]]
        })
        if send_ctrl:
            mcp.call("automation_write", {
                "track_id": lead_id, "control": send_ctrl, "state": "play", "force": True,
                "points": [[0.0, -6.0], [4.0, -12.0]]
            })

        # In Play the controls move to the lane's value at the playhead a moment later; wait until the
        # readings settle so the "unchanged" checks below compare against the lane's value, not the old one.
        def snap():
            i = mcp.call("track/get_info", {"id": lead_id})
            return (i["fader"]["db"], i["pan"]["position"], i["mute"], tuple(s["db"] for s in i["sends"]))
        prev, t0 = snap(), time.time()
        while time.time() - t0 < 10:
            time.sleep(0.3)
            cur = snap()
            if cur == prev and abs(cur[0] - (-3.0)) < 0.1:
                break
            prev = cur

        # Verify track/get_info reports automation state and has_events for all of them.
        info_play = mcp.call("track/get_info", {"id": lead_id})
        auto_map = info_play.get("automation", {})
        check("track_info_fader_play",
              info_play["fader"].get("automation") == "play" and info_play["fader"].get("has_events") is True
              and auto_map.get("gain", {}).get("automation") == "play"
              and auto_map.get("gain", {}).get("has_events") is True, info_play["fader"])
        check("track_info_pan_play",
              info_play["pan"].get("automation") == "play" and info_play["pan"].get("has_events") is True
              and auto_map.get("pan_azimuth", {}).get("automation") == "play"
              and auto_map.get("pan_azimuth", {}).get("has_events") is True, info_play["pan"])
        check("track_info_mute_play",
              auto_map.get("mute", {}).get("automation") == "play"
              and auto_map.get("mute", {}).get("has_events") is True, auto_map.get("mute"))
        check("track_info_send_play",
              len(info_play["sends"]) >= 1
              and info_play["sends"][0].get("automation") == "play"
              and info_play["sends"][0].get("has_events") is True, info_play["sends"])

        # Each setter must return an error mentioning the control, mode, and manual/automation, and leave value unchanged.
        before_fader = mcp.call("track/get_fader", {"id": lead_id})
        err_gain = mcp.error("track/set_fader", {"id": lead_id, "db": -12.0})
        after_fader = mcp.call("track/get_fader", {"id": lead_id})
        check("fader_blocked_in_play",
              bool(err_gain) and "play" in err_gain.lower() and "manual" in err_gain.lower()
              and abs(before_fader["db"] - after_fader["db"]) < 1e-3, (err_gain, before_fader, after_fader))

        before_pan = info_play["pan"]["position"]
        err_pan = mcp.error("track/set_pan", {"id": lead_id, "position": 0.9})
        after_pan = mcp.call("track/get_info", {"id": lead_id})["pan"]["position"]
        check("pan_blocked_in_play",
              bool(err_pan) and "play" in err_pan.lower() and "manual" in err_pan.lower()
              and abs(before_pan - after_pan) < 1e-3, (err_pan, before_pan, after_pan))

        before_mute = info_play["mute"]
        err_mute = mcp.error("track/set_mute", {"id": lead_id, "value": not before_mute})
        after_mute = mcp.call("track/get_info", {"id": lead_id})["mute"]
        check("mute_blocked_in_play",
              bool(err_mute) and "play" in err_mute.lower() and "manual" in err_mute.lower()
              and before_mute == after_mute, (err_mute, before_mute, after_mute))

        before_send = info_play["sends"][0]["db"]
        err_send = mcp.error("track/set_send_level", {"id": lead_id, "sendIndex": 0, "db": -24.0})
        after_send = mcp.call("track/get_info", {"id": lead_id})["sends"][0]["db"]
        check("send_blocked_in_play",
              bool(err_send) and "play" in err_send.lower() and "manual" in err_send.lower()
              and abs(before_send - after_send) < 1e-3, (err_send, before_send, after_send))

        # Switch all four to Manual: setters must now succeed and update values, and track/get_info must show manual.
        for ctrl in ["gain", "pan_azimuth", "mute"] + ([send_ctrl] if send_ctrl else []):
            mcp.call("automation_set_state", {"track_id": lead_id, "control": ctrl, "state": "manual"})

        f_ok = mcp.call("track/set_fader", {"id": lead_id, "db": -12.0})
        check("fader_works_in_manual", abs(f_ok["db"] - (-12.0)) < 0.2 and f_ok.get("automation") == "manual", f_ok)

        p_ok = mcp.call("track/set_pan", {"id": lead_id, "position": 0.8})
        check("pan_works_in_manual", abs(p_ok["pan"]["position"] - 0.8) < 0.02 and p_ok["pan"].get("automation") == "manual", p_ok["pan"])

        m_ok = mcp.call("track/set_mute", {"id": lead_id, "value": True})
        check("mute_works_in_manual", m_ok.get("mute") is True, m_ok)

        s_ok = mcp.call("track/set_send_level", {"id": lead_id, "sendIndex": 0, "db": -18.0})
        check("send_works_in_manual", abs(s_ok["db"] - (-18.0)) < 0.2 and s_ok.get("automation") == "manual", s_ok)

        info_man = mcp.call("track/get_info", {"id": lead_id})
        check("track_info_manual_after_switch",
              info_man["automation"]["gain"]["automation"] == "manual"
              and info_man["automation"]["gain"]["has_events"] is True
              and info_man["automation"]["mute"]["automation"] == "manual", info_man["automation"])

        # Touch/Latch: the fader is free while stopped and refused while the transport rolls (not touched).
        mcp.call("automation_set_state", {"track_id": lead_id, "control": "gain", "state": "touch"})
        t_stop = mcp.error("track/set_fader", {"id": lead_id, "db": -10.0})
        check("fader_touch_stopped_works", t_stop == "", t_stop)
        mcp.call("transport_loop_location_samples", {"startSample": 0, "endSample": 48000 * 30})
        mcp.call("transport_loop_toggle", {"enabled": True})
        mcp.call("transport_play")
        t0 = time.time()
        while time.time() - t0 < 10 and not mcp.call("transport_get_state").get("rolling"):
            time.sleep(0.1)
        err_touch = mcp.error("track/set_fader", {"id": lead_id, "db": -14.0})
        check("fader_blocked_in_touch_rolling", "touch" in err_touch.lower() and "manual" in err_touch.lower(), err_touch)
        mcp.call("automation_set_state", {"track_id": lead_id, "control": "gain", "state": "latch"})
        err_latch = mcp.error("track/set_fader", {"id": lead_id, "db": -14.0})
        check("fader_blocked_in_latch_rolling", "latch" in err_latch.lower() and "manual" in err_latch.lower(), err_latch)
        mcp.call("automation_set_state", {"track_id": lead_id, "control": "gain", "state": "manual"})
        m_roll = mcp.error("track/set_fader", {"id": lead_id, "db": -14.0})
        check("fader_manual_rolling_works", m_roll == "", m_roll)
        mcp.call("transport_stop")

        # A plug-in parameter with a lane shows its state in track/get_info and in the plug-in entry.
        pl_lane = next((c for c in mcp.call("automation_list", {"track_id": lead_id}).get("controls", [])
                        if c.get("kind") == "plugin" and c.get("name", "").endswith(": Gain")), None)
        check("found_plugin_gain_lane", pl_lane is not None)
        if pl_lane:
            mcp.call("automation_write", {"track_id": lead_id, "control": pl_lane["control"], "state": "play",
                                          "force": True, "points": [[0.0, 0.0], [4.0, -6.0]]})
            info_pl = mcp.call("track/get_info", {"id": lead_id})
            want = {"label": "Gain", "automation": "play", "has_events": True}
            in_map = [p for p in info_pl["automation"]["plugins"] if p.get("pluginIndex") == 0]
            in_entry = info_pl["plugins"][0].get("parameterAutomation", [])
            check("track_info_plugin_lane_play",
                  any(all(p.get(k) == v for k, v in want.items()) for p in in_map)
                  and any(all(p.get(k) == v for k, v in want.items()) for p in in_entry), (in_map, in_entry))

    finally:
        stop(eng)
        if not a.keep and fail == 0:
            shutil.rmtree(scr, ignore_errors=True)

    print(f"# {ok} ok, {fail} failed")
    return fail


if __name__ == "__main__":
    sys.exit(main())
