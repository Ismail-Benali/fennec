func main() {
    let x: int = 1
    let r: ref<int> = &x
    let p: ptr<int> = r as ptr<int>
}
