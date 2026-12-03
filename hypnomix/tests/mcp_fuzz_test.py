#!/usr/bin/env python3
"""MCP tool fuzz test: send bad and edge-case inputs to every tool in tools/list.

  mcp_fuzz_test.py [--engine hypnomix/engine/engine-dev] [--port 5151] --scratch DIR [--keep]

Runs on a new session "Demo" and on a populated session (4 tracks, plug-in, deleted track id).
Never passes any filesystem path outside the scratch folder.
After every call:
  - the call finishes within 10 s
  - the reply is a JSON-RPC result or error with a message
  - the engine is still alive (session_get_info answers within 2 s)
Exit status: number of failed checks (0 = pass).
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

TOP = Path(__file__).resolve().parents[2]
ok = fail = 0
findings = []


def check(name, cond, detail=""):
    global ok, fail
    if cond:
        ok += 1
        print(f"ok   - {name}", flush=True)
    else:
        fail += 1
        msg = f"FAIL - {name} {str(detail)[:500]}"
        print(msg, flush=True)
        findings.append(msg)
    return cond


class MCP:
    def __init__(self, port):
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.n = 0

    def rpc(self, method, params=None, timeout=12):
        self.n += 1
        payload = {"jsonrpc": "2.0", "id": self.n, "method": method}
        if params is not None:
            payload["params"] = params
        body = json.dumps(payload).encode("utf-8")
        req = urllib.request.Request(self.url, body, {"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return json.loads(r.read().decode("utf-8", errors="replace"))

    def tools_list(self):
        res = self.rpc("tools/list", {})
        return res.get("result", {}).get("tools", [])

    def call_raw(self, name, args=None, timeout=12):
        return self.rpc("tools/call", {"name": name, "arguments": args if args is not None else {}}, timeout=timeout)

    def alive(self):
        t0 = time.monotonic()
        try:
            res = self.call_raw("session_get_info", {}, timeout=2.0)
            return (time.monotonic() - t0) <= 2.0 and ("result" in res or "error" in res)
        except Exception:
            return False


def start_engine(engine, args, port, log_path):
    eng = subprocess.Popen(
        [engine, "--backend", "None (Dummy)", "--port", str(port), "--no-websockets",
         "--parent-pid", str(os.getpid())] + args,
        stdout=subprocess.PIPE, stderr=open(log_path, "a"), text=True
    )
    t0 = time.monotonic()
    while time.monotonic() - t0 < 180:
        line = eng.stdout.readline()
        if not line:
            break
        if line.startswith("HYPNOMIX-ENGINE READY"):
            return eng
        if line.startswith("HYPNOMIX-ENGINE ERROR"):
            print(line.strip(), flush=True)
            break
    eng.kill()
    raise RuntimeError(f"engine failed to start (see {log_path})")


def stop_engine(eng):
    if eng and eng.poll() is None:
        eng.terminate()
        try:
            eng.wait(timeout=10)
        except subprocess.TimeoutExpired:
            eng.kill()
            eng.wait(timeout=5)


def is_path_key(k):
    kl = k.lower()
    return any(w in kl for w in ("path", "file", "dir", "folder", "out", "wav", "export", "import"))


def bad_values_for_prop(key, schema, scratch_dir, deleted_id):
    ptype = schema.get("type")
    if is_path_key(key):
        # Never pass a path outside the scratch folder
        return [
            "",
            str(scratch_dir / "does-not-exist-9999.wav"),
            12345,
            None,
            ["bad"],
        ]
    vals = [None, [], {"bad": 1}]
    if ptype in ("number", "integer"):
        vals += ["not-a-number", "NaN", "Infinity", -1e9, 1e9, -1]
    elif ptype == "boolean":
        vals += ["yes", 123, ""]
    elif ptype == "string":
        vals += [12345, "", "A" * 10240, "Tést 🎵 日本語", "no-such-id-99999"]
        if deleted_id and ("id" in key.lower() or "track" in key.lower() or "route" in key.lower()):
            vals.append(deleted_id)
    elif ptype == "array":
        vals += ["not-an-array", 123, [None, {"bad": True}]]
    elif ptype == "object":
        vals += ["not-an-object", 123]
    else:
        vals += ["", -1, 1e9, "NaN"]
    return vals


def build_fuzz_cases(tool, scratch_dir, deleted_id):
    name = tool["name"]
    schema = tool.get("inputSchema") or {}
    props = schema.get("properties") or {}
    required = schema.get("required") or []

    cases = []
    # 1. Missing required args
    if required:
        cases.append(("missing_required", {}))
    # 2. Unknown extra arg
    cases.append(("unknown_extra", {"__hx_unknown_arg__": 123}))
    # 3. Per-property bad values (sample key bad values to keep runtime reasonable)
    for k, pschema in props.items():
        for idx, val in enumerate(bad_values_for_prop(k, pschema, scratch_dir, deleted_id)):
            cases.append((f"prop_{k}_{idx}", {k: val}))
    return cases


def fuzz_session(mcp, label, scratch_dir, deleted_id=None):
    tools = mcp.tools_list()
    check(f"{label}: tools/list non-empty", len(tools) > 0, f"got {len(tools)}")
    total_calls = 0
    slow_calls = []
    bad_replies = []
    dead = False

    for tool in tools:
        tname = tool["name"]
        cases = build_fuzz_cases(tool, scratch_dir, deleted_id)
        for cname, args in cases:
            total_calls += 1
            t0 = time.monotonic()
            try:
                res = mcp.call_raw(tname, args, timeout=11.0)
                dt = time.monotonic() - t0
            except Exception as e:
                dt = time.monotonic() - t0
                bad_replies.append(f"{tname} [{cname}] exception after {dt:.2f}s: {e} | args={json.dumps(args)[:120]}")
                if not mcp.alive():
                    dead = True
                    check(f"{label}: engine alive after {tname} [{cname}]", False, f"engine died on {args}")
                    return
                continue

            if dt > 10.0:
                slow_calls.append(f"{tname} [{cname}] took {dt:.2f}s")

            has_valid = ("result" in res and isinstance(res["result"], dict)) or (
                "error" in res and isinstance(res["error"], dict) and "message" in res["error"]
            )
            if not has_valid:
                bad_replies.append(f"{tname} [{cname}] malformed reply: {str(res)[:200]}")

        if not mcp.alive():
            dead = True
            check(f"{label}: engine alive after tool {tname}", False, "engine stopped answering")
            return

    check(f"{label}: fuzzed {total_calls} calls across {len(tools)} tools without crash", not dead)
    check(f"{label}: no tool took > 10s", len(slow_calls) == 0, "; ".join(slow_calls[:5]))
    check(f"{label}: all replies valid JSON-RPC", len(bad_replies) == 0, "; ".join(bad_replies[:5]))


# Tools that take a NEW name, with the argument that carries it, any other arguments they need (dummy values that
# pass up to the name check), and whether the name becomes a file name (then path separators are refused too).
NAME_TOOLS = [
    ("track_add_midi", "name", {}, False),
    ("tracks_add", "name", {"type": "audio"}, False),
    ("buses_add", "name", {}, False),
    ("track_rename", "newName", {"id": "1"}, False),
    ("session_rename", "newName", {}, True),
    ("session_save", "snapshotName", {}, True),
    ("session_save_as", "new_name", {}, True),
    ("session_save_template", "name", {}, True),
    ("markers_add", "name", {}, False),
    ("markers_add_range_samples", "name", {"startSample": 0, "endSample": 100}, False),
    ("markers_rename_by_name", "newName", {"name": "x"}, False),
    ("region_rename", "name", {"region_id": "1"}, False),
    ("midi_region_add_samples", "name", {"trackId": "1"}, False),
]


def name_checks(mcp, label):
    """One shared name check: an over-long, control-character or (for file names) path-separator name is refused
    with a plain error naming the problem, and the engine stays up (a 10,240-character track_add_midi name used
    to segfault it)."""
    bad = [("10240 chars", "A" * 10240, "too long"), ("256 bytes", "B" * 256, "too long"),
           ("newline", "bad\nname", "control"), ("tab", "bad\tname", "control"), ("DEL", "bad\x7fname", "control")]
    for tool, key, extra, is_file in NAME_TOOLS:
        cases = list(bad)
        if is_file:
            cases += [("slash", "a/b", "separator|/"), ("backslash", "a\\b", "separator|backslash")]
        for what, value, word in cases:
            args = dict(extra)
            args[key] = value
            try:
                res = mcp.call_raw(tool, args, timeout=11.0)
            except Exception as e:
                check(f"{label}: {tool} {what} answered", False, e)
                return
            err = res.get("error") or {}
            msg = err.get("message", "")
            if not msg and (res.get("result") or {}).get("isError"):
                msg = json.dumps(res["result"].get("content"))
            check(f"{label}: {tool} refuses a name with {what}", any(w in msg for w in word.split("|")), str(res)[:200])
            if not mcp.alive():
                check(f"{label}: engine alive after {tool} {what}", False, "engine stopped answering")
                return
    for tool, key, extra, is_file in NAME_TOOLS:
        args = dict(extra)
        args[key] = ""
        if tool in ("track_rename", "session_rename", "session_save_as", "session_save_template", "markers_rename_by_name", "region_rename"):
            res = mcp.call_raw(tool, args, timeout=11.0)
            msg = (res.get("error") or {}).get("message", "")
            check(f"{label}: {tool} refuses an empty name", "empty" in msg or "Missing" in msg or "required" in msg, str(res)[:200])
    check(f"{label}: engine alive after the name checks", mcp.alive())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(TOP / "hypnomix/engine/engine-dev"))
    ap.add_argument("--port", type=int, default=5151)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scratch = Path(args.scratch).resolve()
    if scratch.exists():
        shutil.rmtree(scratch)
    scratch.mkdir(parents=True, exist_ok=True)
    t_start = time.monotonic()

    # 1. Empty new session "Demo"
    s1 = scratch / "empty"
    eng = start_engine(args.engine, ["--new", "--", str(s1 / "Demo"), "Demo"], args.port, scratch / "empty.log")
    try:
        mcp = MCP(args.port)
        fuzz_session(mcp, "empty_demo", scratch)
    finally:
        stop_engine(eng)

    # 2. Populated session with 4 tracks + deleted track id
    s2 = scratch / "populated"
    eng = start_engine(args.engine, ["--new", "--", str(s2 / "Demo"), "Demo"], args.port, scratch / "populated.log")
    try:
        mcp = MCP(args.port)
        created_ids = []
        for tname in ("Lead", "Keys", "Bass", "Drums", "TempDeleteMe"):
            try:
                r = mcp.call_raw("track_add", {"name": tname, "kind": "audio"})
                sc = r.get("result", {}).get("structuredContent", {})
                if sc.get("id"):
                    created_ids.append(sc["id"])
            except Exception:
                pass
        deleted_id = created_ids[-1] if created_ids else "deleted-track-1"
        if created_ids:
            try:
                mcp.call_raw("track_delete", {"id": deleted_id})
            except Exception:
                pass
        name_checks(mcp, "populated_demo")
        fuzz_session(mcp, "populated_demo", scratch, deleted_id=deleted_id)
    finally:
        stop_engine(eng)

    if not args.keep:
        shutil.rmtree(scratch, ignore_errors=True)

    print(f"# mcp_fuzz_test: {ok} ok, {fail} failed in {time.monotonic() - t_start:.1f}s", flush=True)
    sys.exit(min(fail, 125))


if __name__ == "__main__":
    main()
