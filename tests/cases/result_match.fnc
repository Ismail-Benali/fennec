func parse(int n) -> Result<int, string> |>
    if n < 0 |> return Err("negative"); <|
    return Ok(n * 2)
<|

func show(int n) -> void |>
    match parse(n) |>
        Ok(v) => |> print("ok %d\n", v) <|
        Err(e) => |> print("err %s\n", e) <|
    <|
<|

func main() -> int |>
    show(21)
    show(-1)

    let r: Result<int, string> = parse(5)
    match r |>
        Ok(v) => print("v=%d\n", v)
        _ => print("bad\n")
    <|
<|
