func make(fallback: slice<int>) -> slice<int> {
    let a: array<int, 2> = [1, 2]
    let r: Result<int, slice<int>> = Err(a[0..2])
    if let Err(s) = r {
        return s
    }
    return fallback
}

func main() {
    let a: array<int, 2> = [5, 6]
    let s: slice<int> = make(a[0..2])
    print("%d\n", s[0])
}
