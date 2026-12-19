func f() -> Result<int, string> |>
    return Ok(1)
<|

func main() -> int |>
    match f() |>
        1 => print("one\n")
        _ => print("other\n")
    <|
<|
