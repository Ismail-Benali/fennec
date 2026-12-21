func main() {
    let a: array<int, 2> = [1, 2]
    let s: slice<int> = a[0..2]
    let r: ref<slice<int>> = &s
    let v: int = r[0]
    print("%d\n", v)
}
