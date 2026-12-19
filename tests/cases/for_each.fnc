struct P |> v: int <|

func main() -> int |>
    let a: array<int, 4> = [10, 20, 30, 40]
    let sum: int = 0
    for x in a |> sum = sum + x <|
    print("sum=%d\n", sum)

    let s: slice<int> = a[1..3]
    for x in s |> print("%d\n", x) <|

    let ps: array<P, 2> = [P{ v: 1 }, P{ v: 2 }]
    for p in ps |> print("p=%d\n", p.v) <|
<|
