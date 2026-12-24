func f(int n) -> int {
    match n {
        _ if n > 0 => { return 1 }
    }
    return 0
}
func main() {
    print("%d\n", f(0))
}
