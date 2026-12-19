func get(int n) -> Result<int, string> |>
    if n < 0 |> return Err("neg"); <|
    return Ok(n)
<|

func main() -> int |>
    if let Ok(v) = get(5) |> print("ok %d\n", v) <| else |> print("err\n") <|
    if let Ok(v) = get(-1) |> print("ok %d\n", v) <| else |> print("err\n") <|
    if let Err(e) = get(-1) |> print("e=%s\n", e) <|
<|
