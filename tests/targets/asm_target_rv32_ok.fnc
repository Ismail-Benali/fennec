func main() |>
    let out: i32 = 0
    unsafe |>
        asm("li %0, 1", "=r", &out)
    <|
<|
