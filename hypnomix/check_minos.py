#!/usr/bin/env python3
"""Fail when any Mach-O file under the given paths needs a newer macOS than --max-minos (or has another arch).

  python3 hypnomix/check_minos.py --max-minos 13.0 [--arch arm64] PATH [PATH ...]

The minimum macOS of a Mach-O is LC_BUILD_VERSION's minos (or LC_VERSION_MIN_MACOSX's version on old files).
macOS refuses to load a library whose minos is newer than the running system, so one stray Homebrew dylib
(built for the builder's macOS) makes the whole engine fail to start on older Macs. Prints the minos
distribution and every offender; exit 1 when there is one. Used by hypnomix/build_deps_macos.sh,
hypnomix/build_engine_macos.sh and the engine release workflows.
"""
import argparse
import os
import re
import subprocess
import sys
from collections import Counter
from pathlib import Path

MAGICS = (b"\xcf\xfa\xed\xfe", b"\xfe\xed\xfa\xcf", b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca")


def is_macho(p):
    try:
        with open(p, "rb") as f:
            return f.read(4) in MAGICS
    except OSError:
        return False


def machos(paths):
    for root in paths:
        root = Path(root)
        items = [root] if root.is_file() else sorted(root.rglob("*"))
        for p in items:
            if p.is_file() and not p.is_symlink() and is_macho(p):
                yield p


def minos(p):
    """(major, minor) for the lowest-arch slice's minimum macOS, or None when no version command is found."""
    out = subprocess.run(["otool", "-l", str(p)], capture_output=True, text=True).stdout
    found = []
    for m in re.finditer(r"cmd LC_BUILD_VERSION\n(?:.*\n){0,3}?\s*minos (\d+)\.(\d+)", out):
        found.append((int(m.group(1)), int(m.group(2))))
    for m in re.finditer(r"cmd LC_VERSION_MIN_MACOSX\n(?:.*\n){0,2}?\s*version (\d+)\.(\d+)", out):
        found.append((int(m.group(1)), int(m.group(2))))
    return max(found) if found else None


def archs(p):
    return subprocess.run(["lipo", "-archs", str(p)], capture_output=True, text=True).stdout.split()


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--max-minos", required=True, help="highest allowed minimum macOS, e.g. 13.0")
    ap.add_argument("--arch", help="every file must be exactly this one architecture (arm64 or x86_64)")
    ap.add_argument("paths", nargs="+")
    a = ap.parse_args(argv)
    limit = tuple(int(x) for x in a.max_minos.split(".")[:2])
    counts, bad = Counter(), []
    for p in machos(a.paths):
        v = minos(p)
        counts["unknown" if v is None else f"{v[0]}.{v[1]}"] += 1
        if v is None:
            bad.append(f"{p}: no minimum macOS recorded")
        elif v > limit:
            bad.append(f"{p}: minos {v[0]}.{v[1]} > {a.max_minos}")
        if a.arch:
            ar = archs(p)
            if ar != [a.arch]:
                bad.append(f"{p}: archs {ar}, expected [{a.arch}]")
    total = sum(counts.values())
    dist = ", ".join(f"{k}: {n}" for k, n in sorted(counts.items(), key=lambda kv: (kv[0] == "unknown", kv[0])))
    print(f"{total} Mach-O files; minos {dist or 'none'}")
    if total == 0:
        print("no Mach-O files found", file=sys.stderr)
        return 1
    for b in bad:
        print(f"MINOS CHECK FAIL: {b}", file=sys.stderr)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
