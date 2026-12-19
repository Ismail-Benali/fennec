func add(i32 a, i32 b) -> i32 |> return a + b <|
func mul(i32 a, i32 b) -> i32 |> return a * b <|
func apply(fn(i32, i32) -> i32 f, i32 a, i32 b) -> i32 |> return f(a, b) <|
func pick(i32 which) -> fn(i32, i32) -> i32 |>
    if which == 0 |> return add <|
    return mul
<|
func main() |>
    let op: fn(i32, i32) -> i32 = add
    print("%d\n", op(2, 3))
    op = mul
    print("%d\n", op(2, 3))
    print("%d\n", apply(add, 4, 5))
    let p: fn(i32, i32) -> i32 = pick(1)
    print("%d\n", p(6, 7))
<|

