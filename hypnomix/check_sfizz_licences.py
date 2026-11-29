#!/usr/bin/env python3
"""Check licences in the pinned sfizz source tree (including Faust-derived code).

Usage:
  python3 hypnomix/check_sfizz_licences.py <source_dir> [--allow-exception NAME ...]
  python3 hypnomix/check_sfizz_licences.py --self-test

Exits 0 only if every licence file, licence header, and Faust-derived file found in
<source_dir> resolves to an allow-listed permissive licence (or an explicitly
approved exception). Exits 1 and reports the file and detected licence otherwise.
"""
import argparse
import os
import re
import sys
import tempfile
from pathlib import Path

PERMISSIVE_ALLOWLIST = {
    "MIT",
    "BSD-2-Clause",
    "BSD-3-Clause",
    "ISC",
    "Zlib",
    "BSL-1.0",
    "Apache-2.0",
    "CC0-1.0",
    "Unlicense",
    "Public-Domain",
}

# Owner-approved named exceptions (2026-11-28):
# Maps relative path or directory prefix to (allowed_licences, reason).
NAMED_EXCEPTIONS: dict[str, tuple[set[str], str]] = {
    "library/src/sfizz/dsp/filters/rbj_filters.dsp": (
        {"LGPL-2.1"},
        "LGPL-2.1 + GRAME FAUST special exception (owner-approved 2026-11-28)",
    ),
    "library/src/external/hiir": (
        {"WTFPL"},
        "WTFPL v2 on hiir (owner-approved 2026-11-28)",
    ),
    "library/external/st_audiofile/thirdparty/wavpack/xmms": (
        {"GPL-2.0", "GPL", "LGPL"},
        "Unused wavpack xmms/ folder (owner-approved 2026-11-28)",
    ),
}

LICENCE_FILENAMES = re.compile(
    r"^(license|licence|copying|notice|copyright)(\.[a-z0-9]+)?$",
    re.IGNORECASE,
)

SOURCE_EXTS = {
    ".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx",
    ".m", ".mm", ".dsp", ".lib", ".cmake", ".py", ".sh",
}

SKIP_DIRS = {".git", "build", "CMakeFiles"}

# Ordered from most specific / copyleft first so copyleft is never masked by permissive words.
# LGPL must precede GPL so "GNU Lesser General Public License" is not matched as GPL.
LICENCE_PATTERNS = [
    ("AGPL-3.0", re.compile(r"GNU\s+Affero\s+General\s+Public\s+License|AGPL[- ]?3", re.I)),
    ("LGPL-3.0", re.compile(r"GNU\s+Lesser\s+General\s+Public\s+License.*version\s+3|LGPL[- ]?3", re.I | re.S)),
    ("LGPL-2.1", re.compile(r"GNU\s+Lesser\s+General\s+Public\s+License.*version\s+2\.1|LGPL[- ]?2\.1", re.I | re.S)),
    ("LGPL", re.compile(r"GNU\s+Lesser\s+General\s+Public\s+License|GNU\s+Library\s+General\s+Public\s+License", re.I)),
    ("GPL-3.0", re.compile(r"GNU\s+General\s+Public\s+License.*version\s+3|GPL[- ]?3(\.0)?", re.I | re.S)),
    ("GPL-2.0", re.compile(r"GNU\s+General\s+Public\s+License.*version\s+2|GPL[- ]?2(\.0)?", re.I | re.S)),
    ("GPL", re.compile(r"GNU\s+General\s+Public\s+License|General\s+Public\s+License", re.I)),
    ("MPL-2.0", re.compile(r"Mozilla\s+Public\s+License", re.I)),
    ("WTFPL", re.compile(r"DO\s+WHAT\s+THE\s+FUCK\s+YOU\s+WANT\s+TO\s+PUBLIC\s+LICENSE|\bWTFPL\b", re.I)),
    ("BSL-1.0", re.compile(r"Boost\s+Software\s+License|BSL-1\.0", re.I)),
    ("Apache-2.0", re.compile(r"Apache\s+License,?\s+Version\s+2\.0|Apache-2\.0", re.I)),
    ("MIT", re.compile(r"Permission\s+is\s+hereby\s+granted,\s+free\s+of\s+charge|MIT\s+License", re.I)),
    ("BSD-3-Clause", re.compile(r"Neither\s+the\s+name\s+of.*nor\s+the\s+names\s+of\s+its\s+contributors|BSD-3-Clause|BSD\s*\(3-clause\)", re.I | re.S)),
    ("BSD-2-Clause", re.compile(r"Redistribution\s+and\s+use\s+in\s+source\s+and\s+binary\s+forms|BSD-2-Clause", re.I)),
    ("ISC", re.compile(r"Permission\s+to\s+use,\s+copy,\s+modify,\s+and(/or)?\s+distribute\s+this\s+software|ISC\s+License", re.I)),
    ("Zlib", re.compile(r"zlib/libpng\s+License|provided\s+'as-is',\s+without\s+any\s+express", re.I)),
    ("CC0-1.0", re.compile(r"CC0\s+1\.0|Creative\s+Commons\s+Zero", re.I)),
    ("Unlicense", re.compile(r"This\s+is\s+free\s+and\s+unencumbered\s+software\s+released\s+into\s+the\s+public\s+domain", re.I)),
    ("Public-Domain", re.compile(r"dedicated\s+to\s+the\s+public\s+domain|public\s+domain", re.I)),
]

