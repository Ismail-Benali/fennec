func main() {
    let x: int = 1
    let r: ref<int> = &x
    let m: refmut<int> = &mut *r
}
