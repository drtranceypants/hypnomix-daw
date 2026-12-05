#!/usr/bin/env python3
"""Make Hypnomix.app self-contained and launchable on Apple Silicon, after tools/osx_packaging/osx_build,
and (with --engine-kit) build the engine kit another app embeds.

osx_build copies the libraries it finds by absolute path. Homebrew libraries also link each other through @rpath,
which it misses, and every install_name_tool rewrite breaks the binary's ad-hoc signature, which macOS refuses
to load on arm64. This script:

  1. walks every Mach-O file in the bundle,
  2. copies any dependency that lives in Homebrew (absolute /opt/homebrew/... or @rpath/NAME found there) into
     Contents/lib, and points the reference at @executable_path/../lib/NAME,
  3. points every remaining @rpath/@loader_path reference to a library that is in Contents/lib at
     @executable_path/../lib/NAME too, and deletes LC_RPATH entries outside the bundle (a Homebrew rpath would
     otherwise be searched first whenever Homebrew is installed),
  4. repeats until nothing is missing,
  5. ad-hoc signs every Mach-O file, then the bundle.

  python3 hypnomix/fix_bundle.py path/to/Hypnomix.app [--check] [--engine-kit DIR]

--engine-kit DIR (re)creates DIR as the engine kit, from the fixed bundle:

  DIR/bin/hypnomix-engine   launcher (sets the kit's data/config/module paths, execs lib/hypnomix-engine)
  DIR/lib/                  the engine binary, every library it and its modules load (dependency closure),
                            surfaces/ (mcp_http, websockets, ...), panners/, backends/, LV2/ (ACE + hx plug-ins,
                            LV2 core specs), the vamp plug-ins and the exec wrapper
  DIR/share/                the engine's data and config (system_config, export formats, templates, Lua
                            scripts, MIDNAM patch files, web surfaces, ...); GUI-only files are left out

The kit keeps the bundle's Contents/lib layout, so the @executable_path/../lib/NAME references resolve with the
binary in DIR/lib and nothing needs rewriting. An app embeds it as Contents/Resources/engine and runs
Contents/Resources/engine/bin/hypnomix-engine. --check-kit DIR only checks an existing kit.
"""
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

BREW = Path(os.environ.get("HYPNOMIX_DEP_PREFIX", "/opt/homebrew"))
DEP_PREFIXES = (str(BREW), "/opt/homebrew/", "/usr/local/", "/opt/local/")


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


def own_id(p):
    out = run("otool", "-D", str(p)).stdout.splitlines()[1:]
    return out[0].strip() if out else None


def rpaths(p):
    """LC_RPATH entries of a Mach-O file"""
    out, lines = [], run("otool", "-l", str(p)).stdout.splitlines()
    for i, l in enumerate(lines):
        if l.strip() == "cmd LC_RPATH":
            for k in lines[i + 1:i + 4]:
                k = k.strip()
                if k.startswith("path "):
                    out.append(k[5:].rsplit(" (offset", 1)[0])
    return out


def macho_minos(p):
    """Return (major, minor) minimum macOS version from otool -l, or None."""
    out = run("otool", "-l", str(p)).stdout
    m = re.search(r"LC_BUILD_VERSION[\s\S]{0,200}?minos\s+(\d+)\.(\d+)", out)
    if not m:
        m = re.search(r"cmd LC_VERSION_MIN_MACOSX[\s\S]{0,120}?version\s+(\d+)\.(\d+)", out)
    return (int(m.group(1)), int(m.group(2))) if m else None


def find_in_brew(name):
    for d in (BREW / "lib", *sorted((BREW / "opt").glob("*/lib"))):
        c = d / name
        if c.exists():
            return c.resolve()
    return None


def machos(root):
    return [p for p in root.rglob("*") if p.is_file() and not p.is_symlink() and is_macho(p)]


KIT_ENTITLEMENTS = Path(__file__).resolve().parent / "engine" / "kit.entitlements"
KIT_ENTITLED_BINARIES = {
    "hypnomix-engine",
    "ardour-vst-scanner",
    "ardour-vst3-scanner",
    "ardour-au-scanner",
    "DragonflyHallReverb_dsp.dylib",
    "DragonflyRoomReverb_dsp.dylib",
    "DragonflyPlateReverb_dsp.dylib",
    "DragonflyEarlyReflections_dsp.dylib",
}


