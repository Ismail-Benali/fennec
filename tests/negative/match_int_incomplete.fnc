func f(int n) -> int {
    match n {
        0 => { return 1 }
        1 => { return 2 }
    }
    return 0
}
func main() {
    print("%d\n", f(0))
}
