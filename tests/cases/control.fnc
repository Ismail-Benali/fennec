func main() |>
    let total = 0;
    for i in 0..5 |>
        if i % 2 == 0 |>
            total = total + i;
        <|
    <|
    print("%d\n", total);
<|
