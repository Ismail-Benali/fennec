func grade(int n) -> string |>
    match n |>
        0..60 => return "F"
        60..=69 => return "D"
        70..=79 => return "C"
        80..=89 => return "B"
        90..=100 => return "A"
        _ => return "bad"
    <|
<|

func main() -> int |>
    for i in 0..101 |>
        if i == 0 || i == 59 || i == 60 || i == 69 || i == 70 || i == 79 || i == 89 || i == 90 || i == 100 |>
            print("%d=%s ", i, grade(i))
        <|
    <|
    print("\n")
    let x: int = 3
    match x |>
        0..10 if x % 2 == 1 => print("guarded hit\n")
        0..10 => print("plain hit\n")
        _ => print("miss\n")
    <|
<|

