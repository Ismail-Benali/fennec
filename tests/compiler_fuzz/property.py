#!/usr/bin/env python3
"""Generate deterministic safe Fennec programs and compile generated C strictly."""

import argparse
import os
import random
import shutil
import subprocess
import sys
from pathlib import Path


def template_result_fields(r):
    k = r.randint(1, 9)
    b = r.randint(0, 20)
    c = r.randint(1, 15)
    d = r.randint(1, 5)
    vals = [r.randint(0, 50) for _ in range(4)]
    sid = r.randint(1, 100)
    amount = r.randint(0, 30)
    return f"""struct Record {{
    id: int
    amount: int
}}

func transform(int n) -> Result<int, int> {{
    if n < 0 {{
        return Err(-n)
    }}
    return Ok(n * {k} + {b})
}}

func main() -> int {{
    let rec: Record = Record{{ id: {sid}, amount: {amount} }}
    let items: array<int, 4> = [{vals[0]}, {vals[1]}, {vals[2]}, {vals[3]}]
    let sum: int = 0
    for x in items {{
        sum = sum + x + rec.amount
    }}
    let r: Result<int, int> = transform(sum - {c})
    if let Ok(v) = r {{
        print("ok=%d\\n", v + rec.id)
    }} else {{
        print("err=%d\\n", sum)
    }}
    let i: int = 0
    while let Ok(v) = transform(i - {d}) {{
        i = i + 1
        if i >= 3 {{
            break
        }}
        print("loop=%d\\n", v)
    }}
    match sum {{
        0 => print("zero\\n")
        1..=100 => print("small\\n")
        _ => print("large\\n")
    }}
    return rec.id + sum
}}
"""


def template_borrow_match(r):
    k = r.randint(1, 12)
    start = r.randint(1, 40)
    limit = r.randint(25, 80)
    return f"""struct Pair {{
    left: int
    right: int
}}

func bump(refmut<int> slot) {{
    *slot = *slot + {k}
}}

func read(ref<int> slot) -> int {{
    return *slot
}}

func classify(int value) -> string {{
    match value {{
        0 => return "zero"
        1..=20 => return "low"
        21..={limit} => return "mid"
        _ => return "high"
    }}
}}

func main() -> int {{
    let pair: Pair = Pair{{ left: {start}, right: {start + k} }}
    if true {{
        let l: refmut<int> = &mut pair.left
        bump(l)
    }}
    let total: int = read(&pair.left) + read(&pair.right)
    match total {{
        0 => print("zero\\n")
        _ if total < 30 => print("small %d\\n", total)
        _ => print("total=%d\\n", total)
    }}
    print("%s\\n", classify(total))
    let flag: bool = total > {start}
    if flag && pair.left > 0 {{
        print("flag=%d\\n", flag as int)
    }}
    return total
}}
"""


def template_arrays_switch(r):
    n = r.randint(2, 8)
    step = r.randint(1, 4)
    vals = [r.randint(0, 20) for _ in range(n)]
    init = ", ".join(str(v) for v in vals)
    return f"""func main() -> int {{
    let data: array<int, {n}> = [{init}]
    let total: int = 0
    for i in 0..{n} {{
        total = total + data[i] * {step}
    }}
    let choice: int = total % 3
    switch choice {{
        case 0 {{
            print("case0=%d\\n", total)
        }}
        case 1 {{
            print("case1=%d\\n", total + {step})
        }}
        else {{
            print("other=%d\\n", total - {step})
        }}
    }}
    let mask: u32 = (total as u32) << 1
    mask = mask ^ (0x55 as u32)
    print("mask=%u\\n", mask)
    return total
}}
"""


def template_nested_structs(r):
    a = r.randint(1, 15)
    b = r.randint(1, 15)
    c = r.randint(1, 15)
    widths = [r.randint(1, 5) for _ in range(3)]
    return f"""struct Inner {{
    value: int
    weight: int
}}

struct Outer {{
    inner: Inner
    cells: array<Inner, 3>
}}

func fold(int acc, int value, int weight) -> int {{
    return acc + value * weight
}}

func main() -> int {{
    let o: Outer = Outer{{
        inner: Inner{{ value: {a}, weight: {widths[0]} }},
        cells: [
            Inner{{ value: {b}, weight: {widths[1]} }},
            Inner{{ value: {c}, weight: {widths[2]} }},
            Inner{{ value: {a + b}, weight: 1 }}
        ]
    }}
    let acc: int = fold(0, o.inner.value, o.inner.weight)
    for cell in o.cells {{
        acc = fold(acc, cell.value, cell.weight)
    }}
    if acc > 100 {{
        acc = acc - 100
    }} else if acc < 0 {{
        acc = -acc
    }}
    print("acc=%d\\n", acc)
    return acc
}}
"""


def template_destructure_struct_array(r):
    a = r.randint(1, 20)
    b = r.randint(1, 20)
    c = r.randint(1, 20)
    d = r.randint(1, 20)
    return f"""struct Point {{
    x: int
    y: int
}}

struct Bundle {{
    pts: array<Point, 2>
    tag: int
}}

func main() -> int {{
    let base: Point = Point{{ x: {a}, y: {b} }}
    let bundle: Bundle = Bundle{{
        pts: [base, Point{{ x: {c}, y: {d} }}],
        tag: {a + c}
    }}
    let Bundle {{ pts: [first, Point {{ x: px, y: _ }}], tag }} = bundle
    let arr: array<int, 2> = [first.x + px, first.y + tag]
    let [left, right]: array<int, 2> = arr
    let Point {{ x, y: renamed }} = base
    print("%d %d %d %d %d\\n", left, right, x, renamed, tag)
    return left + right + x + renamed + tag
}}
"""


