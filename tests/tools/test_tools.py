import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools" / "fennec_tools.py"


def run_tool(*args):
    return subprocess.run(
        [sys.executable, str(TOOL), *args],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        encoding="utf-8",
        errors="replace",
        check=False,
    )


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


if __name__ == "__main__":
    unittest.main()
