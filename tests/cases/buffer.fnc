import lib.str

func main() |>
    let b: Buffer = buf_new()
    unsafe |>
        buf_push(&b, 65)
        buf_push(&b, 66)
        buf_push(&b, 67)
        print("%lld %lld\n", b.len, b.cap)
        print("%c%c%c\n", buf_at(&b, 0), buf_at(&b, 1), buf_at(&b, 2))
        buf_free(&b)
        print("%lld\n", b.len)
    <|
<|
