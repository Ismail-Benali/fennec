func main() {
    let x: int = 1
    let r: refmut<int> = &mut x
    print("%d\n", x)
}
