func pick(i32 a) -> i32 |>
    let out: i32 = 0
    unsafe |>
        let r: i32 = asm("mov %1, %0", "=r", &out, "r", a, "cc, memory")
        print("asm=%d\n", r)
    <|
    return out
<|

func main() |>
    let v: i32 = pick(7)
    print("out=%d\n", v)
<|
