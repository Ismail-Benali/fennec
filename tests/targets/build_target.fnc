func main() -> int {
    let out: i32 = 0
    unsafe {
        out = asm("", "=r", &out, "M", 2, "memory")
    }
    return out
}
