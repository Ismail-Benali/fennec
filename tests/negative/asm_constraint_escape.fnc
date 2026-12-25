func main() |>
    let out: i32 = 0
    let a: i32 = 1
    unsafe |>
        asm("mov %1, %0", "=r", &out, "\075r", a)
    <|
<|
