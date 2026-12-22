func get(int n) -> Result<int, string> |>
    if n < 0 |>
        return Err("done")
    <|
    return Ok(n)
<|

func main() |>
    let x: int = 1
    let r: refmut<int> = &mut x
    let i: int = 0
    while let Ok(v) = get(i) |>
        print("%d %d\n", v, x)
        i = i + 1
    <|
<|
