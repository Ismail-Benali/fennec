import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools" / "fennec_tools.py"
BUILD = ROOT / "tests" / "build"

FAKE_FENNEC = r'''
import os
import sys
from pathlib import Path

args = sys.argv[1:]
if len(args) < 4 or args[0] != "lib" or args[2] != "-o":
    sys.exit(2)
src = Path(args[1])
out = Path(args[3])
stem = src.stem
cpath = out.with_suffix(".c")
hpath = out.with_suffix(".h")
hdr = "int fn_%s(void);\n" % stem
text = "#include <stdint.h>\nint fn_%s(void) { return 0; }\n" % stem
if os.environ.get("FAKE_NONDET") and out.parent.name == "second":
    text += "/* non-deterministic */\n"
    hdr += "/* non-deterministic */\n"
hpath.write_text(hdr, encoding="ascii")
target = str(src.resolve()).replace("\\", "\\\\")
line = 999 if os.environ.get("FAKE_BAD_LINE") else 1
text += '#line %d "%s"\n' % (line, target)
cpath.write_text(text, encoding="ascii")
out.write_bytes(b"!<arch>\n")
sys.exit(0)
'''

FAKE_CC = r'''
import sys
sys.exit(0)
'''


def run_tool(*args, env=None):
    return subprocess.run(
        [sys.executable, str(TOOL), *args],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        encoding="utf-8",
        errors="replace",
        check=False,
        env=env,
    )


def workspace_tempdir():
    BUILD.mkdir(parents=True, exist_ok=True)
    return tempfile.TemporaryDirectory(prefix="tooltest-", dir=str(BUILD))


def make_wrapper(directory, name, source):
    script = directory / (name + "_impl.py")
    script.write_text(source, encoding="ascii")
    if os.name == "nt":
        wrapper = directory / (name + ".cmd")
        wrapper.write_text(
            f'@"{sys.executable}" "{script}" %*\r\n', encoding="ascii"
        )
    else:
        wrapper = directory / name
        wrapper.write_text(
            f'#!/bin/sh\nexec "{sys.executable}" "{script}" "$@"\n',
            encoding="ascii",
        )
        wrapper.chmod(0o755)
    return str(wrapper)


