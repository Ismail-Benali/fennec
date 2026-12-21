func main() {
    let x: int = 1
    let r: ref<int> = &x
    if r == null {
        print("bad\n")
    }
}
