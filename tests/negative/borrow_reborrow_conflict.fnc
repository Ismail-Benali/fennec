func main() {
    let x: int = 1
    let r: refmut<int> = &mut x
    let q: ref<int> = &*r
    *r = 2
}
