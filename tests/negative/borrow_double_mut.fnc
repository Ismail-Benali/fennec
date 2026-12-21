func main() {
    let x: int = 1
    let a: refmut<int> = &mut x
    let b: refmut<int> = &mut x
}
