// Classic FizzBuzz: shows for..in, else-if chains and modulo.
func main() |>
    for n in 1..16 |>
        if n % 15 == 0 |>
            print("FizzBuzz\n");
        <| else if n % 3 == 0 |>
            print("Fizz\n");
        <| else if n % 5 == 0 |>
            print("Buzz\n");
        <| else |>
            print("%d\n", n);
        <|
    <|
<|
