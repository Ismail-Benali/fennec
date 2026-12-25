func main() |>
    let out: i32 = 0
    unsafe |>
        asm("nop \0459", "=r", &out)
    <|
<|
