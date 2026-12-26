extern "C" func sink_int(int x) -> int

struct Holder {
    data: slice<int>
    tag: int
}

func main() -> int {
    let local: array<int, 2> = [11, 22]
    let r: Result<Holder, int> = Ok(Holder{ data: local[0..2], tag: 5 })
    if let Ok(Holder { data: kept, tag }) = r {
        print("%d\n", sink_int(tag) + kept[0])
    }
    match r {
        Ok(Holder { data: _, tag: mt }) => {
            print("%d\n", sink_int(mt))
        }
        Err(code) => {
            print("%d\n", sink_int(code))
        }
    }
    let arr: array<Holder, 2> = [
        Holder{ data: local[0..1], tag: 30 },
        Holder{ data: local[1..2], tag: 40 }
    ]
    let [Holder { data: _, tag: a }, Holder { tag: b, data: _ }]: array<Holder, 2> = arr
    print("%d\n", sink_int(a + b))
    return 0
}
