struct P {
    x: i32
    y: i32
}
enum Color {
    Red
    Green
}
func add(int a, int b) -> int {
    return a + b
}
func main() -> int {
    let p: P = P{ x: 3, y: 4 }
    let sum: int = add(p.x, p.y)
    if sum == 7 {
        print("sum=%d\n", sum)
    } else {
        print("no\n")
    }
    let i: int = 0
    while i < 2 {
        print("i=%d\n", i)
        i = i + 1
    }
    for j in 0..3 {
        print("j=%d ", j)
    }
    print("\n")
    let c: Color = Color.Green
    match c {
        Color.Red => { print("red\n") }
        Color.Green => { print("green\n") }
        _ => print("other\n")
    }
    unsafe {
        let x: i32 = 9
        let q: ptr<i32> = &x
        print("q=%d\n", *q)
    }
    match sum {
        0..5 => { print("low\n") }
        _ => print("high\n")
    }
}
