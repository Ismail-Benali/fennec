func make() -> slice<int> {
    let a: array<int, 2> = [1, 2]
    let r: Result<slice<int>, int> = Ok(a[0..2])
    if let Ok(s) = r {
        return s
    }
    return a[0..1]
}
func main() {
    let s: slice<int> = make()
    print("%d\n", s[0])
}