def sign_all(root, identity="-", use_kit_entitlements=False, entitlements=None):
    signed = 0
    for f in sorted(machos(root), key=lambda p: -len(p.parts)):
        cmd = ["codesign", "--force"]
        if entitlements:
            cmd += ["--options", "runtime", "--entitlements", str(entitlements)]
        elif use_kit_entitlements and f.name in KIT_ENTITLED_BINARIES:
            cmd += ["--options", "runtime", "--entitlements", str(KIT_ENTITLEMENTS)]
        cmd += ["--sign", identity, str(f)]
        if run(*cmd).returncode == 0:
            signed += 1
    return signed


def sign_kit(kit, identity="-"):
    return sign_all(kit, identity=identity, use_kit_entitlements=True)


# ---- the bundle -----------------------------------------------------------------------------------------------
def fix_app(app, check):
    lib = app / "Contents" / "lib"
    lib.mkdir(exist_ok=True)
    changed = copied = 0
    missing = set()
    for _round in range(10):
        new = 0
        for f in machos(app):
            oid = own_id(f)
            if oid and (any(oid.startswith(pfx) for pfx in DEP_PREFIXES) or "/build/libs/" in oid or "/Users/" in oid):
                if check:
                    missing.add(f"LC_ID_DYLIB {oid} (in {f.relative_to(app)})")
                else:
                    r = run("install_name_tool", "-id", f"@executable_path/../lib/{f.name}", str(f))
                    if r.returncode != 0:
                        run("install_name_tool", "-id", f"@rpath/{f.name}", str(f))
                    oid = own_id(f)
                    changed += 1
            for d in deps(f):
                if d == oid:
                    continue
                name = Path(d).name
                src = None
                if any(d.startswith(pfx) for pfx in DEP_PREFIXES) or "/build/libs/" in d:
                    src = Path(d).resolve() if Path(d).exists() else find_in_brew(name)
                elif d.startswith("@rpath/") or d.startswith("@loader_path/"):
                    if (lib / name).exists():
                        if not check:
                            run("install_name_tool", "-change", d, f"@executable_path/../lib/{name}", str(f))
                            changed += 1
                        continue
                    src = find_in_brew(name)
                    if src is None:
                        continue          # a framework or bundle-internal path that is not Homebrew's
                elif d.startswith("@executable_path/"):
                    if (lib / name).exists():
                        continue
                    src = find_in_brew(name)
                    if src is None:
                        continue
                else:
                    continue
                if src is None or check:
                    missing.add(f"{d} (needed by {f.relative_to(app)})")
                    continue
                dst = lib / name
                if not dst.exists():
                    shutil.copy2(src, dst)
                    dst.chmod(0o755)
                    run("install_name_tool", "-id", f"@executable_path/../lib/{name}", str(dst))
                    copied += 1
                    new += 1
                r = run("install_name_tool", "-change", d, f"@executable_path/../lib/{name}", str(f))
                if r.returncode != 0:
                    run("install_name_tool", "-change", d, f"@rpath/{name}", str(f))
                changed += 1
        if not new:
            break
    # rpaths outside the bundle (Homebrew's, the build tree's) would be searched before anything else
    for f in machos(app):
        for rp in rpaths(f):
            if not rp.startswith("@"):
                if check:
                    missing.add(f"LC_RPATH {rp} (in {f.relative_to(app)})")
                else:
                    run("install_name_tool", "-delete_rpath", rp, str(f))
                    changed += 1
    if check:
        print("\n".join(sorted(missing)) or "nothing missing")
        return 1 if missing else 0
    signed = sign_all(app)
    run("codesign", "--force", "--deep", "--sign", "-", str(app))
    v = run("codesign", "--verify", "--deep", "--strict", str(app))
    print(f"copied {copied} libraries, rewrote {changed} references, signed {signed} files; "
          f"verify: {'ok' if v.returncode == 0 else v.stderr.strip()}")
    for m in sorted(missing):
        print("still missing:", m)
    return 0 if v.returncode == 0 and not missing else 1


