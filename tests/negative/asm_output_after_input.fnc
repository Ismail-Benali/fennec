func main() |>
    let x: i32 = 0
    let y: i32 = 0
    unsafe |>
        let r: i32 = asm("nop", "=r", &x, "r", 1, "=r", &y)
        print("%d\n", r)
    <|
<|
