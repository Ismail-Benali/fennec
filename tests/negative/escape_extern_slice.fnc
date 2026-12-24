extern "C" func sink(slice<int> s) -> int
func main() {
    let a: array<int, 2> = [1, 2]
    print("%d\n", sink(a[0..2]))
}
