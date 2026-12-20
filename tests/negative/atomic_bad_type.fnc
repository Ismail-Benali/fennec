func main() |>
    let s: string = "x"
    let p: ptr<string> = &s
    unsafe |>
        let v: string = atomic_load(p)
        print(v)
    <|
<|
