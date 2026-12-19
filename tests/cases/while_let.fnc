func step(int i) -> Result<int, string> |>
    if i >= 3 |> return Err("done"); <|
    return Ok(i)
<|

func main() -> int |>
    let i: int = 0
    while let Ok(v) = step(i) |>
        print("v=%d\n", v)
        i = i + 1
    <|
    print("end i=%d\n", i)
<|