SPDX_RE = re.compile(r"SPDX-License-Identifier:\s*([A-Za-z0-9.+-]+(?:\s+(?:OR|AND)\s+[A-Za-z0-9.+-]+)*)")
FAUST_RE = re.compile(r"(generated\s+with\s+faust|faust\s+architecture|//\s*faust|import\(\"stdfaust\.lib\"\))", re.I)
HAS_LICENCE_HINT_RE = re.compile(r"(SPDX-License-Identifier|License|Licence|Copyright|GNU|Redistribution|Permission\s+is\s+hereby)", re.I)

ALLOWLIST_LOWER = {k.lower(): k for k in PERMISSIVE_ALLOWLIST}


def detect_licence(text: str) -> str:
    m = SPDX_RE.search(text)
    if m:
        expr = m.group(1).strip()
        if " OR " in expr:
            parts = [p.strip() for p in expr.split(" OR ")]
            for p in parts:
                if p.lower() in ALLOWLIST_LOWER:
                    return ALLOWLIST_LOWER[p.lower()]
        if expr.lower() in ALLOWLIST_LOWER:
            return ALLOWLIST_LOWER[expr.lower()]
        return expr
    for name, pat in LICENCE_PATTERNS:
        if pat.search(text):
            return name
    return "UNKNOWN"


def read_head(path: Path, max_bytes: int = 8192) -> str:
    try:
        with path.open("rb") as f:
            data = f.read(max_bytes)
        return data.decode("utf-8", errors="replace")
    except OSError:
        return ""


def _is_excluded(rel: str, exclude_dirs: list[str]) -> bool:
    for ex in exclude_dirs:
        ex_clean = ex.strip("/")
        if rel == ex_clean or rel.startswith(ex_clean + "/"):
            return True
    return False


def _is_named_exception(rel: str, lic: str) -> bool:
    for prefix, (lics, _reason) in NAMED_EXCEPTIONS.items():
        if (rel == prefix or rel.startswith(prefix + "/")) and lic in lics:
            return True
    return False


def _nearest_dir_licence(rel_dir: str, dir_licences: dict[str, str]) -> str:
    cur = Path(rel_dir)
    while True:
        key = "." if str(cur) == "." else str(cur)
        if key in dir_licences:
            return dir_licences[key]
        if cur == cur.parent:
            return "UNKNOWN"
        cur = cur.parent


def scan_tree(
    root: Path,
    allow_exceptions: set[str],
    exclude_dirs: list[str] | None = None,
) -> tuple[list[tuple[str, str, str]], list[tuple[str, str, str]]]:
    """Return (allowed_findings, blocked_findings) where each item is (relpath, kind, licence)."""
    allowed = PERMISSIVE_ALLOWLIST | allow_exceptions
    excludes = exclude_dirs or []
    ok_list: list[tuple[str, str, str]] = []
    bad_list: list[tuple[str, str, str]] = []
    dir_licences: dict[str, str] = {}

    # Pass 1: record licence files per directory so source files without inline text inherit their subtree licence.
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = sorted(
            d for d in dirnames
            if d not in SKIP_DIRS and not _is_excluded(str((Path(dirpath) / d).relative_to(root)), excludes)
        )
        for fname in sorted(filenames):
            if not LICENCE_FILENAMES.match(fname):
                continue
            fpath = Path(dirpath) / fname
            rel = str(fpath.relative_to(root))
            if _is_excluded(rel, excludes):
                continue
            text = read_head(fpath, 32768)
            lic = detect_licence(text) if text.strip() else "UNREADABLE"
            rel_dir = str(Path(dirpath).relative_to(root))
            dir_licences.setdefault(rel_dir, lic)

    # Pass 2: classify all licence files, Faust files, and source headers.
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = sorted(
            d for d in dirnames
            if d not in SKIP_DIRS and not _is_excluded(str((Path(dirpath) / d).relative_to(root)), excludes)
        )
        rel_dir = str(Path(dirpath).relative_to(root))
        for fname in sorted(filenames):
            fpath = Path(dirpath) / fname
            rel = str(fpath.relative_to(root))
            if _is_excluded(rel, excludes):
                continue
            is_lic_file = bool(LICENCE_FILENAMES.match(fname))
            is_source = fpath.suffix.lower() in SOURCE_EXTS

            if not (is_lic_file or is_source):
                continue

            text = read_head(fpath, 32768 if is_lic_file else 4096)
            if not text.strip():
                if is_lic_file:
                    bad_list.append((rel, "licence-file", "UNREADABLE"))
                continue

            is_faust = fpath.suffix.lower() == ".dsp" or bool(FAUST_RE.search(text))

            if is_lic_file:
                lic = detect_licence(text)
                entry = (rel, "licence-file", lic)
                (ok_list if (lic in allowed or _is_named_exception(rel, lic)) else bad_list).append(entry)
            elif is_faust:
                lic = detect_licence(text)
                if lic == "UNKNOWN":
                    lic = _nearest_dir_licence(rel_dir, dir_licences)
                entry = (rel, "faust-derived", lic)
                (ok_list if (lic in allowed or _is_named_exception(rel, lic)) else bad_list).append(entry)
            elif HAS_LICENCE_HINT_RE.search(text):
                lic = detect_licence(text)
                if lic != "UNKNOWN":
                    entry = (rel, "header", lic)
                    (ok_list if (lic in allowed or _is_named_exception(rel, lic)) else bad_list).append(entry)
                elif re.search(r"\b(licen[cs]e|gpl|lgpl)\b", text, re.I):
                    inherited = _nearest_dir_licence(rel_dir, dir_licences)
                    if inherited in allowed or _is_named_exception(rel, inherited):
                        ok_list.append((rel, "header-inherited", inherited))
                    else:
                        bad_list.append((rel, "header", "UNKNOWN"))

    return ok_list, bad_list


