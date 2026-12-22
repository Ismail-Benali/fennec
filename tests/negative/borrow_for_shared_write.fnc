func main() |>
    let x: int = 1
    let r: ref<int> = &x
    for i in 0..3 |>
        x = x + 1
    <|
<|
