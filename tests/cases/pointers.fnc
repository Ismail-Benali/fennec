func inc(ptr<i32> p) |>
    unsafe |>
        *p = *p + 1
    <|
<|

func is_null(ptr<i32> p) -> bool |>
    return p == null
<|

func main() |>
    let nums: array<i32, 3> = [10, 20, 30]
    unsafe |>
        let p: ptr<i32> = &nums[0]
        inc(p)
        print("%d %d\n", *p, p[1])
        let q: ptr<i32> = p + 1
        print("%d\n", *q)
    <|
    print("%d\n", nums[0])
    let np: ptr<i32> = null
    if is_null(np) |> print("null\n") <|
    let flag: volatile u32 = 5
    unsafe |>
        let vp: ptr<volatile u32> = &flag
        *vp = flag + 4
        print("%d\n", *vp)
    <|
<|
