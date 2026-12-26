extern "C" func sink(slice<int> s) -> int

struct Holder {
    data: slice<int>
    tag: int
}

func main() {
    let a: array<int, 2> = [1, 2]
    let h: Holder = Holder{ data: a[0..2], tag: 3 }
    let Holder { data: s, tag: _ } = h
    print("%d\n", sink(s))
}