# ---- the engine kit -------------------------------------------------------------------------------------------
LAUNCHER = """#!/bin/sh
# Hypnomix engine kit launcher (hypnomix/fix_bundle.py --engine-kit). The kit runs from wherever it is copied
# (an app embeds it as Contents/Resources/engine); it needs nothing outside it but the system.
KIT=$(cd "$(dirname "$0")/.." && pwd)
export ARDOUR_DATA_PATH="$KIT/share"
export ARDOUR_CONFIG_PATH="$KIT/share"
export ARDOUR_INSTANT_XML_PATH="$KIT/share"
export ARDOUR_DLL_PATH="$KIT/lib"
export VAMP_PATH="$KIT/lib"
export LADSPA_PATH="$KIT/lib/ladspa"
# a developer shell may point these at a build tree: the kit uses its own modules and data only
unset ARDOUR_SURFACES_PATH ARDOUR_PANNER_PATH ARDOUR_BACKEND_PATH ARDOUR_EXPORT_FORMATS_PATH \\
      ARDOUR_MIDI_PATCH_PATH ARDOUR_MIDIMAPS_PATH ARDOUR_MCP_PATH ARDOUR_THEMES_PATH SUIL_MODULE_DIR \\
      DYLD_LIBRARY_PATH DYLD_FALLBACK_LIBRARY_PATH DYLD_FRAMEWORK_PATH DYLD_INSERT_LIBRARIES
exec "$KIT/lib/hypnomix-engine" "$@"
"""

# Contents/lib entries the engine loads at run time (the rest of lib/ is copied only when something here needs it)
KIT_MODULE_DIRS = ("surfaces", "panners", "backends", "LV2")
KIT_EXTRA_LIBS = ("libardourvampplugins.dylib", "libardourvamppyin.dylib", "ardour-exec-wrapper",
                  "ardour-vst-scanner", "ardour-vst3-scanner", "ardour-au-scanner")
# Contents/Resources entries that only the GUI uses
GUI_ONLY = {"icons", "resources", "themes", "locale", "media", "hypnomix", "fonts.conf", "appIcon.icns",
            "typeArdour.icns", "InfoPlist.strings", "ArdourMono.ttf", "ArdourSans.ttf", "clearlooks.rc",
            "default_ui_config", "ardour.keys", "ardour.menus"}
SYSTEM_PREFIXES = ("/usr/lib/", "/System/Library/")


def resolve_ref(ref, image, kit_lib):
    """where a load command of `image` (a file in the kit) points, or None for a system library"""
    if ref.startswith(SYSTEM_PREFIXES):
        return None
    name = Path(ref).name
    if ref.startswith("@executable_path/../lib/"):
        return kit_lib / ref[len("@executable_path/../lib/"):]
    if ref.startswith("@loader_path/"):
        return (image.parent / ref[len("@loader_path/"):]).resolve()
    if ref.startswith("@rpath/"):
        return kit_lib / name
    return Path(ref)          # absolute: must not happen in the kit


