struct Point { x: int, y: int }
func main() -> int {
    let p: Point = Point{ x: 1, y: 2 }
    let r: ref<Point> = &p
    let Point { x } = r
    return x
}
