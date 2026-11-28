#!/usr/bin/env python3
"""Save and reopen round-trip test: build a session with everything MCP can set,
capture full state, save, close, reopen, diff field by field, then save and reopen a second time.

  save_reopen_test.py [--engine hypnomix/engine/engine-dev] [--port 5152] --scratch DIR [--keep]

Exit status: number of failed checks.
"""
import argparse
import json
import math
import os
import shutil
import signal
import socket
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

import numpy as np
import soundfile as sf

TOP = Path(__file__).resolve().parents[2]
ok = fail = 0


def check(name, cond, detail=""):
    global ok, fail
    if cond:
        ok += 1
        print(f"ok   - {name}", flush=True)
    else:
        fail += 1
        print(f"FAIL - {name} {str(detail)[:900]}", flush=True)
    return cond


class MCP:
    def __init__(self, port):
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.n = 0

    def raw(self, name, args=None, timeout=120):
        self.n += 1
        body = json.dumps({
            "jsonrpc": "2.0",
            "id": self.n,
            "method": "tools/call",
            "params": {"name": name, "arguments": args or {}},
        }).encode()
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


def wait_port_free(port, timeout=45):
    t0 = time.time()
    while time.time() - t0 < timeout:
        s = socket.socket()
        try:
            s.bind(("127.0.0.1", port))
            return True
        except OSError:
            time.sleep(0.5)
        finally:
            s.close()
    return False


def start_engine(engine, args, port, log, env):
    if not wait_port_free(port):
        raise RuntimeError(f"port {port} still in use")
    eng = subprocess.Popen(
        [engine, "--backend", "None (Dummy)", "--port", str(port), "--no-websockets",
         "--parent-pid", str(os.getpid())] + args,
        stdout=subprocess.PIPE,
        stderr=open(log, "a"),
        text=True,
        env=env,
    )
    t0 = time.time()
    while time.time() - t0 < 180:
        line = eng.stdout.readline()
        if not line:
            break
        if line.startswith("HYPNOMIX-ENGINE READY"):
            return eng
        if line.startswith("HYPNOMIX-ENGINE ERROR"):
            print(line.strip(), flush=True)
            break
    eng.kill()
    return None


def stop_engine(eng):
    if eng and eng.poll() is None:
        eng.send_signal(signal.SIGTERM)
        try:
            eng.wait(60)
        except subprocess.TimeoutExpired:
            eng.kill()


def write_stereo_tone(path, sr, secs, freq, dbfs):
    t = np.arange(int(sr * secs)) / sr
    sig = (10 ** (dbfs / 20.0) * np.sin(2.0 * math.pi * freq * t)).astype(np.float32)
    stereo = np.stack([sig, sig * 0.8], axis=1)
    sf.write(str(path), stereo, sr, subtype="PCM_24")


def find_plugin_id(avail, preferred_ids):
    plugins = avail.get("plugins", avail) if isinstance(avail, dict) else avail
    by_id = {}
    for p in plugins:
        pid = p.get("pluginId") or p.get("uniqueId") or ""
        by_id[pid] = p
    for pref in preferred_ids:
        if pref in by_id:
            return pref
    for p in plugins:
        pid = p.get("pluginId") or p.get("uniqueId") or ""
        for pref in preferred_ids:
            if pref in pid:
                return pid
    return None


