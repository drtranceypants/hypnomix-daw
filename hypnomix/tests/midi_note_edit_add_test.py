#!/usr/bin/env python3
"""Atomic add+edit+delete in midi_note_edit (single undo step) test.

  midi_note_edit_add_test.py [--engine hypnomix/engine/engine-dev] [--port 5047] --scratch DIR [--keep]

Verifies:
  - Chop: delete 1 long note + add 4 chopped notes in one midi_note_edit call
    (using start/length), then single session_undo restores the exact original notes.
  - Arpeggiate / Replace selection: delete + edit + add (using startBeats/lengthBeats)
    in one midi_note_edit call, then single session_undo restores the exact original notes.
  - Validation errors: add+delete conflict, missing note, conflicting start/startBeats.
"""
import argparse
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

results = []


def check(name, ok, detail=""):
    results.append({"check": name, "ok": bool(ok), "detail": detail})
    print(("PASS " if ok else "FAIL ") + name + (": " + detail if detail else ""), flush=True)
    return ok


class Engine:
    def __init__(self, exe, port, home, log):
        self.exe = exe
        self.port = port
        self.home = home
        self.log = log
        self.proc = None
        self.n = 0

    def start(self, session_dir, timeout=120):
        for i in range(60):
            sk = socket.socket()
            sk.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            try:
                sk.bind(("127.0.0.1", self.port))
                break
            except OSError:
                if i == 59:
                    raise RuntimeError(f"port {self.port} is in use")
                time.sleep(0.5)
            finally:
                sk.close()

        os.makedirs(self.home, exist_ok=True)
        env = dict(
            os.environ,
            HOME=self.home,
            XDG_CONFIG_HOME=os.path.join(self.home, ".config"),
            HYPNOMIX_HOME=os.path.join(self.home, "hx"),
            HYPNOMIX_APP_HOME=os.path.join(self.home, "hx-app"),
            HYPNOMIX_DISKCARE="off",
        )
        cmd = [
            self.exe,
            "--backend", "None (Dummy)",
            "--port", str(self.port),
            "--no-websockets",
            "--parent-pid", str(os.getpid()),
            "--new", "--rate", "48000", session_dir, "TestSession",
        ]
        with open(self.log, "a") as f:
            f.write("\n--- start " + " ".join(cmd) + "\n")
        self.proc = subprocess.Popen(
            cmd,
            stdout=open(self.log, "a"),
            stderr=subprocess.STDOUT,
            env=env,
        )
        t0 = time.time()
        while time.time() - t0 < timeout:
            txt = open(self.log).read().split("--- start")[-1]
            if "HYPNOMIX-ENGINE READY" in txt:
                return
            if "HYPNOMIX-ENGINE ERROR" in txt or self.proc.poll() is not None:
                self.stop()
                raise RuntimeError("engine did not start: " + txt[-800:])
            time.sleep(0.2)
        self.stop()
        raise RuntimeError(f"engine did not get ready in {timeout} s")

    def stop(self):
        if self.proc is not None:
            try:
                self.proc.terminate()
                self.proc.wait(timeout=10)
            except Exception:
                try:
                    self.proc.kill()
                except Exception:
                    pass
            self.proc = None

    def call_raw(self, name, args=None, timeout=60):
        self.n += 1
        body = json.dumps(
            {
                "jsonrpc": "2.0",
                "id": self.n,
                "method": "tools/call",
                "params": {"name": name, "arguments": args or {}},
            }
        ).encode()
        req = urllib.request.Request(
            f"http://127.0.0.1:{self.port}/mcp",
            data=body,
            headers={"Content-Type": "application/json"},
        )
        return json.loads(urllib.request.urlopen(req, timeout=timeout).read())

    def call(self, name, args=None, timeout=60):
        r = self.call_raw(name, args, timeout=timeout)
        if "error" in r:
            raise RuntimeError(f"{name} failed: {r['error']}")
        res = r.get("result", {})
        if res.get("isError"):
            raise RuntimeError(f"{name} isError: {res}")
        return res.get("structuredContent", res)


def note_sig(n):
    return (
        int(n["note"]),
        round(float(n["startRegionBeats"]), 4),
        round(float(n["lengthBeats"]), 4),
        int(n["velocity"]),
        int(n["channel"]),
    )


