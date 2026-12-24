func pair(i32 v) -> i32 |>
    let a: i32 = 0
    let b: i32 = 0
    unsafe |>
        let r: i32 = asm("mov %2, %0; mov %2, %1; add $1, %1", "=&r", &a, "=&r", &b, "r", v, "cc")
        print("a=%d b=%d r=%d\n", a, b, r)
    <|
    return b
<|

func main() |>
    let x: i32 = pair(41)
    print("out=%d\n", x)
<|
