extern "C" func sink_int(int x) -> int

struct Inner {
    tag: int
    data: slice<int>
}

struct Bundle {
    item: Inner
    values: array<int, 2>
    text: string
}

func main() -> int {
    let local: array<int, 3> = [3, 4, 5]
    let b: Bundle = Bundle{
        item: Inner{ tag: 9, data: local[0..2] },
        values: [6, 7],
        text: "ok"
    }
    let Bundle { item: Inner { tag, data: kept }, values: [v0, v1], text: _ } = b
    let by_field: int = b.item.tag
    let by_index: int = b.values[1]
    let total: int = sink_int(tag) + sink_int(by_field) + sink_int(v0 + v1 + by_index) + sink_int(kept[0])
    print("%d\n", total)
    return 0
}
