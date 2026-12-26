struct Point { x: int, y: int }
func main() -> int {
    let [Point { x }, _]: array<int, 2> = [1, 2]
    return x
}
