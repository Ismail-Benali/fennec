struct P |>
    x: i32
    y: i32
<|

func mk(int v) -> Result<P, string> |>
    if v < 0 |>
        return Err("neg")
    <|
    return Ok(P{ x: v, y: v * 2 })
<|

func arr(int n) -> Result<array<i32, 3>, string> |>
    if n == 0 |>
        return Err("zero")
    <|
    return Ok([n, n + 1, n + 2])
<|

func inner(int n) -> Result<i32, array<i32, 2> > |>
    if n == 0 |>
        return Err([3, 4])
    <|
    return Ok(n)
<|

func outer(int n) -> Result<i32, array<i32, 2> > |>
    let v: i32 = inner(n)?
    return Ok(v + 1)
<|

func main() -> int |>
    match outer(0) |>
        Ok(v) => |> print("unexpected %d\n", v) <|
        Err(e) => |> print("prop %d %d\n", e[0], e[1]) <|
    <|
    if let Ok(q) = outer(9) |>
        print("q=%d\n", q)
    <|
    if let Ok(p) = mk(5) |>
        print("%d %d\n", p.x, p.y)
    <|
    if let Err(e) = mk(-1) |>
        print("%s\n", e)
    <|
    match arr(4) |>
        Ok(v) => |> print("%d %d %d\n", v[0], v[1], v[2]) <|
        Err(e) => |> print("bad %s\n", e) <|
    <|
    if let Ok(a) = arr(7) |>
        print("%d\n", a[0] + a[2])
    <|
<|


