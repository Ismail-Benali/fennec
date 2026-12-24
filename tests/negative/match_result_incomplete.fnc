func f(int n) -> int {
    let r: Result<int, int> = Ok(n)
    match r {
        Ok(v) => { return v }
    }
    return 0
}
func main() {
    print("%d\n", f(1))
}
