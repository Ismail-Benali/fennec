struct Holder {
    data: slice<int>
    tag: int
}

struct Line {
    left: Holder
    right: Holder
}

func make(fallback: slice<int>) -> slice<int> {
    let a: array<int, 2> = [1, 2]
    let l: Line = Line{
        left: Holder{ data: a[0..1], tag: 1 },
        right: Holder{ data: a[0..2], tag: 2 }
    }
    let Line { left: Holder { data: s, tag: _ }, right: _ } = l
    return s
}

func main() {
    let a: array<int, 2> = [5, 6]
    let s: slice<int> = make(a[0..2])
    print("%d\n", s[0])
}
