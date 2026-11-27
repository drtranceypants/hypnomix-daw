#!/usr/bin/env python3
"""Bridge between the Hypnomix DAW's built-in panel and the hypnomix toolkit.

The panel (gtk2_ardour/hypnomix_panel.cc) runs this through hypnomix-bridge.sh, which picks the Python that
has hypnomix installed. Everything the panel shows comes from the same commands a person types:

  bridge.py scan   SESSION.ardour SCAN_DIR        hypnomix scan (output streamed, changes nothing)
  bridge.py list   SCAN_DIR                       one finding per line, tab separated (see FIELDS)
  bridge.py decide SCAN_DIR ID approve|skip|clear [NOTE]
  bridge.py apply  SCAN_DIR OUT.ardour            hypnomix fix --approved (a new snapshot beside the original)

The panel parses only `list`; every other command's output is shown as a log.
"""
import json
import re
import sys
from pathlib import Path

FIELDS = ("id", "severity", "applies", "decision", "track", "where", "problem", "fix", "seconds")


def _clean(v):
    return " ".join(str(v if v is not None else "").split())


def _hypnomix(args):
    from hypnomix.cli import main
    sys.argv = ["hypnomix"] + args
    try:
        main(args)
    except SystemExit as e:
        if e.code not in (None, 0):
            print(e.code if isinstance(e.code, str) else f"hypnomix exited with {e.code}", file=sys.stderr)
            return 1
    return 0


def _seconds(f):
    """Where the finding is, in seconds from the session start, when the finding says so."""
    for k in ("start_s", "time_s", "t", "start", "at_s"):
        v = f.get(k)
        if isinstance(v, (int, float)):
            return f"{v:.3f}"
    e = f.get("edit")
    if isinstance(e, dict) and isinstance(e.get("t"), (int, float)):
        return f"{e['t']:.3f}"
    m = re.search(r"\((-?[0-9]+(?:\.[0-9]+)?) s\)", str(f.get("where") or ""))     # "1.3.04 (2.00 s)"
    return m.group(1) if m else ""


def cmd_list(sd):
    sd = Path(sd)
    data = json.loads((sd / "findings.json").read_text())
    dec = {}
    if (sd / "decisions.json").exists():
        dec = json.loads((sd / "decisions.json").read_text())
    for f in data["findings"]:
        e = dec.get(f["id"])
        d = e.get("decision", "") if isinstance(e, dict) else (e or "")
        row = {**f, "decision": d, "seconds": _seconds(f)}
        print("\t".join(_clean(row.get(k)) for k in FIELDS))
    return 0


def _abs(p):
    return str(Path(p).expanduser().resolve())


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    cmd, rest = argv[0], argv[1:]
    if cmd == "scan" and len(rest) == 2:
        return _hypnomix(["scan", _abs(rest[0]), "--out", _abs(rest[1])])
    if cmd == "list" and len(rest) == 1:
        return cmd_list(rest[0])
    if cmd == "decide" and len(rest) >= 3:
        sd, fid, what = rest[:3]
        if what == "clear":
            p = Path(sd) / "decisions.json"
            dec = json.loads(p.read_text()) if p.exists() else {}
            dec.pop(fid, None)
            p.write_text(json.dumps(dec, indent=1))
            return 0
        args = ["fix", sd, "--decide", f"{fid}={what}"]
        if len(rest) > 3 and rest[3].strip():
            args.append(f"--note={rest[3]}")     # one token: a note like "-3dB" is not an option
        return _hypnomix(args)
    if cmd == "apply" and len(rest) == 2:
        return _hypnomix(["fix", _abs(rest[0]), "--approved", "--out", _abs(rest[1])])
    print(f"unknown command: {' '.join(argv)}", file=sys.stderr)
    return 2


if __name__ == "__main__":
    try:
        rc = main(sys.argv[1:])
    except Exception as e:                       # the panel shows the log; say what broke in one line
        import traceback
        traceback.print_exc()
        rc = 1
    sys.stdout.flush()
    print(f"@@status {rc or 0}", flush=True)
    import time
    time.sleep(0.3)        # let the panel's reader take the status line before the pipe closes
    sys.exit(rc or 0)