class ToolTests(unittest.TestCase):
    def test_lint_clean_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "clean.fnc"
            path.write_text("func main() {\n    print(\"ok\\n\")\n}\n", encoding="ascii")
            proc = run_tool("lint", str(path))
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            self.assertIn("0 problem(s)", proc.stdout)

    def test_lint_reports_hygiene_problems(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "dirty.fnc"
            path.write_text("func main() { \n\tprint(\"ok\")\n}", encoding="ascii")
            proc = run_tool("lint", str(path), "--max-line", "10")
            self.assertEqual(proc.returncode, 1)
            self.assertIn("trailing whitespace", proc.stdout)
            self.assertIn("tab character", proc.stdout)
            self.assertIn("missing final newline", proc.stdout)
            self.assertIn("exceeds 10", proc.stdout)

    def test_lint_non_ascii_is_optional(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "unicode.md"
            path.write_text("hello \u00e9\n", encoding="utf-8")
            self.assertEqual(run_tool("lint", str(path)).returncode, 1)
            self.assertEqual(
                run_tool("lint", str(path), "--allow-non-ascii").returncode, 0
            )

    def test_stats_counts_source(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "sample.fnc"
            path.write_text(
                "struct Pair |> a: int; b: int <|\n"
                "enum Mode |> One, Two <|\n"
                "extern \"C\" func c_call(int n) -> int\n"
                "func one() -> int {\n"
                "    unsafe { let p: ptr<int> = null }\n"
                "    return 1\n"
                "}\n",
                encoding="ascii",
            )
            proc = run_tool("stats", str(path), "--json")
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            data = json.loads(proc.stdout)
            totals = data["totals"]
            self.assertEqual(totals["files"], 1)
            self.assertEqual(totals["functions"], 1)
            self.assertEqual(totals["structs"], 1)
            self.assertEqual(totals["enums"], 1)
            self.assertEqual(totals["externs"], 1)
            self.assertEqual(totals["unsafe"], 1)

    def test_ffi_gate_missing_compiler(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "sample.fnc"
            path.write_text("func main() {}\n", encoding="ascii")
            proc = run_tool(
                "ffi-gate", str(path), "--fennec", str(Path(tmp) / "missing-fennec")
            )
            self.assertEqual(proc.returncode, 2)
            self.assertIn("not found", proc.stderr)

    def test_c_quality_missing_fennec(self):
        with workspace_tempdir() as tmp:
            path = Path(tmp) / "sample.fnc"
            path.write_text("func f() -> int { return 0 }\n", encoding="ascii")
            proc = run_tool(
                "c-quality",
                str(path),
                "--fennec",
                str(Path(tmp) / "missing-fennec"),
                "--keep",
                str(Path(tmp) / "keep"),
            )
            self.assertEqual(proc.returncode, 2)
            self.assertIn("fennec executable not found", proc.stderr)

    def test_c_quality_deterministic_strict_success(self):
        with workspace_tempdir() as tmp:
            base = Path(tmp)
            fennec = make_wrapper(base, "fake-fennec", FAKE_FENNEC)
            cc = make_wrapper(base, "fake-cc", FAKE_CC)
            source = base / "sample.fnc"
            source.write_text("func f() -> int { return 0 }\n", encoding="ascii")
            keep = base / "keep"
            proc = run_tool(
                "c-quality",
                str(source),
                "--fennec",
                fennec,
                "--cc",
                cc,
                "--keep",
                str(keep),
            )
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            self.assertIn("deterministic, strict, header, sanitize=True, #line=1", proc.stdout)
            self.assertIn("c-quality: 1 file(s), 0 failed", proc.stdout)
            self.assertTrue((keep / "sample" / "first" / "sample.c").exists())
            self.assertTrue((keep / "sample" / "second" / "sample.h").exists())

    def test_c_quality_detects_nondeterminism(self):
        with workspace_tempdir() as tmp:
            base = Path(tmp)
            fennec = make_wrapper(base, "fake-fennec", FAKE_FENNEC)
            cc = make_wrapper(base, "fake-cc", FAKE_CC)
            source = base / "sample.fnc"
            source.write_text("func f() -> int { return 0 }\n", encoding="ascii")
            env = os.environ.copy()
            env["FAKE_NONDET"] = "1"
            proc = run_tool(
                "c-quality",
                str(source),
                "--fennec",
                fennec,
                "--cc",
                cc,
                "--keep",
                str(base / "keep"),
                env=env,
            )
            self.assertEqual(proc.returncode, 1, proc.stdout + proc.stderr)
            self.assertIn("non-deterministic generated sample.c", proc.stdout)
            self.assertIn("non-deterministic generated sample.h", proc.stdout)

    def test_c_quality_detects_bad_line_mapping(self):
        with workspace_tempdir() as tmp:
            base = Path(tmp)
            fennec = make_wrapper(base, "fake-fennec", FAKE_FENNEC)
            cc = make_wrapper(base, "fake-cc", FAKE_CC)
            source = base / "sample.fnc"
            source.write_text("func f() -> int { return 0 }\n", encoding="ascii")
            env = os.environ.copy()
            env["FAKE_BAD_LINE"] = "1"
            proc = run_tool(
                "c-quality",
                str(source),
                "--fennec",
                fennec,
                "--cc",
                cc,
                "--keep",
                str(base / "keep"),
                env=env,
            )
            self.assertEqual(proc.returncode, 1, proc.stdout + proc.stderr)
            self.assertIn("#line 999 exceeds", proc.stdout)

    def test_c_quality_can_skip_sanitizer(self):
        with workspace_tempdir() as tmp:
            base = Path(tmp)
            fennec = make_wrapper(base, "fake-fennec", FAKE_FENNEC)
            cc = make_wrapper(base, "fake-cc", FAKE_CC)
            source = base / "sample.fnc"
            source.write_text("func f() -> int { return 0 }\n", encoding="ascii")
            proc = run_tool(
                "c-quality",
                str(source),
                "--fennec",
                fennec,
                "--cc",
                cc,
                "--keep",
                str(base / "keep"),
                "--no-sanitize",
            )
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            self.assertIn("sanitize=False", proc.stdout)


if __name__ == "__main__":
    unittest.main()
