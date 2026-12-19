func main() |>
    let path: string = "tests/build/io_tmp.txt"
    let ok: bool = write_file(path, "hello file\n")
    print("%d\n", ok)
    let text: string = read_file(path)
    print("%s", text)
    print("%d\n", arg_count())
<|