def make_kit(app, kit):
    lib, res = app / "Contents" / "lib", app / "Contents" / "Resources"
    eng = lib / "hypnomix-engine"
    if not eng.exists():
        print(f"no engine in the bundle ({eng}): build hypnomix/engine first")
        return 1
    if kit.exists():
        shutil.rmtree(kit)
    klib, kshare, kbin = kit / "lib", kit / "share", kit / "bin"
    for d in (klib, kshare, kbin):
        d.mkdir(parents=True)

    # seeds: the engine, every run-time module, the extras
    shutil.copy2(eng, klib / eng.name)
    for d in KIT_MODULE_DIRS:
        if (lib / d).is_dir():
            shutil.copytree(lib / d, klib / d, symlinks=True)
    # Include Dragonfly Reverb LV2 bundles + licence from build/libs/LV2 if not already in the app bundle
    build_lv2 = Path(__file__).resolve().parent.parent / "build" / "libs" / "LV2"
    if build_lv2.is_dir():
        (klib / "LV2").mkdir(parents=True, exist_ok=True)
        for p in sorted(build_lv2.glob("Dragonfly*.lv2")):
            dst = klib / "LV2" / p.name
            if not dst.exists():
                shutil.copytree(p, dst, symlinks=True)
        lic = build_lv2 / "DRAGONFLY-LICENSE.txt"
        if lic.is_file() and not (klib / "LV2" / lic.name).exists():
            shutil.copy2(lic, klib / "LV2" / lic.name)
    for n in KIT_EXTRA_LIBS:
        if (lib / n).exists():
            shutil.copy2(lib / n, klib / n)

    # dependency closure from the bundle's lib/
    problems, todo, seen = [], machos(klib), set()
    while todo:
        f = todo.pop()
        if f in seen:
            continue
        seen.add(f)
        oid = own_id(f)
        for d in deps(f):
            if d == oid:
                continue
            t = resolve_ref(d, f, klib)
            if t is None:
                continue
            if not str(t).startswith(str(klib)):
                problems.append(f"{f.relative_to(kit)} loads {d} (outside the kit)")
                continue
            if not t.exists():
                src = lib / t.relative_to(klib)
                if not src.exists():
                    problems.append(f"{f.relative_to(kit)} loads {d}: not in the bundle either")
                    continue
                t.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(src, t)
                todo.append(t)

    # data and config
    for e in sorted(res.iterdir()):
        if e.name in GUI_ONLY:
            continue
        (shutil.copytree(e, kshare / e.name, symlinks=True) if e.is_dir() else shutil.copy2(e, kshare / e.name))

    (kbin / "hypnomix-engine").write_text(LAUNCHER)
    (kbin / "hypnomix-engine").chmod(0o755)
    if "@executable_path/../lib" not in rpaths(klib / "hypnomix-engine"):
        run("install_name_tool", "-add_rpath", "@executable_path/../lib", str(klib / "hypnomix-engine"))
    sign_kit(kit)
    problems += check_kit(kit, quiet=True)
    size = sum(p.stat().st_size for p in kit.rglob("*") if p.is_file() and not p.is_symlink())
    print(f"engine kit {kit}: {len(machos(kit))} Mach-O files, {size / 1e6:.0f} MB")
    for p in problems:
        print("kit problem:", p)
    return 1 if problems else 0


def check_kit(kit, quiet=False, expect_arch=None, max_minos=None):
    """every load command and rpath of every Mach-O file stays inside the kit or the system"""
    klib, problems = kit / "lib", []
    max_minos_tuple = tuple(int(x) for x in max_minos.split(".")[:2]) if max_minos else None
    for f in machos(kit):
        oid = own_id(f)
        for d in deps(f):
            if d == oid:
                continue
            t = resolve_ref(d, f, klib)
            if t is None:
                continue
            if not str(t).startswith(str(klib)) or not t.exists():
                problems.append(f"{f.relative_to(kit)} loads {d}")
        for rp in rpaths(f):
            if not rp.startswith("@"):
                problems.append(f"{f.relative_to(kit)} has LC_RPATH {rp}")
        if expect_arch:
            archs = run("lipo", "-archs", str(f)).stdout.strip().split()
            if archs != [expect_arch]:
                problems.append(f"{f.relative_to(kit)} has archs {archs}, expected [{expect_arch}]")
        if max_minos_tuple:
            m = macho_minos(f)
            if m is None:
                problems.append(f"{f.relative_to(kit)} has unknown minos, expected <= {max_minos}")
            elif m > max_minos_tuple:
                problems.append(f"{f.relative_to(kit)} has minos {m[0]}.{m[1]}, expected <= {max_minos}")
        if run("codesign", "--verify", str(f)).returncode != 0:
            problems.append(f"{f.relative_to(kit)} is not validly signed")
    if not quiet:
        print("\n".join(problems) or f"{kit}: self-contained ({len(machos(kit))} Mach-O files)")
    return problems


def main():
    args = sys.argv[1:]

    def opt(name):
        if name in args:
            i = args.index(name)
            v = Path(args[i + 1]).resolve()
            del args[i:i + 2]
            return v
        return None

    def opt_str(name):
        if name in args:
            i = args.index(name)
            v = args[i + 1]
            del args[i:i + 2]
            return v
        return None

    kit, check_only = opt("--engine-kit"), opt("--check-kit")
    expect_arch = opt_str("--arch")
    max_minos = opt_str("--max-minos")
    if check_only:
        return 1 if check_kit(check_only, expect_arch=expect_arch, max_minos=max_minos) else 0
    check = "--check" in args
    args = [a for a in args if a != "--check"]
    if not args:
        print(__doc__)
        return 2
    app = Path(args[0]).resolve()
    rc = fix_app(app, check)
    if rc == 0 and kit and not check:
        rc = make_kit(app, kit)
    return rc


if __name__ == "__main__":
    sys.exit(main())