def template_destructure_result(r):
    step = r.randint(1, 9)
    base = r.randint(0, 20)
    start = r.randint(-1, 4)
    return f"""struct Point {{
    x: int
    y: int
}}

func fetch(int i) -> Result<Point, int> {{
    if i < 0 {{
        return Err(-i)
    }}
    if i >= 3 {{
        return Err(100 + i)
    }}
    return Ok(Point{{ x: i * {step} + {base}, y: i + {base} }})
}}

func main() -> int {{
    let checked: Result<Point, int> = fetch({start})
    if let Ok(Point {{ x: ix, y: iy }}) = checked {{
        print("iflet=%d,%d\\n", ix, iy)
    }} else {{
        print("iflet=err\\n")
    }}
    let i: int = 0
    while let Ok(Point {{ x: wx, y: wy }}) = fetch(i) {{
        print("while=%d,%d\\n", wx, wy)
        i = i + 1
        if i >= 3 {{
            break
        }}
    }}
    match checked {{
        Ok(Point {{ x: mx, y: _ }}) => print("match_ok=%d\\n", mx)
        Err(code) => print("match_err=%d\\n", code)
    }}
    return i
}}
"""


def template_destructure_nested_result(r):
    a = r.randint(1, 30)
    b = r.randint(1, 30)
    c = r.randint(1, 30)
    d = r.randint(1, 30)
    return f"""struct Point {{
    x: int
    y: int
}}

struct Line {{
    a: Point
    b: Point
}}

func make() -> Result<Line, int> {{
    if {a} > 100 {{
        return Err({a})
    }}
    return Ok(Line{{
        a: Point{{ x: {a}, y: {b} }},
        b: Point{{ x: {c}, y: {d} }}
    }})
}}

func main() -> int {{
    let r: Result<Line, int> = make()
    let total: int = 0
    if let Ok(Line {{ a: Point {{ x: ax, y: ay }}, b: Point {{ x: bx, y: _ }} }}) = r {{
        total = ax + ay + bx
        print("iflet=%d\\n", total)
    }} else {{
        print("iflet=err\\n")
    }}
    match r {{
        Ok(Line {{ a: Point {{ x: _, y: my }}, b: Point {{ x: mx, y: _ }} }}) => {{
            print("match=%d,%d\\n", mx, my)
        }}
        Err(code) => {{
            print("match_err=%d\\n", code)
        }}
    }}
    return total
}}
"""


TEMPLATES = [
    template_result_fields,
    template_borrow_match,
    template_arrays_switch,
    template_nested_structs,
    template_destructure_struct_array,
    template_destructure_result,
    template_destructure_nested_result,
]


def find_tool(name, explicit):
    if explicit:
        return explicit
    return shutil.which(name)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--fennec", required=True)
    parser.add_argument("--cc", action="append", default=[])
    parser.add_argument("--iterations", type=int, default=48)
    parser.add_argument("--work", default=None)
    args = parser.parse_args()

    repo = Path(__file__).resolve().parents[2]
    work = Path(args.work) if args.work else repo / "tests" / "build" / "compiler_property"
    if work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True)

    compilers = []
    names = args.cc or ["gcc", "clang"]
    for raw in names:
        found = find_tool(raw, raw if (Path(raw).exists() or "/" in raw or "\\" in raw) else None)
        if not found:
            print(f"compiler-property: compiler not found: {raw}")
            if not compilers:
                return 2
            continue
        if found not in compilers:
            compilers.append(found)
    if not compilers:
        return 2

    fennec = args.fennec
    for index in range(args.iterations):
        r = random.Random(0x5EED0000 + index)
        gen = TEMPLATES[index % len(TEMPLATES)]
        source = gen(r)
        if "unsafe" in source or "extern" in source or "asm(" in source:
            print(f"FAIL property_{index:02d}: generator produced unsafe source")
            return 1
        src = work / f"property_{index:02d}.fnc"
        cfile = work / f"property_{index:02d}.c"
        src.write_text(source, encoding="ascii")
        proc = subprocess.run(
            [fennec, str(src), str(cfile)],
            cwd=str(repo),
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            errors="replace",
            check=False,
        )
        if proc.returncode != 0:
            print(f"FAIL property_{index:02d}: fennec rejected safe program")
            print((proc.stdout or "") + (proc.stderr or ""))
            return 1
        for cc in compilers:
            obj = work / f"property_{index:02d}.o"
            cflags = ["-std=c11", "-Wall", "-Wextra", "-Werror"]
            if os.name == "nt":
                cflags += ["-D_CRT_SECURE_NO_WARNINGS", "-Wno-deprecated-declarations"]
            proc = subprocess.run(
                [cc, *cflags, "-c", str(cfile), "-o", str(obj)],
                cwd=str(repo),
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                encoding="utf-8",
                errors="replace",
                check=False,
            )
            if proc.returncode != 0:
                print(f"FAIL property_{index:02d}: strict compile failed with {cc}")
                print((proc.stdout or "") + (proc.stderr or ""))
                return 1
    ccs = ",".join(Path(c).name for c in compilers)
    print(f"compiler property ok programs={args.iterations} compilers={ccs}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
