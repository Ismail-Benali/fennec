func get(int n) -> Result<int, string> |>
    if n < 0 |> return Err("neg"); <|
    return Ok(n)
<|

func show(int n) -> void |>
    match get(n) |>
        Ok(v) if v > 10 => |> print("big %d\n", v) <|
        Ok(v) => |> print("ok %d\n", v) <|
        Err(e) => |> print("err %s\n", e) <|
    <|
<|

func main() -> int |>
    show(15)
    show(5)
    show(-1)
<|
