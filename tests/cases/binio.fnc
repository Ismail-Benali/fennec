func main() |>
    let path: string = "tests/build/io_tmp.bin"
    let a: array<u8, 4> = [65, 0, 66, 255]
    let ok: bool = write_bytes(path, a)
    print("%d\n", ok)
    let data: slice<u8> = read_bytes(path)
    print("%d\n", len(data))
    print("%d %d %d %d\n", data[0], data[1], data[2], data[3])
    let ok2: bool = write_bytes("tests/build/io_tmp2.bin", data)
    print("%d\n", ok2)
    let missing: slice<u8> = read_bytes("tests/build/no_such_file.bin")
    print("%d\n", len(missing))
<|
