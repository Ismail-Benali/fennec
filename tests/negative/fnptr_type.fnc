func add(i32 a) -> i32 |> return a <|
func main() |>
    let f: fn(i32, i32) -> i32 = add
    print("%d\n", f(1, 2))
<|
