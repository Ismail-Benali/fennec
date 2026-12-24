func make() -> slice<int> {
    let a: array<int, 3> = [1, 2, 3]
    return a[0..3]
}
func main() {
    let s: slice<int> = make()
    print("%d\n", s[0])
}
