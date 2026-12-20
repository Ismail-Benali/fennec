func main() |>
    let x: i32 = 1
    unsafe |>
        let p: ptr<i32> = &x
        print("load=%d\n", atomic_load(p))
        atomic_store(p, 10)
        let old_add: i32 = atomic_add(p, 5)
        let old_or: i32 = atomic_or(p, 16)
        let old_xor: i32 = atomic_xor(p, 3)
        let old_xchg: i32 = atomic_xchg(p, 20)
        let cas1: i32 = atomic_cas(p, 20, 30)
        let cas2: i32 = atomic_cas(p, 20, 40)
        atomic_sub(p, 5)
        atomic_and(p, 6)
        atomic_fence()
        print("add=%d or=%d xor=%d xchg=%d cas1=%d cas2=%d final=%d\n", old_add, old_or, old_xor, old_xchg, cas1, cas2, atomic_load(p))
    <|
<|
