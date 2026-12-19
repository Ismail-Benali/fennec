// Recursion, integer return types and the string '+' operator.
func fib(int n) -> int |>
    if n < 2 |>
        return n;
    <|
    return fib(n - 1) + fib(n - 2);
<|

func main() |>
    for i in 0..10 |>
        print("fib(%d) = %d\n", i, fib(i));
    <|

    let who = "world";
    let line = "Hello, " + who + "!";
    print("%s\n", line);
<|
