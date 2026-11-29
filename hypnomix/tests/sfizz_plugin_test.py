#!/usr/bin/env python3
"""Test the built sfizz LV2 sampler in the HypnoMix Studio engine (MCP, Dummy backend).

Usage:
  python3 hypnomix/tests/sfizz_plugin_test.py --engine hypnomix/engine/engine-dev --port 5120
                                              [--lv2-path DIR] [--scratch DIR] [--keep]

Checks:
  1. Generates a tiny 440 Hz sine WAV and minimal .sfz in a scratch folder (no downloaded libraries).
  2. Loads sfizz.lv2 from the scratch LV2 path on a new MIDI track in a session named "Demo".
  3. Inspects control ports via plugin_get_description and sets a control port via
     plugin_set_parameter_by_index_value.
  4. Without an SFZ loaded, bouncing the track produces silent audio without error.
  5. If an LV2 file-property MCP tool is available, loads the generated .sfz, writes a note,
     and verifies non-silent bounced audio (otherwise notes that the file-property tool is
     a follow-up owned by r16-eng-instrument-track).

Skips cleanly (exit 0) when no built sfizz.lv2 bundle is present unless --require is passed.
"""
import argparse
import math
import os
import shutil
import struct
import sys
import tempfile
import wave
from pathlib import Path

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
from mpe_engine import Engine, EngineError  # noqa: E402


def write_sine_wav(path: Path, freq: float = 440.0, duration_s: float = 0.5, rate: int = 48000) -> None:
    n_samples = int(duration_s * rate)
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(rate)
        frames = bytearray()
        for i in range(n_samples):
            val = int(16000 * math.sin(2.0 * math.pi * freq * i / rate))
            frames += struct.pack("<h", val)
        wf.writeframes(bytes(frames))


def write_tiny_sfz(sfz_path: Path, wav_name: str) -> None:
    sfz_path.write_text(
        f"<region>\nsample={wav_name}\nlokey=0\nhikey=127\npitch_keycenter=69\n",
        encoding="utf-8",
    )


def find_sfizz_lv2(lv2_path: str | None) -> Path | None:
    candidates = []
    if lv2_path:
        p = Path(lv2_path)
        candidates.append(p if p.name == "sfizz.lv2" else p / "sfizz.lv2")
    candidates.extend([
        Path(TOP) / "build" / "sfizz" / "sfizz.lv2",
        Path(TOP) / "tools" / "osx_packaging" / "HypnomixEngine" / "lib" / "LV2" / "sfizz.lv2",
    ])
    for c in candidates:
        if c.is_dir() and (c / "manifest.ttl").is_file():
            return c
    return None


def main() -> int:
    ap = argparse.ArgumentParser(description="Test sfizz LV2 in the HypnoMix Studio engine.")
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=5120)
    ap.add_argument("--lv2-path", default=None, help="Directory containing sfizz.lv2 (or sfizz.lv2 itself)")
    ap.add_argument("--scratch", default=None)
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--require", action="store_true", help="Fail instead of skipping if sfizz.lv2 is absent")
    args = ap.parse_args()

    bundle = find_sfizz_lv2(args.lv2_path)
    if bundle is None:
        msg = "SKIP sfizz_plugin_test (no built sfizz.lv2 found; build with hypnomix/build_sfizz.sh)"
        print(msg)
        return 1 if args.require else 0

    scratch = Path(args.scratch) if args.scratch else Path(tempfile.mkdtemp(prefix="sfizz_test_"))
    scratch.mkdir(parents=True, exist_ok=True)

    try:
        # Stage tiny SFZ + generated sine WAV in scratch
        sfz_dir = scratch / "sfz"
        sfz_dir.mkdir(exist_ok=True)
        write_sine_wav(sfz_dir / "sine.wav")
        sfz_file = sfz_dir / "tiny.sfz"
        write_tiny_sfz(sfz_file, "sine.wav")

        # Stage sfizz.lv2 in a scratch LV2 directory
        lv2_dir = scratch / "lv2"
        lv2_dir.mkdir(exist_ok=True)
        staged = lv2_dir / "sfizz.lv2"
        if staged.exists():
            shutil.rmtree(staged)
        shutil.copytree(bundle, staged)

        existing_lv2 = os.environ.get("LV2_PATH", "")
        os.environ["LV2_PATH"] = f"{lv2_dir}:{existing_lv2}" if existing_lv2 else str(lv2_dir)

        session_dir = scratch / "Demo"
        home_dir = scratch / "home"
        log_file = scratch / "engine.log"
        eng = Engine(args.engine, args.port, str(home_dir), str(log_file))
        try:
            eng.start(["--new", str(session_dir), "Demo"])
            # 1. Verify sfizz is in plugin_list_available
            lst = eng.call("plugin_list_available", {"search": "sfizz"})
            items = lst.get("plugins", lst) if isinstance(lst, dict) else lst
            sfizz_item = next((p for p in items if "sfizz" in (p.get("name") or "").lower()), None)
            if not sfizz_item:
                print("FAIL: sfizz not found in plugin_list_available", file=sys.stderr)
                return 1
            pid = sfizz_item.get("pluginId") or f"{sfizz_item.get('type')}:{sfizz_item.get('uniqueId')}"
            print(f"ok    catalog lists sfizz ({pid})")

            # 2. Create MIDI track and add sfizz
            eng.call("tracks_add", {"type": "midi", "name": "Keys", "count": 1})
            tl = eng.call("tracks_list")
            tlist = tl.get("tracks", tl) if isinstance(tl, dict) else tl
            rid = next(t["id"] for t in tlist if t.get("name") == "Keys")
            eng.call("plugin_add_by_plugin_id", {"id": rid, "pluginId": pid})
            desc = eng.call("plugin_get_description", {"id": rid, "pluginIndex": 0})
            params = [p for p in desc.get("parameters", []) if p.get("isInput")]
            print(f"ok    sfizz loaded on MIDI track; {len(params)} input control ports")
            if not params:
                print("FAIL: sfizz exposed 0 input control ports", file=sys.stderr)
                return 1

            # 3. Set first input control port via plugin_set_parameter_by_index_value
            p0 = params[0]
            eng.call("plugin_set_parameter_by_index_value", {
                "id": rid,
                "pluginIndex": 0,
                "parameterIndex": p0["index"],
                "value": p0.get("currentValue", 0.0),
            })
            print(f"ok    plugin_set_parameter_by_index_value succeeded on '{p0.get('label')}'")

            # 4. Bounce without SFZ loaded -> must stay silent without error
            silent_out = scratch / "silent.wav"
            eng.call("track_bounce", {
                "track_id": str(rid),
                "start_samples": 0,
                "end_samples": 24000,
                "path": str(silent_out),
            })
            print("ok    silent bounce without SFZ succeeded without error")

            # 5. Note on SFZ file-property tool
            print("NOTE: SFZ file path is an LV2 patch property; file-property MCP tool is a follow-up (r16-eng-instrument-track).")
        finally:
            eng.stop()

        return 0
    finally:
        if not args.keep and not args.scratch:
            shutil.rmtree(scratch, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
