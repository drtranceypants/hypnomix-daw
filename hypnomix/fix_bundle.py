#!/usr/bin/env python3
"""Make Hypnomix.app self-contained and launchable on Apple Silicon, after tools/osx_packaging/osx_build.

osx_build copies the libraries it finds by absolute path. Homebrew libraries also link each other through @rpath,
which it misses, and every install_name_tool rewrite breaks the binary's ad-hoc signature, which macOS refuses
to load on arm64. This script:

  1. walks every Mach-O file in the bundle,
  2. copies any dependency that lives in Homebrew (absolute /opt/homebrew/... or @rpath/NAME found there) into
     Contents/lib, and points the reference at @executable_path/../lib/NAME,
  3. repeats until nothing is missing,
  4. ad-hoc signs every Mach-O file, then the bundle.

  python3 hypnomix/fix_bundle.py path/to/Hypnomix.app [--check]
"""
import shutil
import subprocess
import sys
from pathlib import Path

BREW = Path("/opt/homebrew")


def run(*a):
    return subprocess.run(a, capture_output=True, text=True)


def is_macho(p):
    try:
        with open(p, "rb") as f:
            head = f.read(4)
    except OSError:
        return False
    return head in (b"\xcf\xfa\xed\xfe", b"\xfe\xed\xfa\xcf", b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca")


def deps(p):
    out = run("otool", "-L", str(p)).stdout.splitlines()[1:]
    return [l.strip().split(" (")[0] for l in out if l.strip()]


def find_in_brew(name):
    for d in (BREW / "lib", *sorted((BREW / "opt").glob("*/lib"))):
        c = d / name
        if c.exists():
            return c.resolve()
    return None


def main():
    app = Path(sys.argv[1]).resolve()
    check = "--check" in sys.argv
    lib = app / "Contents" / "lib"
    lib.mkdir(exist_ok=True)
    changed = copied = 0
    missing = set()
    for _round in range(10):
        new = 0
        files = [p for p in app.rglob("*") if p.is_file() and not p.is_symlink() and is_macho(p)]
        for f in files:
            for d in deps(f):
                name = Path(d).name
                src = None
                if d.startswith(str(BREW)) or d.startswith("/usr/local/"):
                    src = Path(d).resolve() if Path(d).exists() else find_in_brew(name)
                elif d.startswith("@rpath/") or d.startswith("@loader_path/") or d.startswith("@executable_path/"):
                    if (lib / name).exists():
                        continue
                    src = find_in_brew(name)
                    if src is None:
                        continue          # a framework or bundle-internal path that is not Homebrew's
                else:
                    continue
                if src is None:
                    missing.add(f"{d} (needed by {f.relative_to(app)})")
                    continue
                if check:
                    missing.add(f"{d} (needed by {f.relative_to(app)})")
                    continue
                dst = lib / name
                if not dst.exists():
                    shutil.copy2(src, dst)
                    dst.chmod(0o755)
                    run("install_name_tool", "-id", f"@executable_path/../lib/{name}", str(dst))
                    copied += 1
                    new += 1
                if not d.startswith("@"):
                    run("install_name_tool", "-change", d, f"@executable_path/../lib/{name}", str(f))
                    changed += 1
        if not new:
            break
    if check:
        print("\n".join(sorted(missing)) or "nothing missing")
        return 1 if missing else 0
    signed = 0
    for f in sorted(app.rglob("*"), key=lambda p: -len(p.parts)):
        if f.is_file() and not f.is_symlink() and is_macho(f):
            if run("codesign", "--force", "--sign", "-", str(f)).returncode == 0:
                signed += 1
    r = run("codesign", "--force", "--deep", "--sign", "-", str(app))
    v = run("codesign", "--verify", "--deep", "--strict", str(app))
    print(f"copied {copied} libraries, rewrote {changed} references, signed {signed} files; "
          f"verify: {'ok' if v.returncode == 0 else v.stderr.strip()}")
    for m in sorted(missing):
        print("still missing:", m)
    return 0 if v.returncode == 0 and not missing else 1


if __name__ == "__main__":
    sys.exit(main())
