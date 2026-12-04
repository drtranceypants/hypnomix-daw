#!/usr/bin/env python3
"""Cross-platform smoke test for hypnomix-engine with the Dummy backend.

Python port of hypnomix/tests/engine_smoke.sh so the same checks run natively on
Windows (windows-latest in GitHub Actions) as well as macOS and Linux.

Usage:
    python3 hypnomix/tests/engine_smoke.py --engine /path/to/hypnomix-engine.cmd
    python3 hypnomix/tests/engine_smoke.py --engine hypnomix/engine/engine-dev --port 4891
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request

IS_WINDOWS = sys.platform == "win32"


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


class SmokeRunner:
    def __init__(self, engine: str, port: int, backend: str, keep: bool, work_dir: str | None = None,
                 check_bundled_lv2: bool = False) -> None:
        self.engine = engine
        self.port = port
        self.backend = backend
        self.keep = keep
        self.check_bundled_lv2 = check_bundled_lv2
        if work_dir:
            os.makedirs(work_dir, exist_ok=True)
            self.work = tempfile.mkdtemp(prefix="hypnomix-engine-smoke.", dir=work_dir)
        else:
            self.work = tempfile.mkdtemp(prefix="hypnomix-engine-smoke.")
        self.session = os.path.join(self.work, "Smoke")
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.proc = None
        self.rpc_id = 0
        self.passes = 0
        self.fails = 0

    def ok(self, what: str) -> None:
        self.passes += 1
        print(f"ok   - {what}", flush=True)

    def bad(self, what: str, detail: str = "") -> None:
        self.fails += 1
        suffix = f" ({detail})" if detail else ""
        print(f"FAIL - {what}{suffix}", flush=True)

    def check(self, what: str, cond: bool, detail: str = "") -> bool:
        if cond:
            self.ok(what)
        else:
            self.bad(what, detail)
        return cond

    def _cmd(self, extra_args: list[str]) -> list[str]:
        base = [self.engine, "--backend", self.backend, "--port", str(self.port), "--no-websockets"]
        if IS_WINDOWS and self.engine.lower().endswith((".cmd", ".bat")):
            return ["cmd.exe", "/c"] + base + extra_args
        return base + extra_args

    def run_once(self, log: str, extra_args: list[str]) -> tuple[int, str, str]:
        out_path = os.path.join(self.work, f"{log}.out")
        err_path = os.path.join(self.work, f"{log}.err")
        with open(out_path, "w", encoding="utf-8", errors="replace") as out_f, \
             open(err_path, "w", encoding="utf-8", errors="replace") as err_f:
            res = subprocess.run(self._cmd(extra_args), stdout=out_f, stderr=err_f, timeout=60)
        out_txt = open(out_path, encoding="utf-8", errors="replace").read()
        err_txt = open(err_path, encoding="utf-8", errors="replace").read()
        return res.returncode, out_txt, err_txt

    def start_engine(self, log: str, extra_args: list[str]) -> bool:
        out_path = os.path.join(self.work, f"{log}.out")
        err_path = os.path.join(self.work, f"{log}.err")
        out_f = open(out_path, "w", encoding="utf-8", errors="replace")
        err_f = open(err_path, "w", encoding="utf-8", errors="replace")
        kwargs = {"stdout": out_f, "stderr": err_f}
        if IS_WINDOWS:
            kwargs["creationflags"] = subprocess.CREATE_NEW_PROCESS_GROUP
        self.proc = subprocess.Popen(self._cmd(extra_args), **kwargs)
        self._out_f = out_f
        self._err_f = err_f
        self._out_path = out_path
        self._err_path = err_path

        deadline = time.time() + 120.0
        while time.time() < deadline:
            txt = open(out_path, encoding="utf-8", errors="replace").read()
            if re.search(r"^HYPNOMIX-ENGINE READY ", txt, re.M):
                return True
            if re.search(r"^HYPNOMIX-ENGINE ERROR ", txt, re.M):
                return False
            if self.proc.poll() is not None:
                return False
            time.sleep(0.1)
        return False

    def stop_engine(self, use_sigint: bool = False) -> int:
        if self.proc is None:
            return 0
        if self.proc.poll() is None:
            if IS_WINDOWS:
                try:
                    self.proc.send_signal(signal.CTRL_BREAK_EVENT)
                except Exception:
                    self.proc.terminate()
            else:
                self.proc.send_signal(signal.SIGINT if use_sigint else signal.SIGTERM)
        try:
            rc = self.proc.wait(timeout=30)
        except subprocess.TimeoutExpired:
            print("engine did not stop in 30 s", file=sys.stderr)
            self.proc.kill()
            self.proc.wait(timeout=10)
            rc = 99
        finally:
            self.proc = None
            for f in (getattr(self, "_out_f", None), getattr(self, "_err_f", None)):
                if f is not None:
                    f.close()
        return rc

    def cleanup(self) -> None:
        if self.proc is not None and self.proc.poll() is None:
            self.stop_engine()
        if self.keep:
            print(f"kept {self.work}")
        else:
            shutil.rmtree(self.work, ignore_errors=True)

    def rpc(self, method: str, params: dict) -> dict:
        self.rpc_id += 1
        payload = json.dumps({
            "jsonrpc": "2.0",
            "id": self.rpc_id,
            "method": method,
            "params": params,
        }).encode("utf-8")
        req = urllib.request.Request(
            self.url,
            data=payload,
            headers={
                "Content-Type": "application/json",
                "Accept": "application/json, text/event-stream",
            },
            method="POST",
        )
        with urllib.request.urlopen(req, timeout=20) as resp:
            raw = resp.read().decode("utf-8", errors="replace")
        if raw.startswith("event:") or raw.startswith("data:"):
            raw = "\n".join(line[5:] for line in raw.splitlines() if line.startswith("data:"))
        return json.loads(raw)

    def tool(self, name: str, arguments: dict | None = None) -> tuple[dict, object]:
        d = self.rpc("tools/call", {"name": name, "arguments": arguments or {}})
        r = d.get("result", {})
        t = None
        try:
            t = json.loads(r["content"][0]["text"])
        except Exception:
            t = r.get("structuredContent")
        return d, t

    def track_names(self) -> str:
        _, t = self.tool("tracks_list")
        items = t.get("tracks", t) if isinstance(t, dict) else (t or [])
        return ",".join(sorted(x.get("name", "") for x in items))

    def port_accepts(self) -> bool:
        try:
            urllib.request.urlopen(self.url, timeout=2)
            return True
        except urllib.error.HTTPError:
            return True
        except Exception:
            return False

    def read_log(self, log: str) -> str:
        return open(os.path.join(self.work, f"{log}.out"), encoding="utf-8", errors="replace").read()

    def read_err(self, log: str) -> str:
        p = os.path.join(self.work, f"{log}.err")
        return open(p, encoding="utf-8", errors="replace").read() if os.path.isfile(p) else ""

    def check_loopback_only(self) -> None:
        if not IS_WINDOWS:
            return
        try:
            res = subprocess.run(["netstat", "-ano", "-p", "TCP"], capture_output=True, text=True, timeout=15)
            listeners = []
            for line in res.stdout.splitlines():
                parts = line.split()
                if len(parts) >= 4 and parts[0].upper() == "TCP" and parts[3].upper() == "LISTENING":
                    local = parts[1]
                    if local.endswith(f":{self.port}"):
                        listeners.append(local)
            self.check(
                f"MCP port {self.port} binds 127.0.0.1 only ({', '.join(listeners) or 'none'})",
                bool(listeners) and all(addr.startswith("127.0.0.1:") for addr in listeners),
            )
        except Exception as e:
            self.bad("loopback bind check", str(e))

    def run(self) -> int:
        print(f"# engine: {self.engine}")
        print(f"# work:   {self.work}")

        # --- 1. error lines ---
        rc, out, _ = self.run_once("missing", [os.path.join(self.work, "Missing")])
        self.check("missing session without --new exits non-zero", rc != 0, f"rc={rc}")
        self.check("missing session prints HYPNOMIX-ENGINE ERROR",
                   bool(re.search(r"^HYPNOMIX-ENGINE ERROR session not found", out, re.M)))
        self.check("missing session creates nothing", not os.path.exists(os.path.join(self.work, "Missing")))

        rc, out, _ = self.run_once("nodev", ["--device", "No Such Device", "--new", os.path.join(self.work, "NoDev")])
        self.check("unknown --device exits non-zero", rc != 0, f"rc={rc}")
        self.check("unknown --device prints ERROR no audio device named ...",
                   bool(re.search(r'^HYPNOMIX-ENGINE ERROR no audio device named "No Such Device" \(available: ', out, re.M)))

        # --- 2. create a new session ---
        if not self.start_engine("new", ["--new", self.session]):
            self.bad("new session: READY line")
            print(self.read_log("new")[-2000:], file=sys.stderr)
            print(self.read_err("new")[-2000:], file=sys.stderr)
            return 1
        self.ok("new session: READY line")
        self.check_loopback_only()

        new_out = self.read_log("new")
        ready_line = next((l for l in new_out.splitlines() if l.startswith("HYPNOMIX-ENGINE READY ")), "")
        print(f"# {ready_line}")
        self.check(
            "READY line has port, new=1 and the session",
            f"port={self.port} " in ready_line and 'snapshot="Smoke" new=1' in ready_line,
            ready_line,
        )
        statefile = os.path.join(self.session, "Smoke.ardour")
        self.check("statefile was created", os.path.isfile(statefile))

        # busy port
        _, busy_out, _ = self.run_once("busy", ["--new", os.path.join(self.work, "Second")])
        self.check("second engine on a busy port prints ERROR ... already in use",
                   bool(re.search(r"^HYPNOMIX-ENGINE ERROR MCP port .* already in use", busy_out, re.M)))

        init = self.rpc("initialize", {
            "protocolVersion": "2025-03-26",
            "capabilities": {},
            "clientInfo": {"name": "engine-smoke", "version": "1"},
        })
        self.check("initialize answers", "result" in init)

        tools_resp = self.rpc("tools/list", {})
        tools_list = tools_resp.get("result", {}).get("tools", [])
        self.check(f"tools/list returns tools ({len(tools_list)})", len(tools_list) > 20)
        wanted = {"session_save", "tracks_add", "tracks_list", "transport_play", "transport_stop"}
        found = sorted(x["name"] for x in tools_list if x.get("name") in wanted)
        self.check("tools/list has the five tools used here", found == sorted(wanted), ",".join(found))

        _, t = self.tool("transport_get_state")
        roll0 = t.get("rolling", t.get("isRolling")) if isinstance(t, dict) else None
        self.check(f"transport is stopped after load (rolling={roll0})", roll0 is False)

        a, _ = self.tool("tracks_add", {"type": "audio", "name": "Smoke Audio", "count": 1})
        self.check("tracks_add audio", "result" in a and not a["result"].get("isError"))
        m, _ = self.tool("tracks_add", {"type": "midi", "name": "Smoke MIDI", "count": 1})
        self.check("tracks_add midi", "result" in m and not m["result"].get("isError"))

        names = self.track_names()
        print(f"# tracks: {names}")
        self.check("tracks_list shows both tracks", "Smoke Audio" in names and "Smoke MIDI" in names)

        _, tl = self.tool("tracks_list")
        aid = [x["id"] for x in tl["tracks"] if x["name"] == "Smoke Audio"][0]
        pl, _ = self.tool("plugin_add_by_plugin_id", {"id": aid, "pluginId": "lv2:urn:ardour:a-comp"})
        self.check("plugin_add_by_plugin_id ACE Compressor",
                   "a-comp" in json.dumps(pl) and not pl.get("result", {}).get("isError"),
                   json.dumps(pl)[:240])
        pl_hx, _ = self.tool("plugin_add_by_plugin_id", {"id": aid, "pluginId": "lv2:urn:hypnomix:utility"})
        self.check("plugin_add_by_plugin_id Hypnomix Utility (hx-*)",
                   "utility" in json.dumps(pl_hx).lower() and not pl_hx.get("result", {}).get("isError"),
                   json.dumps(pl_hx)[:240])

        if self.check_bundled_lv2:
            mid = [x["id"] for x in tl["tracks"] if x["name"] == "Smoke MIDI"][0]
            _, df_list = self.tool("plugin_list_available", {"search": "Dragonfly"})
            df_plugins = df_list.get("plugins", []) if isinstance(df_list, dict) else []
            df_by_name = {p.get("name", ""): p for p in df_plugins if isinstance(p, dict)}
            hall = df_by_name.get("Dragonfly Hall Reverb")
            self.check("plugin_list_available finds Dragonfly Hall Reverb", hall is not None,
                       f"found={sorted(df_by_name)}")
            if hall:
                hall_id = hall.get("pluginId") or hall.get("id")
                df_add, _ = self.tool("plugin_add_by_plugin_id", {"id": aid, "pluginId": hall_id})
                self.check("plugin_add_by_plugin_id Dragonfly Hall Reverb",
                           "result" in df_add and not df_add["result"].get("isError"))

            _, sf_list = self.tool("plugin_list_available", {"search": "sfizz"})
            sf_plugins = sf_list.get("plugins", []) if isinstance(sf_list, dict) else []
            sf_match = next((p for p in sf_plugins if isinstance(p, dict) and "sfizz" in p.get("name", "").lower()), None)
            self.check("plugin_list_available finds sfizz", sf_match is not None,
                       f"found={[p.get('name') for p in sf_plugins if isinstance(p, dict)]}")
            if sf_match:
                sf_id = sf_match.get("pluginId") or sf_match.get("id")
                sf_add, _ = self.tool("plugin_add_by_plugin_id", {"id": mid, "pluginId": sf_id})
                self.check("plugin_add_by_plugin_id sfizz",
                           "result" in sf_add and not sf_add["result"].get("isError"))

        self.tool("transport_play")
        time.sleep(1.0)
        _, t = self.tool("transport_get_state")
        roll1 = t.get("rolling", t.get("isRolling")) if isinstance(t, dict) else None
        self.check(f"transport_play rolls (rolling={roll1})", roll1 is True)

        self.tool("transport_stop")
        time.sleep(1.0)
        _, t = self.tool("transport_get_state")
        roll2 = t.get("rolling", t.get("isRolling")) if isinstance(t, dict) else None
        self.check(f"transport_stop stops (rolling={roll2})", roll2 is False)

        sv, _ = self.tool("session_save")
        self.check("session_save", "result" in sv and not sv["result"].get("isError"))
        self.check("statefile has the tracks", "Smoke MIDI" in open(statefile, encoding="utf-8", errors="replace").read())

        rc = self.stop_engine()
        new_out = self.read_log("new")
        self.check(f"stop: exit code 0 (got {rc})", rc == 0)
        self.check("stop: STOPPED line", bool(re.search(r"^HYPNOMIX-ENGINE STOPPED", new_out, re.M)))
        self.check("stop without --save-on-exit: no SAVED line",
                   not re.search(r"^HYPNOMIX-ENGINE SAVED", new_out, re.M))
        self.check("port is free after exit", not self.port_accepts())

        # --- 3. reopen: tracks persisted; unsaved changes are not saved ---
        if not self.start_engine("reopen", [self.session]):
            self.bad("reopen: READY line")
            return 1
        self.ok("reopen: READY line")
        self.check("reopen: READY says new=0", "new=0" in self.read_log("reopen"))
        names = self.track_names()
        print(f"# tracks after reopen: {names}")
        self.check("reopen: both tracks persisted", "Smoke Audio" in names and "Smoke MIDI" in names)
        _, t = self.tool("transport_get_state")
        roll3 = t.get("rolling", t.get("isRolling")) if isinstance(t, dict) else None
        self.check(f"reopen: not rolling on load (rolling={roll3})", roll3 is False)

        before = sha256_file(statefile)
        self.tool("tracks_add", {"type": "audio", "name": "Unsaved Track"})
        rc = self.stop_engine()
        self.check(f"reopen: exit code 0 (got {rc})", rc == 0)
        after = sha256_file(statefile)
        self.check("nothing saved unless asked (statefile unchanged)", before == after)

        # --- 4. --save-on-exit ---
        if not self.start_engine("saveexit", ["--save-on-exit", self.session]):
            self.bad("save-on-exit: READY line")
            return 1
        self.ok("save-on-exit: READY line")
        names = self.track_names()
        self.check("unsaved track is gone after reopen", "Unsaved Track" not in names)
        self.tool("tracks_add", {"type": "audio", "name": "Saved On Exit"})
        rc = self.stop_engine()
        se_out = self.read_log("saveexit")
        self.check(f"save-on-exit: exit code 0 (got {rc})", rc == 0)
        self.check("save-on-exit: SAVED line",
                   bool(re.search(r'^HYPNOMIX-ENGINE SAVED snapshot="Smoke"', se_out, re.M)))
        self.check("save-on-exit: statefile has the new track",
                   "Saved On Exit" in open(statefile, encoding="utf-8", errors="replace").read())

        # --- 5. SIGINT / CTRL_BREAK_EVENT also stops cleanly ---
        if self.start_engine("sigint", [self.session]):
            rc = self.stop_engine(use_sigint=True)
            self.check(f"SIGINT/CTRL_BREAK: exit code 0 (got {rc})", rc == 0)
            self.check("SIGINT/CTRL_BREAK: STOPPED line",
                       bool(re.search(r"^HYPNOMIX-ENGINE STOPPED", self.read_log("sigint"), re.M)))
        else:
            self.bad("SIGINT/CTRL_BREAK run: READY line")

        # --- 6. stop while plug-in adds are in flight must not hang ---
        if self.start_engine("race", ["--save-on-exit", self.session]):
            _, tl = self.tool("tracks_list")
            aid = [x["id"] for x in tl["tracks"] if x["name"] == "Smoke Audio"][0]
            stop_hammer = threading.Event()

            def hammer() -> None:
                while not stop_hammer.is_set():
                    try:
                        self.tool("plugin_add_by_plugin_id", {"id": aid, "pluginId": "lv2:urn:ardour:a-comp"})
                    except Exception:
                        pass
                    time.sleep(0.02)

            th = threading.Thread(target=hammer, daemon=True)
            th.start()
            time.sleep(1.5)
            rc = self.stop_engine()
            stop_hammer.set()
            th.join(timeout=5)
            self.check(f"stop during plug-in adds: exits 0, no hang (got {rc})", rc == 0)
            self.check("stop during plug-in adds: STOPPED line",
                       bool(re.search(r"^HYPNOMIX-ENGINE STOPPED", self.read_log("race"), re.M)))
        else:
            self.bad("race run: READY line")

        # --- 7. bad numbers are rejected (exit 2) ---
        bad_port_args = ["--backend", self.backend, "--port", f"{self.port}x", "--no-websockets", self.session]
        base = [self.engine] + bad_port_args
        if IS_WINDOWS and self.engine.lower().endswith((".cmd", ".bat")):
            base = ["cmd.exe", "/c"] + base
        res = subprocess.run(base, capture_output=True, text=True, timeout=30)
        self.check(f"--port {self.port}x: exit 2 (got {res.returncode})", res.returncode == 2)
        self.check("--port bad number: ERROR bad number",
                   bool(re.search(r"^HYPNOMIX-ENGINE ERROR bad number for --port", res.stdout, re.M)))

        print(f"# {self.passes} passed, {self.fails} failed")
        return 0 if self.fails == 0 else 1


def main() -> int:
    here = os.path.dirname(os.path.abspath(__file__))
    top = os.path.abspath(os.path.join(here, "..", ".."))
    default_engine = os.environ.get("ENGINE", os.path.join(top, "hypnomix", "engine", "engine-dev"))

    ap = argparse.ArgumentParser(description="Smoke test hypnomix-engine with the Dummy backend.")
    ap.add_argument("--engine", default=default_engine, help="Path to hypnomix-engine binary or launcher")
    ap.add_argument("--port", type=int, default=int(os.environ.get("PORT", "4891")), help="MCP HTTP port")
    ap.add_argument("--backend", default=os.environ.get("BACKEND", "None (Dummy)"), help="Audio backend name")
    ap.add_argument("--work-dir", default=os.environ.get("WORK_DIR", ""), help="Parent directory for temp work dir")
    ap.add_argument("--keep", action="store_true", default=bool(os.environ.get("KEEP")), help="Keep temp work dir")
    ap.add_argument("--check-bundled-lv2", action="store_true", help="Also load Dragonfly Hall Reverb and sfizz LV2 plug-ins (hx-utility is always checked)")
    args = ap.parse_args()

    runner = SmokeRunner(args.engine, args.port, args.backend, args.keep, args.work_dir or None,
                         check_bundled_lv2=args.check_bundled_lv2)
    try:
        return runner.run()
    finally:
        runner.cleanup()


if __name__ == "__main__":
    sys.exit(main())
