func make() -> slice<int> {
    let a: array<int, 2> = [1, 2]
    let arr: array<slice<int>, 2> = [a[0..2], a[1..2]]
    let [first, _]: array<slice<int>, 2> = arr
    return first
}

func main() { }