def build_session(m, audio_dir, sr=48000):
    wav_a = audio_dir / "tone_a.wav"
    wav_b = audio_dir / "tone_b.wav"
    wav_loop = audio_dir / "loop_a.wav"
    write_stereo_tone(wav_a, sr, 4.0, 440.0, -12.0)
    write_stereo_tone(wav_b, sr, 4.0, 660.0, -18.0)
    write_stereo_tone(wav_loop, sr, 2.0, 220.0, -14.0)

    # 1. Tracks of each kind + buses
    m.call("tracks_add", {"type": "audio", "count": 1, "name": "Lead", "inputChannels": 2, "outputChannels": 2})
    m.call("tracks_add", {"type": "audio", "count": 1, "name": "Bass", "inputChannels": 2, "outputChannels": 2})
    m.call("tracks_add", {"type": "audio", "count": 1, "name": "Drums", "inputChannels": 2, "outputChannels": 2})
    m.call("tracks_add", {"type": "audio", "count": 1, "name": "Takes", "inputChannels": 2, "outputChannels": 2})
    m.call("tracks_add", {"type": "audio", "count": 1, "name": "Loops", "inputChannels": 2, "outputChannels": 2})
    m.call("tracks_add", {"type": "midi", "count": 1, "name": "Synth"})
    m.call("buses_add", {"type": "audio", "count": 1, "name": "Reverb", "inputChannels": 2, "outputChannels": 2})
    m.call("buses_add", {"type": "midi", "count": 1, "name": "MidiBus"})

    tracks = {t["name"]: t["id"] for t in m.call("tracks_list", {"includeHidden": True})["tracks"]}
    lead_id = tracks["Lead"]
    bass_id = tracks["Bass"]
    drums_id = tracks["Drums"]
    takes_id = tracks["Takes"]
    loops_id = tracks["Loops"]
    synth_id = tracks["Synth"]
    reverb_id = tracks["Reverb"]

    # 2. Rename, colors, faders, pans, solo/mute/rec-enable/rec-safe
    m.call("track_rename", {"id": lead_id, "newName": "LeadVox"})
    m.call("track_set_color", {"track_id": lead_id, "color": "#cc3344"})
    m.call("track_set_color", {"track_id": bass_id, "color": "#228855"})
    m.call("track_set_color", {"track_id": synth_id, "color": "#4466dd"})
    m.call("track_set_color", {"track_id": reverb_id, "color": "#aa7722"})

    m.call("track_set_fader_db", {"id": lead_id, "db": -3.25})
    m.call("track_set_fader_db", {"id": bass_id, "db": -5.5})
    m.call("track_set_fader_db", {"id": reverb_id, "db": -8.0})
    m.call("track_set_pan", {"id": lead_id, "position": 0.25})
    m.call("track_set_pan", {"id": drums_id, "position": 0.75})

    m.call("track_set_mute", {"id": bass_id, "value": True})
    m.call("track_set_solo", {"id": lead_id, "value": True})
    m.call("track_set_rec_enable", {"id": drums_id, "value": True})
    m.call("track_set_rec_safe", {"id": synth_id, "value": True})

    # 3. Group (with subgroup bus) + group_set
    grp = m.call("group_create", {
        "name": "Rhythm",
        "track_ids": [bass_id, drums_id],
        "gain": True,
        "relative": True,
        "mute": True,
        "solo": False,
        "color": "#336699",
    })
    gid = grp.get("groupId") or grp.get("group", {}).get("groupId") or m.call("group_list")["groups"][0]["groupId"]
    m.call("group_set", {"group_id": gid, "folded": True, "active": True})

    # 4. Sends
    send_res = m.call("track_add_send", {"id": lead_id, "targetId": reverb_id})
    send_idx = send_res.get("sendIndex", 0)
    m.call("track_set_send_level_db", {"id": lead_id, "sendIndex": send_idx, "db": -6.5})
    m.call("track_set_send_position", {"id": lead_id, "sendIndex": send_idx, "postFader": False})

    # 5. Plug-ins with changed parameters, bypass, and sidechain
    avail = m.call("plugin_list_available")
    eq_pid = find_plugin_id(avail, ["lv2:urn:ardour:a-eq", "urn:ardour:a-eq"])
    comp_pid = find_plugin_id(avail, ["lv2:urn:ardour:a-comp#stereo", "urn:ardour:a-comp#stereo",
                                      "lv2:urn:ardour:a-comp", "urn:ardour:a-comp"])
    if not eq_pid or not comp_pid:
        raise RuntimeError(f"missing built-in plugins: eq={eq_pid}, comp={comp_pid}")

    eq_add = m.call("plugin_add_by_plugin_id", {"id": lead_id, "pluginId": eq_pid})
    eq_idx = eq_add.get("pluginIndex", 0)
    eq_desc = m.call("plugin_get_description", {"id": lead_id, "pluginIndex": eq_idx})
    eq_params = eq_desc.get("parameters", [])
    if len(eq_params) > 2:
        p = eq_params[0]
        mid = (p["lower"] + p["upper"]) * 0.5
        m.call("plugin_set_parameter_by_index_value", {
            "id": lead_id, "pluginIndex": eq_idx, "parameterIndex": p["index"], "value": mid
        })

    comp_add = m.call("plugin_add_by_plugin_id", {"id": lead_id, "pluginId": comp_pid})
    comp_idx = comp_add.get("pluginIndex", 1)
    comp_desc = m.call("plugin_get_description", {"id": lead_id, "pluginIndex": comp_idx})
    for p in comp_desc.get("parameters", []):
        if p.get("label", "").lower() == "threshold":
            m.call("plugin_set_parameter_by_index_value", {
                "id": lead_id, "pluginIndex": comp_idx, "parameterIndex": p["index"], "value": -18.0
            })
            break
    m.call("plugin_set_enabled", {"id": lead_id, "pluginIndex": comp_idx, "enabled": False})

    # Sidechain on Bass keyed by Drums
    bcomp_add = m.call("plugin_add_by_plugin_id", {"id": bass_id, "pluginId": comp_pid})
    bcomp_idx = bcomp_add.get("pluginIndex", 0)
    m.call("plugin_set_sidechain", {
        "track_id": bass_id,
        "plugin_index": bcomp_idx,
        "source_track_id": drums_id,
        "tap": "pre_fader",
        "set_switch": True,
    })

    # 6. Automation lanes of each kind on LeadVox
    alist = m.call("automation_list", {"track_id": lead_id})
    controls = {c["control"]: c for c in alist["controls"]}
    send_ctrl = next((k for k in controls if k.startswith("send:")), None)
    plug_ctrl = next((k for k in controls if k.startswith("plugin:")), None)
    # every lane kind is required (pan_width only exists on panners with a width control)
    if "pan_azimuth" not in controls or not send_ctrl or not plug_ctrl:
        raise RuntimeError(f"missing automation lanes: {sorted(controls)}")
    m.call("automation_write", {
        "track_id": lead_id, "control": "gain",
        "points": [{"time": 0.0, "value": -6.0}, {"time": 4.0, "value": -2.0}],
        "mode": "replace-all", "state": "play",
    })
    m.call("automation_write", {
        "track_id": lead_id, "control": "trim",
        "points": [{"time": 0.0, "value": 0.0}, {"time": 4.0, "value": 3.0}],
        "mode": "replace-all", "state": "play",
    })
    if "pan_azimuth" in controls:
        m.call("automation_write", {
            "track_id": lead_id, "control": "pan_azimuth",
            "points": [{"time": 0.0, "value": -0.5}, {"time": 4.0, "value": 0.5}],
            "mode": "replace-all", "state": "play",
        })
    if "pan_width" in controls:
        m.call("automation_write", {
            "track_id": lead_id, "control": "pan_width",
            "points": [{"time": 0.0, "value": 0.5}, {"time": 4.0, "value": 1.0}],
            "mode": "replace-all", "state": "play",
        })
    m.call("automation_write", {
        "track_id": lead_id, "control": "mute",
        "points": [{"time": 0.0, "value": 0.0}, {"time": 2.0, "value": 1.0}, {"time": 3.0, "value": 0.0}],
        "mode": "replace-all", "state": "play",
    })
    if send_ctrl:
        m.call("automation_write", {
            "track_id": lead_id, "control": send_ctrl,
            "points": [{"time": 0.0, "value": -12.0}, {"time": 4.0, "value": -4.0}],
            "mode": "replace-all", "state": "play",
        })
    if plug_ctrl:
        cinfo = controls[plug_ctrl]
        lo, hi = cinfo["min"], cinfo["max"]
        v0 = lo + (hi - lo) * 0.25
        v1 = lo + (hi - lo) * 0.75
        m.call("automation_write", {
            "track_id": lead_id, "control": plug_ctrl,
            "points": [{"time": 0.0, "value": v0}, {"time": 4.0, "value": v1}],
            "mode": "replace-all", "state": "touch",
        })

    # 7. Audio regions: clip gain, fades, envelope, mute, warp map, takes + comp
    m.call("session_import_audio", {
        "paths": [str(wav_a)], "mode": "to_track", "track_id": lead_id, "position_samples": 0, "names": ["LeadClip"]
    })
    lead_regs = m.call("track_get_regions", {"id": lead_id})["regions"]
    lead_rid = lead_regs[0].get("regionId") or lead_regs[0].get("id")
    m.call("region_set_gain_db", {"regionId": lead_rid, "db": -3.5, "invertPolarity": True})
    m.call("region_set_fades", {
        "region_id": lead_rid, "fade_in_samples": 4800, "fade_out_samples": 9600,
        "shape_in": "fast", "shape_out": "slow",
    })
    m.call("region_set_envelope", {
        "region_id": lead_rid,
        "points": [[0, 1.0], [48000, 0.5], [96000, 1.25], [144000, 1.0]],
    })

    # Muted region on Drums
    m.call("session_import_audio", {
        "paths": [str(wav_b)], "mode": "to_track", "track_id": drums_id, "position_samples": 48000, "names": ["DrumClip"]
    })
    drum_reg = m.call("track_get_regions", {"id": drums_id})["regions"][0]
    drum_rid = drum_reg.get("regionId") or drum_reg.get("id")
    m.call("region_mute", {"region_id": drum_rid, "muted": True})

    # Warp map on Bass
    m.call("session_import_audio", {
        "paths": [str(wav_a)], "mode": "to_track", "track_id": bass_id, "position_samples": 0, "names": ["BassWarp"]
    })
    bass_reg = m.call("track_get_regions", {"id": bass_id})["regions"][0]
    bass_rid = bass_reg.get("regionId") or bass_reg.get("id")
    m.call("region_set_warp", {
        "region_id": bass_rid,
        "anchors": [
            {"source_time": 0.0, "timeline_time": 0.0},
            {"source_time": 1.0, "timeline_time": 1.25},
            {"source_time": 2.0, "timeline_time": 2.0},
        ],
    })

    # Take lanes and active comp on Takes
    m.call("session_import_audio", {
        "paths": [str(wav_a)], "mode": "to_track", "track_id": takes_id, "position_samples": 0, "names": ["CompBase"]
    })
    comp_pl = m.call("playlist_list", {"track_id": takes_id})["playlists"][0]["id"]
    t1 = m.call("playlist_new", {"track_id": takes_id, "select": True})
    m.call("session_import_audio", {
        "paths": [str(wav_b)], "mode": "to_track", "track_id": takes_id, "position_samples": 0, "names": ["Take1Clip"]
    })
    t2 = m.call("playlist_new", {"track_id": takes_id, "select": False})  # empty take 2
    m.call("playlist_select", {"track_id": takes_id, "playlist_id": comp_pl})
    m.call("comp_range", {
        "track_id": takes_id, "take": 1, "start": 0.5, "end": 2.0, "xfade_ms": 15.0, "shape": "linear",
    })

    # 8. MIDI notes with velocity + track MPE
    m.call("track_set_mpe", {
        "track_id": synth_id, "zone": "lower", "members": 12, "member_bend_range": 48, "global_bend_range": 2,
    })
    mreg = m.call("midi_region_add_samples", {
        "trackId": synth_id, "startSample": 0, "endSample": sr * 4, "name": "SynthPart",
    })
    mrid = (mreg.get("regionId") or mreg.get("id")
            or mreg.get("region", {}).get("regionId") or mreg.get("region", {}).get("id"))
    if not mrid:
        mregs = m.call("track_get_regions", {"id": synth_id})["regions"]
        mrid = mregs[0].get("regionId") or mregs[0].get("id")
    m.call("midi_note_add_sample", {"regionId": mrid, "sample": 0, "lengthBeats": 1.0, "note": 60, "velocity": 100, "channel": 2})
    m.call("midi_note_add_sample", {"regionId": mrid, "sample": 24000, "lengthBeats": 1.0, "note": 64, "velocity": 85, "channel": 3})
    m.call("midi_note_add_sample", {"regionId": mrid, "sample": 48000, "lengthBeats": 2.0, "note": 67, "velocity": 115, "channel": 4})

    # 9. Cues and scene settings
    m.call("cue_set_clip", {"track_id": loops_id, "slot": 0, "file": str(wav_loop), "name": "LoopOne"})
    m.call("cue_set_props", {
        "track_id": loops_id, "slot": 0,
        "launch_style": "oneshot", "quantize": "half",
        "follow_action": "next", "follow_count": 2,
        "gain_db": -2.5, "stretchable": True, "tempo": 120.0, "beats": 4.0,
        "cue_isolated": True, "name": "LoopOne",
    })
    m.call("cue_set_clip", {"track_id": loops_id, "slot": 1, "file": str(wav_loop), "name": "LoopTwo"})
    m.call("session_store_mixer_scene", {"index": 1})

    # 10. Markers, loop and punch ranges
    m.call("markers_add", {"name": "Intro", "bar": 1, "beat": 1})
    m.call("markers_add", {"name": "Chorus", "bar": 5, "beat": 1})
    m.call("markers_add_range_samples", {"name": "Verse", "startSample": sr * 2, "endSample": sr * 6})
    m.call("markers_set_auto_loop_samples", {"startSample": sr * 1, "endSample": sr * 4})
    m.call("markers_set_auto_punch_samples", {"startSample": sr * 2, "endSample": sr * 5})

    # 11. Tempo map with changes
    m.call("tempo_set_points", {
        "mode": "replace-all",
        "points": [
            {"bar": 1, "bpm": 120},
            {"bar": 5, "bpm": 105},
            {"bar": 9, "bpm": 105, "bpm_end": 135},
            {"bar": 13, "bpm": 135},
        ],
    })
    m.call("tempo_set_meter", {"bar": 5, "divisions_per_bar": 3, "note_value": 4})

    # 12. Song card
    m.call("session_set_card", {
        "key": "Am", "tempo": 120, "genre": "Electronic",
        "target_lufs": -14.0, "ceiling_dbtp": -1.0,
        "notes": "Save and reopen persistence test.",
    })


