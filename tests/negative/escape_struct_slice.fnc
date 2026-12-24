struct Holder {
    data: slice<int>
}
func make() -> Holder {
    let a: array<int, 2> = [1, 2]
    let h: Holder = Holder{ data: a[0..2] }
    return h
}
func main() {
    let h: Holder = make()
    print("%d\n", h.data[0])
}
