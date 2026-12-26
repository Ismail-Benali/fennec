struct Point { x: int, y: int }
struct Line { a: Point, b: Point }
func main() -> int {
    let l: Line = Line{ a: Point{ x: 1, y: 2 }, b: Point{ x: 3, y: 4 } }
    let Line { a: Point { x }, b: Point { x } } = l
    return x
}
