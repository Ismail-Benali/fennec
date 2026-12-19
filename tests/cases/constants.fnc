const LIMIT: i32 = 3
const GREETING: string = "hi"
const HALF: f64 = 1.0 / 2.0
const FLAG: bool = true

func main() |>
    let total: i32 = 0
    for i in 0..LIMIT |>
        total = total + i
    <|
    print("%d %s %.1f %d\n", total, GREETING, HALF, FLAG)
<|
