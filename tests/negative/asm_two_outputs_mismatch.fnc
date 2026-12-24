func main() |>
    let a: i32 = 0
    let b: i64 = 0
    unsafe |>
        let r: i32 = asm("mov %2, %0; mov %2, %1", "=&r", &a, "=&r", &b, "r", 1)
        print("%d\n", r)
    <|
<|
