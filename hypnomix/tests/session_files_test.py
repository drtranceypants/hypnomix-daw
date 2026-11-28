#!/usr/bin/env python3
"""Test HypnoMix Studio MCP session_save_as, session_save_template, session_list_templates,
and creating a new session from a saved template via hypnomix-engine --new --template."""

import argparse
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
import wave


def write_test_wav(path: str, sr: int = 48000, seconds: float = 0.25) -> None:
    n = int(sr * seconds)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with wave.open(path, "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(sr)
        frames = bytearray()
        for i in range(n):
            v = int(16000 * math.sin(2.0 * math.pi * 440.0 * i / sr))
            frames += struct.pack("<h", v)
        wf.writeframes(bytes(frames))


class McpClient:
    def __init__(self, port: int):
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.req_id = 0

    def call_raw(self, tool: str, arguments: dict | None = None) -> dict:
        self.req_id += 1
        payload = {
            "jsonrpc": "2.0",
            "id": self.req_id,
            "method": "tools/call",
            "params": {"name": tool, "arguments": arguments or {}},
        }
        req = urllib.request.Request(
            self.url,
            data=json.dumps(payload).encode("utf-8"),
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        with urllib.request.urlopen(req, timeout=60) as resp:
            return json.loads(resp.read().decode("utf-8"))

    def call(self, tool: str, arguments: dict | None = None) -> dict:
        res = self.call_raw(tool, arguments)
        if "error" in res:
            raise RuntimeError(f"{tool} failed: {res['error']}")
        result = res.get("result", {})
        if result.get("isError"):
            raise RuntimeError(f"{tool} returned isError: {result}")
        if "structuredContent" in result:
            return result["structuredContent"]
        return result


def start_engine(
    engine_bin: str,
    port: int,
    session_dir: str,
    session_name: str,
    env: dict,
    log_path: str,
    template: str | None = None,
) -> subprocess.Popen:
    cmd = [
        engine_bin,
        "--new",
        "--backend",
        "None (Dummy)",
        "--port",
        str(port),
        "--no-websockets",
        "--parent-pid",
        str(os.getpid()),
    ]
    if template:
        cmd += ["--template", template]
    cmd += [session_dir, session_name]

    log_f = open(log_path, "wb")
    proc = subprocess.Popen(cmd, stdout=log_f, stderr=subprocess.STDOUT, env=env)
    deadline = time.time() + 60.0
    while time.time() < deadline:
        if proc.poll() is not None:
            log_f.close()
            with open(log_path, "r", errors="replace") as rf:
                tail = rf.read()[-2000:]
            raise RuntimeError(f"Engine exited early ({proc.returncode}):\n{tail}")
        try:
            with open(log_path, "r", errors="replace") as rf:
                if "HYPNOMIX-ENGINE READY" in rf.read():
                    return proc
        except OSError:
            pass
        time.sleep(0.2)
    proc.terminate()
    raise RuntimeError(f"Timed out waiting for engine READY (see {log_path})")


def stop_engine(proc: subprocess.Popen | None) -> None:
    if proc is None or proc.poll() is not None:
        return
    proc.terminate()
    try:
        proc.wait(timeout=15)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait(timeout=5)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default="hypnomix/engine/engine-dev")
    ap.add_argument("--port", type=int, default=5021)
    ap.add_argument("--scratch", default=None)
    args = ap.parse_args()

    own_scratch = args.scratch is None
    scratch = args.scratch or tempfile.mkdtemp(prefix="hx-session-files-")
    os.makedirs(scratch, exist_ok=True)

    # Isolate HOME / config so templates never touch the real user config.
    fake_home = os.path.join(scratch, "home")
    os.makedirs(fake_home, exist_ok=True)
    env = os.environ.copy()
    env["HOME"] = fake_home
    env["XDG_CONFIG_HOME"] = os.path.join(fake_home, ".config")
    env["HYPNOMIX_HOME"] = os.path.join(scratch, "hx-home")
    env["HYPNOMIX_APP_HOME"] = os.path.join(scratch, "hx-app-home")
    env["HYPNOMIX_DISKCARE"] = "off"

    sessions_root = os.path.join(scratch, "sessions")
    os.makedirs(sessions_root, exist_ok=True)
    demo_dir = os.path.join(sessions_root, "Demo")
    wav_path = os.path.join(scratch, "tone.wav")
    write_test_wav(wav_path)

    proc = None
    proc2 = None
    checks = 0

    def ok(cond: bool, msg: str) -> None:
        nonlocal checks
        checks += 1
        if not cond:
            raise AssertionError(f"FAIL: {msg}")
        print(f"ok {checks}: {msg}")

    try:
        proc = start_engine(
            args.engine,
            args.port,
            demo_dir,
            "Demo",
            env,
            os.path.join(scratch, "engine1.log"),
        )
        mcp = McpClient(args.port)

        # 1. Add a track, import audio, add a stock ACE plug-in
        tr = mcp.call("tracks_add", {"name": "Lead", "type": "audio"})
        tracks = mcp.call("tracks_list").get("tracks", [])
        lead = next((t for t in tracks if t.get("name") == "Lead"), None)
        ok(lead is not None, "added Lead audio track")
        lead_id = lead["id"]

        mcp.call("session_import_audio", {"paths": [wav_path], "track_id": lead_id})
        avail = mcp.call("plugin_list_available").get("plugins", [])
        ace = next(
            (p for p in avail if "ACE" in p.get("name", "") and "Amplifier" in p.get("name", "")),
            None,
        ) or next((p for p in avail if "ACE" in p.get("name", "")), None)
        ok(ace is not None, f"found stock plug-in ({ace['name'] if ace else 'none'})")
        mcp.call("plugin_add_by_plugin_id", {"id": lead_id, "pluginId": ace.get("pluginId") or ace.get("id")})

        # 2. session_save_as with copy_media=True, switch_to=True
        sa = mcp.call(
            "session_save_as",
            {"new_name": "DemoCopy", "folder": sessions_root, "copy_media": True, "switch_to": True},
        )
        copy_dir = os.path.join(sessions_root, "DemoCopy")
        ok(os.path.isfile(os.path.join(copy_dir, "DemoCopy.ardour")), "save_as created DemoCopy.ardour")
        audio_dir = os.path.join(copy_dir, "interchange", "DemoCopy", "audiofiles")
        copied_wavs = [f for f in os.listdir(audio_dir) if f.lower().endswith(".wav")] if os.path.isdir(audio_dir) else []
        ok(len(copied_wavs) >= 1, f"save_as copied audio media ({copied_wavs})")
        ok(sa.get("currentSessionName") == "DemoCopy", "save_as switch_to updated currentSessionName")
        info = mcp.call("session_get_info")
        sname = info.get("sessionName") or info.get("name")
        ok(sname == "DemoCopy", f"session_get_info reflects switched session DemoCopy (got {sname!r})")

        # 3. Refusal on existing folder
        dup = mcp.call_raw("session_save_as", {"new_name": "DemoCopy", "folder": sessions_root})
        ok("error" in dup, "save_as refuses existing target folder")

        # 4. Refusal on invalid name / unknown arg
        bad_name = mcp.call_raw("session_save_as", {"new_name": "../Escape"})
        ok("error" in bad_name, "save_as refuses path traversal in new_name")

        # 5. save_as with switch_to=False keeps DemoCopy current
        sa2 = mcp.call(
            "session_save_as",
            {"new_name": "DemoNoSwitch", "folder": sessions_root, "copy_media": False, "switch_to": False},
        )
        ok(os.path.isfile(os.path.join(sessions_root, "DemoNoSwitch", "DemoNoSwitch.ardour")), "save_as (switch_to=false) created DemoNoSwitch.ardour")
        ok(sa2.get("currentSessionName") == "DemoCopy", "save_as (switch_to=false) kept DemoCopy current")
        ns_audio = os.path.join(sessions_root, "DemoNoSwitch", "interchange", "DemoNoSwitch", "audiofiles")
        ns_wavs = [f for f in os.listdir(ns_audio) if f.lower().endswith(".wav")] if os.path.isdir(ns_audio) else []
        ok(not ns_wavs, f"save_as (copy_media=false) did not copy audio ({ns_wavs})")
        bad_arg = mcp.call_raw("session_save_as", {"new_name": "DemoOther", "folder": sessions_root, "bogus": 1})
        ok("error" in bad_arg and not os.path.exists(os.path.join(sessions_root, "DemoOther")), "save_as refuses unknown arguments")

        # 6. session_save_template + refusal on existing name + overwrite
        st = mcp.call("session_save_template", {"name": "DemoTemplate", "description": "Lead with stock plug-in"})
        ok(st.get("name") == "DemoTemplate" and st.get("path") == "DemoTemplate", "save_template saved DemoTemplate")

        dup_t = mcp.call_raw("session_save_template", {"name": "DemoTemplate"})
        ok("error" in dup_t, "save_template refuses existing template without overwrite")

        bad_t = mcp.call_raw("session_save_template", {"name": "sub/bad"})
        ok("error" in bad_t, "save_template refuses path separators in name")

        st2 = mcp.call(
            "session_save_template",
            {"name": "DemoTemplate", "description": "Updated template", "overwrite": True},
        )
        ok(st2.get("overwritten") is True, "save_template with overwrite=true succeeded")

        # 7. session_list_templates returns relative path only (never full home path)
        lst = mcp.call("session_list_templates")
        tmpls = lst.get("templates", [])
        found = next((t for t in tmpls if t.get("name") == "DemoTemplate"), None)
        ok(found is not None, "session_list_templates lists DemoTemplate")
        ok(found.get("description") == "Updated template", "session_list_templates returns updated description")
        ok(
            found.get("path") == "DemoTemplate" and fake_home not in json.dumps(lst),
            "session_list_templates returns relative path only and no home path",
        )

        # 8. Create a new session from the saved template via hypnomix-engine --new --template
        stop_engine(proc)
        proc = None

        from_tmpl_dir = os.path.join(sessions_root, "FromTemplate")
        proc2 = start_engine(
            args.engine,
            args.port,
            from_tmpl_dir,
            "FromTemplate",
            env,
            os.path.join(scratch, "engine2.log"),
            template="DemoTemplate",
        )
        mcp2 = McpClient(args.port)
        tracks2 = mcp2.call("tracks_list").get("tracks", [])
        lead2 = next((t for t in tracks2 if t.get("name") == "Lead"), None)
        ok(lead2 is not None, "new session from template has Lead track")
        tinfo2 = mcp2.call("track_get_info", {"id": lead2["id"]})
        plugins2 = tinfo2.get("plugins", [])
        ok(
            any(ace["name"] in p.get("name", "") for p in plugins2),
            f"new session from template has plug-in {ace['name']} ({[p.get('name') for p in plugins2]})",
        )

        print(f"PASS session_files ({checks} checks)")
        return 0
    finally:
        stop_engine(proc)
        stop_engine(proc2)
        if own_scratch:
            shutil.rmtree(scratch, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
