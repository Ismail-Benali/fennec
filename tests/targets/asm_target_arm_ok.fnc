func main() |>
    let out: i32 = 0
    unsafe |>
        asm("movs %0, #1", "=l", &out)
    <|
<|
