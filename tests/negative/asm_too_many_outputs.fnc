func main() |>
    let x: i32 = 0
    let y: i32 = 0
    let z: i32 = 0
    unsafe |>
        let r: i32 = asm("nop", "=r", &x, "=r", &y, "=r", &z)
        print("%d\n", r)
    <|
<|
