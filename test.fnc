// Fennec demo: types, strings, functions, loops, conditionals.
import math.h

func add(int a, int b) -> int |>
    return a + b;
<|

func greet(string who) -> string |>
    let msg = "Hello, " + who + "!";
    return msg;
<|

func main() |>
    let x = 10;
    let y = 2.5;
    let sum = add(x, 3);

    print("sum = %d\n", sum);
    print("y = %f\n", y);
    print("sqrt(2) = %f\n", sqrt(2));

    let name = "Fennec";
    let greeting = greet(name);
    print("%s (length %d)\n", greeting, len(greeting));

    let i = 0;
    while i < 3 |>
        print("i = %d\n", i);
        i = i + 1;
    <|

    for n in 0..5 |>
        if n % 2 == 0 |>
            print("%d is even\n", n);
        <| else |>
            print("%d is odd\n", n);
        <|
    <|

    let same = "abc" == "abc";
    print("strings equal = %d\n", same);

    let ratio = 7 / 2;
    let exact = 7.0 / 2.0;
    print("integer 7/2 = %d\n", ratio);
    print("floating 7.0/2.0 = %f\n", exact);
<|
