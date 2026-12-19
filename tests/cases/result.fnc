func checked_div(int a, int b) -> Result<int, string> |>
    if b == 0 |>
        return Err("division by zero")
    <|
    return Ok(a / b)
<|

func compute(int a, int b) -> Result<int, string> |>
    let q: int = checked_div(a, b)?
    return Ok(q * 2)
<|

func show(Result<int, string> r) -> void |>
    if r.ok |>
        print("ok=%d\n", r.val)
    <| else |>
        print("err=%s\n", r.err)
    <|
<|

func main() -> int |>
    show(checked_div(10, 2))
    show(checked_div(10, 0))
    show(compute(9, 3))
    show(compute(9, 0))
<|
