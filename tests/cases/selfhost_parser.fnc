import selfhost.parser

func show(string label, ParseStats s) |>
    print("%s err=%d line=%d fn=%d ex=%d st=%d en=%d gl=%d im=%d stmt=%d expr=%d\n",
          label, s.errors, s.first_err_line, s.funcs, s.externs, s.structs,
          s.enums, s.globals, s.imports, s.stmts, s.exprs)
<|

func main() |>
    let good: string = "import lib.vec\nconst N: i32 = 3;\nglobal total: i32 = 0;\nextern \"C\" func host_add(i32 a, i32 b) -> i32;\nstruct Pair |> a: i32; b: i32 <|\nenum Color |> Red, Green <|\nfunc add(Pair p) -> i32 |>\n    let x: i32 = p.a + p.b\n    if x > 0 |> return x <| else |> return 0 <|\n<|\nsection(\".meta\") func isr() |> print(\"x\\n\") <|\nfunc main() -> i32 |>\n    let v: array<i32, 2> = [1, 2]\n    for i in 0..2 |>\n        v[i] = i\n    <|\n    match total |>\n        0..10 => return add(Pair{ a: v[0], b: v[1] })\n        _ => return 0\n    <|\n<|\n"
    show("good", parse_source(good))
    let bad: string = "func main() |> let x: i32 = (1 + 2 <|"
    show("bad", parse_source(bad))
<|
