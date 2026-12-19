import lib.str

func main() |>
    let b: Buffer = buf_new()
    unsafe |>
        buf_push_str(&b, "hello ")
        buf_push_str(&b, "fennec")
        let s: string = buf_cstr(&b)
        print("%s %lld\n", s, b.len)
        print("%s\n", "abc" + "def")
        buf_free(&b)
    <|
<|
