func main() |>
    let x: i32 = 0
    unsafe |>
        let r: i32 = asm("nop", "=r", &x, "r", 1, "r", 2, "r", 3, "r", 4, "r", 5)
        print("%d\n", r)
    <|
<|