def capture_state(m):
    state = {}
    sinfo = m.call("session_get_info")
    # Remove volatile fields if any
    sinfo.pop("dirty", None)
    state["session_info"] = sinfo
    state["card"] = m.call("session_get_card")
    state["tempo_map"] = m.call("tempo_get_map")
    state["markers"] = m.call("markers_list")
    state["groups"] = m.call("group_list")
    state["sidechains"] = m.call("plugin_get_sidechain")
    state["cues"] = m.call("cue_list", {"all_slots": False})
    # Strip transport sample/rolling from cue_list top-level if present
    state["cues"].pop("sample", None)
    state["cues"].pop("rolling", None)
    # estimatedTempo is the loader's guess, not saved state (cue_list docs): a fresh clip reads the audio
    # analysis (0 for these tones), a reopened one the clip tempo stored with it; "tempo" is the saved value
    for ct in state["cues"].get("tracks", []):
        for slot in ct.get("slots", []):
            slot.pop("estimatedTempo", None)
    state["ab_list"] = m.call("ab_list")

    tlist = m.call("tracks_list", {"includeHidden": True})
    state["tracks_list"] = tlist

    tracks_detail = {}
    for t in tlist["tracks"]:
        tid = t["id"]
        tname = t["name"]
        key = f"{tname}({tid})"
        td = {}
        td["info"] = m.call("track_get_info", {"id": tid})
        td["fader"] = m.call("track_get_fader", {"id": tid})

        # Regions, playlists and takes (tracks only, not buses/master)
        try:
            regs = m.call("track_get_regions", {"id": tid, "includeHidden": True})
        except RuntimeError as e:
            if "not a track" in str(e).lower():
                regs = None
            else:
                raise
        if regs is not None:
            td["regions"] = regs
            rdetails = {}
            for r in regs.get("regions", []):
                rid = r.get("regionId") or r.get("id")
                rinfo = m.call("region_get_info", {"regionId": rid})
                rd = {"info": rinfo}
                # tracks_list types are "audio_track" / "midi_track"
                if t.get("type") == "audio_track":
                    rd["warp"] = m.call("region_get_warp", {"region_id": rid})
                elif t.get("type") == "midi_track":
                    rd["midi_notes"] = m.call("midi_note_list", {"regionId": rid})
                    rd["midi_json"] = m.call("midi_note_get_json", {"regionId": rid})
                rdetails[str(rid)] = rd
            td["region_details"] = rdetails

            if t.get("type") == "audio_track":  # takes and comping are audio-only
                td["playlists"] = m.call("playlist_list", {"track_id": tid, "include_regions": True})
                td["takes"] = m.call("take_list", {"track_id": tid, "include_regions": True})

        # MPE (MIDI tracks)
        if regs is not None and t.get("type") == "midi_track":
            mpe = m.call("track_get_mpe", {"track_id": tid})
            # setupsSent is documented as "bursts sent since the session opened"
            mpe.pop("setupsSent", None)
            td["mpe"] = mpe

        # Plugins
        pdescs = {}
        for p in td["info"].get("plugins", []):
            pidx = p.get("index")
            if pidx is not None:
                desc = m.call("plugin_get_description", {"id": tid, "pluginIndex": pidx})
                # Output parameters (e.g. Input Level / Output Level meters) are live DSP readings, not saved state
                for param in desc.get("parameters", []):
                    if param.get("isOutput") and not param.get("isInput"):
                        param.pop("currentValue", None)
                        param.pop("currentInterface", None)
                pdescs[str(pidx)] = desc
        td["plugins"] = pdescs

        # Automation
        alist = m.call("automation_list", {"track_id": tid})
        td["automation_list"] = alist
        agets = {}
        for c in alist.get("controls", []):
            if c.get("points", 0) > 0 or c.get("state") != "manual":
                agets[c["control"]] = m.call("automation_get", {"track_id": tid, "control": c["control"]})
        td["automation_gets"] = agets

        tracks_detail[key] = td

    state["tracks_detail"] = tracks_detail
    return state


