func f() -> Result<int, int> { return Ok(1) }
func main() -> int {
    let Ok(x) = f()
    return x
}