def run_self_test() -> int:
    with tempfile.TemporaryDirectory(prefix="sfizz_lic_test_") as td:
        root = Path(td)
        # Case 1: MIT only -> must pass
        mit_dir = root / "mit_only"
        mit_dir.mkdir()
        (mit_dir / "LICENSE").write_text(
            "MIT License\n\nPermission is hereby granted, free of charge, to any person...\n",
            encoding="utf-8",
        )
        (mit_dir / "dsp.cpp").write_text(
            "// SPDX-License-Identifier: MIT\nint f() { return 0; }\n",
            encoding="utf-8",
        )
        ok1, bad1 = scan_tree(mit_dir, set())
        if bad1 or len(ok1) != 2:
            print(f"SELF-TEST FAIL (MIT case): ok={ok1} bad={bad1}", file=sys.stderr)
            return 1

        # Case 2: MIT + GPL -> must stop and report GPL file
        gpl_dir = root / "with_gpl"
        gpl_dir.mkdir()
        (gpl_dir / "LICENSE").write_text("MIT License\nPermission is hereby granted, free of charge\n", encoding="utf-8")
        (gpl_dir / "copyleft.cpp").write_text(
            "// This file is licensed under the GNU General Public License version 3\nint g() { return 1; }\n",
            encoding="utf-8",
        )
        ok2, bad2 = scan_tree(gpl_dir, set())
        if not bad2 or bad2[0][0] != "copyleft.cpp" or not bad2[0][2].startswith("GPL"):
            print(f"SELF-TEST FAIL (GPL case): ok={ok2} bad={bad2}", file=sys.stderr)
            return 1

    print("SELF-TEST PASS: MIT-only passed (2 items); GPL file blocked (copyleft.cpp: GPL-3.0)")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Check licences in pinned sfizz source.")
    ap.add_argument("source_dir", nargs="?", help="Path to pinned sfizz source tree")
    ap.add_argument("--allow-exception", action="append", default=[],
                    help="Owner-approved non-permissive licence exception (e.g. LGPL-2.1, WTFPL)")
    ap.add_argument("--exclude-dir", action="append", default=[],
                    help="Relative directory prefix to exclude (e.g. unused wavpack/xmms)")
    ap.add_argument("--self-test", action="store_true", help="Run built-in MIT/GPL self-test")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    if not args.source_dir:
        ap.error("source_dir is required unless --self-test is given")

    root = Path(args.source_dir)
    if not root.is_dir():
        print(f"ERROR: source directory not found: {root}", file=sys.stderr)
        return 1

    ok_list, bad_list = scan_tree(root, set(args.allow_exception), args.exclude_dir)
    print(f"Scanned {root}: {len(ok_list)} allowed, {len(bad_list)} blocked")
    for rel, kind, lic in ok_list:
        print(f"  OK    [{kind}] {rel}: {lic}")
    for rel, kind, lic in bad_list:
        print(f"  BLOCK [{kind}] {rel}: {lic}", file=sys.stderr)

    if bad_list:
        print(
            f"STOP: {len(bad_list)} file(s) have non-permissive or unreadable licences. "
            "Do not continue build without owner review.",
            file=sys.stderr,
        )
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
