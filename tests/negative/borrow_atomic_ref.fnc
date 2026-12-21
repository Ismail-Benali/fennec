func main() {
    let x: int = 1
    let r: ref<int> = &x
    unsafe {
        let v: int = atomic_load(r)
        print("%d\n", v)
    }
}
