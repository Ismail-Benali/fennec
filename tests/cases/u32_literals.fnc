func main() |>
    let a: u32 = 4294967295
    let b: i64 = 9223372036854775807
    let c: u32 = 2147483648
    print("%u %lld %u\n", a, b, c)
    print("%u %u\n", a >> 1, c + (2147483647 as u32))
<|
