func main() |>
    let x: i32 = 0
    unsafe |>
        let r: i32 = asm("mov %1, %0", "r", &x, "r", 1)
        print("%d", r)
    <|
<|
