func main() |>
    let x: i32 = 0
    unsafe |>
        let r: i32 = asm("nop", "=&", &x, "r", 1)
        print("%d\n", r)
    <|
<|
