enum Color |> Red, Green, Blue <|

func name(Color c) -> string |>
    switch c |>
        case Color.Red |> return "red" <|
        case Color.Green |> return "green" <|
        else |> return "other" <|
    <|
<|

func main() |>
    for i in 0..4 |>
        switch i |>
            case 0 |> print("zero\n") <|
            case 1 |> print("one\n") <|
            case 2 |> print("two\n") <|
            else |> print("many\n") <|
        <|
    <|
    print("%s %s %s\n", name(Color.Red), name(Color.Green), name(Color.Blue))
    let x: i32 = -1
    switch x |>
        case -1 |> print("neg\n") <|
    <|
<|
