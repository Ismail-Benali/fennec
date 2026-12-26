struct Holder {
    data: slice<int>
    tag: int
}

func make() -> slice<int> {
    let a: array<int, 2> = [1, 2]
    let h: Holder = Holder{ data: a[0..2], tag: 3 }
    let Holder { data: s, tag: _ } = h
    return s
}

func main() { }
