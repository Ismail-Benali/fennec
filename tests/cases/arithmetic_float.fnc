func main() -> int |>
    let a: int = 7
    let b: int = 2
    print("%d %d %d %d\n", a + b, a - b, a * b, a / b)
    print("%d\n", a % b)

    let x: f64 = 7.0
    let y: f64 = 2.0
    print("%.2f %.2f %.2f\n", x + y, x * y, x / y)

    let m: f64 = 1.5
    print("%.3f\n", m * 2.0)
    print("%.4f\n", 3.14159 * 2.0)
    print("%.1f\n", 1.0e3 / 4.0)

    let n: int = 2 + 3 * 4 - 10 / 5
    print("%d\n", n)

    let mixed: f64 = 5 / 2
    print("%.1f\n", mixed)
<|