def diff_states(a, b, path="", diffs=None):
    if diffs is None:
        diffs = []
    if type(a) != type(b):
        if isinstance(a, (int, float)) and isinstance(b, (int, float)) and not isinstance(a, bool) and not isinstance(b, bool):
            if abs(float(a) - float(b)) <= 1e-3:
                return diffs
        diffs.append((path, a, b))
        return diffs
    if isinstance(a, dict):
        keys = sorted(set(a.keys()) | set(b.keys()))
        for k in keys:
            p = f"{path}.{k}" if path else str(k)
            if k not in a:
                diffs.append((p, "<MISSING>", b[k]))
            elif k not in b:
                diffs.append((p, a[k], "<MISSING>"))
            else:
                diff_states(a[k], b[k], p, diffs)
    elif isinstance(a, list):
        if len(a) != len(b):
            diffs.append((f"{path}[len]", len(a), len(b)))
        for i in range(min(len(a), len(b))):
            diff_states(a[i], b[i], f"{path}[{i}]", diffs)
    elif isinstance(a, float):
        if math.isnan(a) and math.isnan(b):
            return diffs
        tol = max(1e-3, 1e-4 * max(abs(a), abs(b)))
        if abs(a - b) > tol:
            diffs.append((path, a, b))
    else:
        if a != b:
            diffs.append((path, a, b))
    return diffs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--port", type=int, default=5152)
    ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    scr = Path(a.scratch).expanduser().resolve()
    if scr.exists():
        shutil.rmtree(scr)
    scr.mkdir(parents=True)
    home_dir = scr / "home"
    home_dir.mkdir(parents=True)
    audio_dir = scr / "audio"
    audio_dir.mkdir(parents=True)
    sess = scr / "Demo"
    log = scr / "engine.log"

    env = os.environ.copy()
    env["HOME"] = str(home_dir)
    env["HYPNOMIX_HOME"] = str(home_dir / ".hypnomix")
    env["HYPNOMIX_APP_HOME"] = str(home_dir / ".hypnomix-app")
    env["HYPNOMIX_DISKCARE"] = "off"

    eng = start_engine(a.engine, ["--new", "--rate", "48000", str(sess), "Demo"], a.port, log, env)
    if not check("engine READY on new session", eng is not None):
        return 1

    m = MCP(a.port)
    try:
        build_session(m, audio_dir, sr=48000)
        check("build session via MCP", True)
        snap0 = capture_state(m)
        (scr / "snap0.json").write_text(json.dumps(snap0, indent=2, sort_keys=True))
        m.call("session_save")
    finally:
        stop_engine(eng)

    # Reopen 1
    eng = start_engine(a.engine, [str(sess), "Demo"], a.port, log, env)
    if not check("engine READY on reopen 1", eng is not None):
        return fail or 1
    try:
        snap1 = capture_state(m)
        (scr / "snap1.json").write_text(json.dumps(snap1, indent=2, sort_keys=True))
        diffs1 = diff_states(snap0, snap1)
        if diffs1:
            print(f"--- DIFFS reopen 1 ({len(diffs1)}) ---", flush=True)
            for p, va, vb in diffs1[:80]:
                print(f"  {p}: {va!r} -> {vb!r}", flush=True)
        check("reopen 1 matches initial state field-by-field", len(diffs1) == 0, f"{len(diffs1)} diffs")
        m.call("session_save")
    finally:
        stop_engine(eng)

    # Reopen 2 (save of a reopened session)
    eng = start_engine(a.engine, [str(sess), "Demo"], a.port, log, env)
    if not check("engine READY on reopen 2", eng is not None):
        return fail or 1
    try:
        snap2 = capture_state(m)
        (scr / "snap2.json").write_text(json.dumps(snap2, indent=2, sort_keys=True))
        diffs2 = diff_states(snap1, snap2)
        if diffs2:
            print(f"--- DIFFS reopen 2 ({len(diffs2)}) ---", flush=True)
            for p, va, vb in diffs2[:80]:
                print(f"  {p}: {va!r} -> {vb!r}", flush=True)
        check("reopen 2 matches reopen 1 field-by-field", len(diffs2) == 0, f"{len(diffs2)} diffs")
    finally:
        stop_engine(eng)

    if not a.keep and fail == 0:
        shutil.rmtree(scr, ignore_errors=True)

    print(f"# {ok} passed, {fail} failed", flush=True)
    return fail


if __name__ == "__main__":
    sys.exit(main())
