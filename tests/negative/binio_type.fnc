func main() |>
    let ok: bool = write_bytes("tests/build/x.bin", "abc")
    print("%d\n", ok)
<|
