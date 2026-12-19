func classify(int n) -> string |>
    match n |>
        0 => |> return "zero" <|
        _ if n < 0 => |> return "neg" <|
        _ if n < 10 => |> return "small" <|
        _ => |> return "big" <|
    <|
    return "?"
<|

func main() -> int |>
    print("%s %s %s %s\n", classify(-5), classify(0), classify(5), classify(50))
<|
