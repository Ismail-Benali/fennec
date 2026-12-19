func main() |>
    let small: u8 = 200 as u8
    let big: i32 = small as i32
    print("%d %d\n", small, big)
    let f: f64 = 3.9
    print("%d\n", f as i32)
    let x: i32 = 1
    let a: u64 = 0
    unsafe |>
        let p: ptr<i32> = &x
        a = p as u64
        let q: ptr<i32> = a as ptr<i32>
        *q = 7
    <|
    print("%d\n", x)
<|
