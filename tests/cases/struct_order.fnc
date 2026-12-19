struct B |> v: int <|

struct A |> b: B; arr: array<B, 2> <|

func main() -> int |>
    let a: A = A{ b: B{ v: 7 }, arr: [B{ v: 1 }, B{ v: 2 }] }
    print("%d %d %d\n", a.b.v, a.arr[0].v, a.arr[1].v)
<|
