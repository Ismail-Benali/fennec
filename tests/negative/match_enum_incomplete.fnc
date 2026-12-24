enum Color |> Red, Green, Blue <|
func f(Color c) -> int {
    match c {
        Color.Red => { return 1 }
        Color.Green => { return 2 }
    }
    return 0
}
func main() {
    print("%d\n", f(Color.Red))
}
