func main() |>
    let x: i32 = 1
    let p: ptr<i32> = &x
    let v: i32 = atomic_load(p)
    print("%d", v)
<|
