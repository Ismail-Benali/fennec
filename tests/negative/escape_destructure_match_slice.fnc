struct Holder {
    data: slice<int>
    tag: int
}

func make(fallback: slice<int>) -> slice<int> {
    let a: array<int, 2> = [1, 2]
    let r: Result<Holder, int> = Ok(Holder{ data: a[0..2], tag: 3 })
    match r {
        Ok(Holder { data: s, tag: _ }) => { return s }
        Err(_) => { return fallback }
    }
}

func main() {
    let a: array<int, 2> = [5, 6]
    let s: slice<int> = make(a[0..2])
    print("%d\n", s[0])
}
