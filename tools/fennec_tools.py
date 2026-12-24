#!/usr/bin/env python3
"""Small, dependency-free developer tools for Fennec source trees.

Commands:
  lint      Check source and documentation files for basic hygiene problems.
  stats     Print a compact source inventory (optionally as JSON).
  ffi-gate  Run `fennec ffi --strict` over source files for review/CI.

The script uses only the Python standard library and works on Windows, Linux,
and macOS.
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

SOURCE_SUFFIXES = {".fnc", ".fncx"}
TEXT_SUFFIXES = SOURCE_SUFFIXES | {
    ".c",
    ".h",
    ".md",
    ".toml",
    ".yml",
    ".yaml",
    ".json",
    ".jsonc",
    ".ps1",
    ".bat",
    ".sh",
    ".py",
    ".ld",
    ".S",
}


def iter_files(paths, suffixes):
    for raw in paths:
        path = Path(raw)
        if path.is_file():
            yield path
            continue
        if not path.exists():
            raise FileNotFoundError(str(path))
        for root, dirs, files in os.walk(path):
            dirs[:] = sorted(
                d for d in dirs if d not in {".git", "build", "__pycache__", ".venv"}
            )
            for name in sorted(files):
                candidate = Path(root) / name
                if candidate.suffix.lower() in suffixes:
                    yield candidate


def read_text(path):
    return path.read_bytes().decode("utf-8")


def cmd_lint(args):
    paths = args.paths or ["."]
    max_line = args.max_line
    problems = []
    checked = 0
    for path in iter_files(paths, TEXT_SUFFIXES):
        checked += 1
        try:
            text = read_text(path)
        except UnicodeDecodeError as exc:
            problems.append(f"{path}: not valid UTF-8 ({exc})")
            continue
        if text and not text.endswith("\n"):
            problems.append(f"{path}:{len(text.splitlines())}: missing final newline")
        for number, line in enumerate(text.splitlines(), 1):
            if line.endswith((" ", "\t")):
                problems.append(f"{path}:{number}: trailing whitespace")
            if "\t" in line:
                problems.append(f"{path}:{number}: tab character")
            if max_line > 0 and len(line) > max_line:
                problems.append(
                    f"{path}:{number}: line length {len(line)} exceeds {max_line}"
                )
            if not args.allow_non_ascii:
                try:
                    line.encode("ascii")
                except UnicodeEncodeError:
                    problems.append(f"{path}:{number}: non-ASCII character")
    for item in problems:
        print(item)
    print(f"lint: {checked} file(s), {len(problems)} problem(s)")
    return 1 if problems else 0


def source_inventory(paths):
    files = []
    totals = {
        "files": 0,
        "lines": 0,
        "functions": 0,
        "structs": 0,
        "enums": 0,
        "externs": 0,
        "unsafe": 0,
    }
    for path in iter_files(paths, SOURCE_SUFFIXES):
        text = read_text(path)
        lines = text.splitlines()
        counts = {
            "lines": len(lines),
            "functions": sum(1 for line in lines if re.match(r"^\s*func\s", line)),
            "structs": sum(1 for line in lines if re.match(r"^\s*struct\s", line)),
            "enums": sum(1 for line in lines if re.match(r"^\s*enum\s", line)),
            "externs": sum(1 for line in lines if re.match(r"^\s*extern\b", line)),
            "unsafe": len(re.findall(r"\bunsafe\b", text)),
        }
        entry = {"path": str(path).replace(os.sep, "/")}
        entry.update(counts)
        files.append(entry)
        totals["files"] += 1
        for key, value in counts.items():
            totals[key] += value
    return {"totals": totals, "files": files}


def cmd_stats(args):
    paths = args.paths or ["."]
    data = source_inventory(paths)
    if args.json:
        print(json.dumps(data, indent=2, sort_keys=True))
        return 0
    total = data["totals"]
    print(
        "files=%(files)d lines=%(lines)d functions=%(functions)d structs=%(structs)d "
        "enums=%(enums)d externs=%(externs)d unsafe=%(unsafe)d" % total
    )
    if args.per_file:
        for item in data["files"]:
            print(
                "%(path)s: %(lines)d lines, %(functions)d funcs, "
                "%(externs)d externs, %(unsafe)d unsafe" % item
            )
    return 0


def find_fennec(explicit=None):
    if explicit:
        return explicit
    env = os.environ.get("FENNEC")
    if env:
        return env
    for name in ("fennec.exe", "fennec"):
        found = shutil.which(name)
        if found:
            return found
    local = Path(__file__).resolve().parent.parent / ("fennec.exe" if os.name == "nt" else "fennec")
    if local.exists():
        return str(local)
    return None


def cmd_ffi_gate(args):
    fennec = find_fennec(args.fennec)
    if not fennec or not (Path(fennec).exists() or shutil.which(fennec)):
        print("ffi-gate: fennec executable not found; use --fennec or build it", file=sys.stderr)
        return 2
    files = list(iter_files(args.paths or ["lib"], SOURCE_SUFFIXES))
    if not files:
        print("ffi-gate: no .fnc or .fncx files found", file=sys.stderr)
        return 1
    failed = 0
    for path in files:
        proc = subprocess.run(
            [fennec, "ffi", str(path), "--strict"],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            errors="replace",
            check=False,
        )
        output = (proc.stdout or "") + (proc.stderr or "")
        for line in output.splitlines():
            if line.strip():
                print(f"{path}: {line.strip()}")
        if proc.returncode != 0:
            failed += 1
    print(f"ffi-gate: {len(files)} file(s), {failed} with strict findings")
    return 1 if failed else 0


def build_parser():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest="command", required=True)

    lint = sub.add_parser("lint", help="check files for whitespace/ASCII/line-length issues")
    lint.add_argument("paths", nargs="*", help="files or directories (default: .)")
    lint.add_argument("--max-line", type=int, default=120, help="maximum line length (0 disables)")
    lint.add_argument("--allow-non-ascii", action="store_true", help="permit non-ASCII text")
    lint.set_defaults(func=cmd_lint)

    stats = sub.add_parser("stats", help="show Fennec source inventory")
    stats.add_argument("paths", nargs="*", help="files or directories (default: .)")
    stats.add_argument("--json", action="store_true", help="emit JSON")
    stats.add_argument("--per-file", action="store_true", help="also list each file")
    stats.set_defaults(func=cmd_stats)

    gate = sub.add_parser("ffi-gate", help="run fennec ffi --strict over source files")
    gate.add_argument("paths", nargs="*", help="files or directories (default: lib)")
    gate.add_argument("--fennec", help="path to the fennec executable")
    gate.set_defaults(func=cmd_ffi_gate)
    return parser


def main(argv=None):
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        return args.func(args)
    except FileNotFoundError as exc:
        print(f"error: path not found: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
