func main() |>
    let x: int = 1
    let r: refmut<int> = &mut x
    match 0 |>
        0 => |>
            print("%d\n", x)
        <|
        _ => |>
            print("other\n")
        <|
    <|
<|
