func sum4(i32 a, i32 b, i32 c, i32 d) -> i32 |>
    let result: i32 = 0
    unsafe |>
        result = asm("mov %1, %0; add %2, %0; add %3, %0; add %4, %0",
                     "=&r", &result, "r", a, "r", b, "r", c, "r", d, "cc")
    <|
    return result
<|

func constant() -> i32 |>
    let out: i32 = 0
    unsafe |>
        let r: i32 = asm("mov $123, %0", "=r", &out)
        print("const=%d\n", r)
    <|
    return out
<|

func const_clobber() -> i32 |>
    let got: i32 = 0
    unsafe |>
        got = asm("mov $77, %0", "=r", &got, "cc")
    <|
    return got
<|

func add_rw(i32 a, i32 b) -> i32 |>
    let acc: i32 = a
    unsafe |>
        let r: i32 = asm("add %1, %0", "+r", &acc, "r", b, "cc")
        print("rw acc=%d r=%d\n", acc, r)
    <|
    return acc
<|

func two_multi(i32 a, i32 b, i32 c) -> i32 |>
    let x: i32 = 0
    let y: i32 = 0
    unsafe |>
        let r: i32 = asm("mov %2, %0; mov %3, %1; add %2, %1; add %4, %0",
                         "=&r", &x, "=&r", &y, "r", a, "r", b, "r", c, "cc")
        print("two x=%d y=%d r=%d\n", x, y, r)
    <|
    return x + y
<|

func main() |>
    print("sum4=%d\n", sum4(1, 2, 3, 4))
    print("const_out=%d\n", constant())
    print("const_clobber=%d\n", const_clobber())
    print("rw=%d\n", add_rw(10, 5))
    print("two_out=%d\n", two_multi(7, 20, 3))
<|
