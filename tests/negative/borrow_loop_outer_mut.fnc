func main() |>
    let x: int = 1
    let r: refmut<int> = &mut x
    let i: int = 0
    while i < 3 |>
        print("%d\n", x)
        i = i + 1
    <|
<|
