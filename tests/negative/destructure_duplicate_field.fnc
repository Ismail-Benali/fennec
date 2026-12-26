struct Point { x: int, y: int }
func main() -> int {
    let p: Point = Point{ x: 1, y: 2 }
    let Point { x, x: y } = p
    return x + y
}
