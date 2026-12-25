func main() |>
    let x: i32 = 0
    unsafe |>
        let r: i32 = asm("nop", "=r", &x, "r ", 1)
        print("%d\n", r)
    <|
<|