def list_sigs(eng, region_id):
    res = eng.call("midi_note_list", {"regionId": region_id})
    notes = res.get("notes", [])
    return sorted(note_sig(n) for n in notes), notes


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=5047)
    ap.add_argument("--scratch", default=None)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scratch = args.scratch or tempfile.mkdtemp(prefix="hx-midi-edit-add-")
    os.makedirs(scratch, exist_ok=True)
    home = os.path.join(scratch, "home")
    session_dir = os.path.join(scratch, "session")
    log = os.path.join(scratch, "engine.log")

    eng = Engine(args.engine, args.port, home, log)
    try:
        eng.start(session_dir)

        tr = eng.call("track_add_midi", {"name": "Piano"})
        track_id = tr.get("trackId") or tr.get("id") or tr.get("track", {}).get("id")
        if not track_id:
            raise RuntimeError(f"Unexpected track_add_midi response: {tr}")
        reg = eng.call("midi_region_add", {"trackId": track_id, "name": "Clip", "startBar": 1, "startBeat": 1, "endBar": 3, "endBeat": 1})
        region_id = reg.get("created", {}).get("regionId") or reg.get("regionId") or reg.get("id") or reg.get("region", {}).get("id")
        if not region_id:
            raise RuntimeError(f"Unexpected midi_region_add response: {reg}")

        n1 = eng.call("midi_note_add", {"regionId": region_id, "note": 60, "regionBeat": 0.0, "lengthBeats": 2.0, "velocity": 100, "channel": 1})
        n2 = eng.call("midi_note_add", {"regionId": region_id, "note": 64, "regionBeat": 2.0, "lengthBeats": 2.0, "velocity": 90, "channel": 1})
        n1_id = n1["added"]["noteId"]
        n2_id = n2["added"]["noteId"]

        orig_sigs, _ = list_sigs(eng, region_id)
        expected_orig = sorted([
            (60, 0.0, 2.0, 100, 1),
            (64, 2.0, 2.0, 90, 1),
        ])
        check("initial_notes", orig_sigs == expected_orig, f"got {orig_sigs}")

        # 1. Chop: delete n1 (len 2.0) and add 4 x 0.5-beat notes using start/length
        chop_res = eng.call("midi_note_edit", {
            "regionId": region_id,
            "edits": [
                {"noteId": n1_id, "delete": True},
                {"add": True, "note": 60, "start": 0.0, "length": 0.5, "velocity": 100, "channel": 1},
                {"add": True, "note": 60, "start": 0.5, "length": 0.5, "velocity": 95, "channel": 1},
                {"add": True, "note": 60, "start": 1.0, "length": 0.5, "velocity": 90, "channel": 1},
                {"add": True, "note": 60, "start": 1.5, "length": 0.5, "velocity": 85, "channel": 1},
            ],
        })
        s = chop_res["summary"]
        check(
            "chop_summary",
            s["deleted"] == 1 and s["added"] == 4 and s["rejected"] == 0 and len(chop_res.get("added", [])) == 4,
            f"summary={s}",
        )
        chopped_sigs, _ = list_sigs(eng, region_id)
        expected_chopped = sorted([
            (60, 0.0, 0.5, 100, 1),
            (60, 0.5, 0.5, 95, 1),
            (60, 1.0, 0.5, 90, 1),
            (60, 1.5, 0.5, 85, 1),
            (64, 2.0, 2.0, 90, 1),
        ])
        check("chop_notes_applied", chopped_sigs == expected_chopped, f"got {chopped_sigs}")

        # Single undo restores exact original notes
        eng.call("session_undo", {})
        after_undo_sigs, after_undo_notes = list_sigs(eng, region_id)
        check("chop_single_undo_restores_original", after_undo_sigs == expected_orig, f"got {after_undo_sigs}")

        # Re-fetch noteIds after undo
        by_pitch = {int(n["note"]): n["noteId"] for n in after_undo_notes}
        n1_id = by_pitch[60]
        n2_id = by_pitch[64]

        # 2. Arpeggiate / Replace selection: delete n1, edit n2 velocity, add 3 arpeggio notes using startBeats/lengthBeats
        arp_res = eng.call("midi_note_edit", {
            "regionId": region_id,
            "edits": [
                {"noteId": n1_id, "delete": True},
                {"noteId": n2_id, "velocity": 115},
                {"add": True, "note": 60, "startBeats": 0.0, "lengthBeats": 0.5, "velocity": 105},
                {"add": True, "note": 64, "startBeats": 0.5, "lengthBeats": 0.5, "velocity": 105},
                {"add": True, "note": 67, "startBeats": 1.0, "lengthBeats": 0.5, "velocity": 105, "channel": 2},
            ],
        })
        s2 = arp_res["summary"]
        check(
            "arp_summary",
            s2["deleted"] == 1 and s2["changed"] == 1 and s2["added"] == 3 and s2["rejected"] == 0,
            f"summary={s2}",
        )
        arp_sigs, _ = list_sigs(eng, region_id)
        expected_arp = sorted([
            (60, 0.0, 0.5, 105, 1),
            (64, 0.5, 0.5, 105, 1),
            (67, 1.0, 0.5, 105, 2),
            (64, 2.0, 2.0, 115, 1),
        ])
        check("arp_notes_applied", arp_sigs == expected_arp, f"got {arp_sigs}")

        # Single undo restores exact original notes (including n2 velocity 90)
        eng.call("session_undo", {})
        after_undo2_sigs, _ = list_sigs(eng, region_id)
        check("arp_single_undo_restores_original", after_undo2_sigs == expected_orig, f"got {after_undo2_sigs}")

        # 3. Validation errors
        r_both = eng.call_raw("midi_note_edit", {
            "regionId": region_id,
            "edits": [{"add": True, "delete": True, "note": 60, "start": 0.0, "length": 0.5}],
        })
        check("reject_add_and_delete", "error" in r_both, f"resp={r_both}")

        r_no_note = eng.call_raw("midi_note_edit", {
            "regionId": region_id,
            "edits": [{"add": True, "start": 0.0, "length": 0.5}],
        })
        check("reject_add_missing_note", "error" in r_no_note, f"resp={r_no_note}")

        r_dup_start = eng.call_raw("midi_note_edit", {
            "regionId": region_id,
            "edits": [{"add": True, "note": 60, "start": 0.0, "startBeats": 0.0, "length": 0.5}],
        })
        check("reject_add_duplicate_start", "error" in r_dup_start, f"resp={r_dup_start}")

    finally:
        eng.stop()
        if not args.keep and args.scratch is None:
            shutil.rmtree(scratch, ignore_errors=True)

    failed = [r for r in results if not r["ok"]]
    print(f"\nSummary: {len(results) - len(failed)}/{len(results)} passed", flush=True)
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
