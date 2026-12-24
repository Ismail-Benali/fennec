#!/usr/bin/env python3
"""Small, dependency-free developer tools for Fennec source trees.

Commands:
  lint      Check source and documentation files for basic hygiene problems.
  stats     Print a compact source inventory (optionally as JSON).
  ffi-gate  Run `fennec ffi --strict` over source files for review/CI.
  c-quality Generate kernel C libraries twice, compare bytes, validate `#line`
            mappings and compile with strict warnings and sanitizers.

The script uses only the Python standard library and works on Windows, Linux,
and macOS.
"""

import argparse
import contextlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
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


STRICT_CC_FLAGS = [
    "-std=c11",
    "-O2",
    "-ffreestanding",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-Wshadow",
    "-Wconversion",
    "-Wsign-conversion",
    "-Wstrict-prototypes",
    "-Wmissing-prototypes",
]
SANITIZER_CC_FLAGS = [
    "-std=c11",
    "-O1",
    "-g",
    "-ffreestanding",
    "-fsanitize=address,undefined",
    "-fno-omit-frame-pointer",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-Wshadow",
    "-Wconversion",
    "-Wsign-conversion",
    "-Wstrict-prototypes",
    "-Wmissing-prototypes",
]
LINE_RE = re.compile(r'^#line\s+(\d+)\s+"((?:[^"\\]|\\.)*)"\s*$')


def decode_line_path(text):
    return text.replace('\\"', '"').replace('\\\\', '\\')


def validate_line_directives(text, source_path):
    findings = []
    directives = 0
    for number, raw in enumerate(text.splitlines(), 1):
        match = LINE_RE.match(raw.strip())
        if not match:
            continue
        directives += 1
        target_line = int(match.group(1))
        target_name = decode_line_path(match.group(2))
        target = Path(target_name)
        if target_line < 1:
            findings.append(f"generated line {number}: invalid #line target {target_line}")
            continue
        if not target.is_absolute():
            candidates = [Path.cwd() / target, source_path.parent / target]
            target = next((candidate for candidate in candidates if candidate.exists()), target)
        try:
            if not target.exists():
                findings.append(f"generated line {number}: #line file not found: {target_name}")
                continue
            line_count = len(target.read_bytes().decode("utf-8").splitlines())
        except (OSError, UnicodeDecodeError) as exc:
            findings.append(f"generated line {number}: cannot inspect {target_name}: {exc}")
            continue
        if target_line > line_count:
            findings.append(
                f"generated line {number}: #line {target_line} exceeds {target_name} ({line_count} lines)"
            )
    if directives == 0:
        findings.append("generated C has no #line directives")
    return directives, findings


def compile_generated(cc, work_dir, stem, sanitize):
    cfile = work_dir / (stem + ".c")
    hdr_probe = work_dir / (stem + "_header_probe.c")
    hdr_probe.write_text(f'#include "{stem}.h"\n', encoding="ascii")
    steps = [
        ("generated C", STRICT_CC_FLAGS + ["-c", str(cfile), "-o", str(work_dir / (stem + ".o"))]),
        (
            "generated header",
            STRICT_CC_FLAGS
            + ["-I", str(work_dir), "-c", str(hdr_probe), "-o", str(work_dir / (stem + "_header.o"))],
        ),
    ]
    if sanitize:
        steps.append(
            (
                "sanitized C",
                SANITIZER_CC_FLAGS
                + ["-c", str(cfile), "-o", str(work_dir / (stem + "_sanitize.o"))],
            )
        )
    for label, args in steps:
        proc = subprocess.run(
            [cc, *args],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            errors="replace",
            check=False,
        )
        if proc.returncode != 0:
            output = ((proc.stdout or "") + (proc.stderr or "")).strip()
            return f"{label} strict compile failed: {output}"
    return None


def check_one_quality(fennec, cc, source, keep_dir=None, sanitize=True):
    errors = []
    temp = tempfile.TemporaryDirectory(prefix="fennec-quality-") if keep_dir is None else None
    with temp if temp is not None else contextlib.nullcontext() as tmp:
        base = Path(tmp) if keep_dir is None else Path(keep_dir)
        base.mkdir(parents=True, exist_ok=True)
        first = base / "first"
        second = base / "second"
        first.mkdir(exist_ok=True)
        second.mkdir(exist_ok=True)
        stem = source.stem
        for outdir in (first, second):
            lib = outdir / (stem + ".a")
            proc = subprocess.run(
                [fennec, "lib", str(source), "-o", str(lib), "--kernel"],
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                encoding="utf-8",
                errors="replace",
                check=False,
            )
            if proc.returncode != 0:
                output = ((proc.stdout or "") + (proc.stderr or "")).strip()
                return None, [f"fennec lib failed: {output}"]
        for suffix in (".c", ".h"):
            a = (first / (stem + suffix)).read_bytes()
            b = (second / (stem + suffix)).read_bytes()
            if a != b:
                errors.append(f"non-deterministic generated {stem}{suffix}")
        ctext = (first / (stem + ".c")).read_text(encoding="utf-8")
        directives, findings = validate_line_directives(ctext, source)
        errors.extend(findings)
        compile_error = compile_generated(cc, first, stem, sanitize)
        if compile_error:
            errors.append(compile_error)
    return directives, errors


def cmd_c_quality(args):
    fennec = find_fennec(args.fennec)
    if not fennec or not (Path(fennec).exists() or shutil.which(fennec)):
        print("c-quality: fennec executable not found; use --fennec or build it", file=sys.stderr)
        return 2
    cc = args.cc or os.environ.get("FENNEC_HOST_CC") or "gcc"
    if not (Path(cc).exists() or shutil.which(cc)):
        print(f"c-quality: C compiler not found: {cc}", file=sys.stderr)
        return 2
    files = list(iter_files(args.paths, SOURCE_SUFFIXES))
    if not files:
        print("c-quality: no .fnc or .fncx files found", file=sys.stderr)
        return 1
    failed = 0
    for path in files:
        keep = Path(args.keep) / path.stem if args.keep else None
        directives, errors = check_one_quality(
            fennec, cc, path, keep_dir=keep, sanitize=not args.no_sanitize
        )
        if errors:
            failed += 1
            print(f"FAIL {path}")
            for item in errors:
                for line in item.splitlines():
                    print(f"  {line}")
        else:
            print(f"ok   {path} (deterministic, strict, header, sanitize={not args.no_sanitize}, #line={directives})")
    print(f"c-quality: {len(files)} file(s), {failed} failed")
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

    quality = sub.add_parser("c-quality", help="verify generated kernel C is deterministic, strict and sanitized")
    quality.add_argument("paths", nargs="+", help="Fennec source files or directories")
    quality.add_argument("--fennec", help="path to the fennec executable")
    quality.add_argument("--cc", help="C compiler (default: FENNEC_HOST_CC or gcc)")
    quality.add_argument("--keep", help="keep generated artifacts under this directory")
    quality.add_argument("--no-sanitize", action="store_true", help="skip ASan/UBSan compile check")
    quality.set_defaults(func=cmd_c_quality)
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
