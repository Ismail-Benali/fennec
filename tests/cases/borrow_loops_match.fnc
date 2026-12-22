enum Mode |>
    A
    B
<|

func read(ref<int> r) -> int |>
    return *r
<|

func main() -> int |>
    let x: int = 0
    let loops: int = 0
    while loops < 3 && read(&x) == loops |>
        let m: refmut<int> = &mut x
        *m = *m + 1
        loops = loops + 1
    <|
    print("while=%d,%d\n", x, loops)

    for i in 0..3 |>
        let m: refmut<int> = &mut x
        *m = *m + 1
    <|
    print("for=%d\n", x)

    match Mode.A |>
        Mode.A => |>
            let m: refmut<int> = &mut x
            *m = *m + 1
        <|
        _ => |>
            let m: refmut<int> = &mut x
            *m = *m + 10
        <|
    <|
    print("match=%d\n", x)

    let guard: int = 20
    match 0 |>
        0 if read(&guard) > 0 => |>
            let m: refmut<int> = &mut guard
            *m = *m + 1
        <|
        _ => |>
            guard = guard + 100
        <|
    <|
    print("guard=%d\n", guard)
    return 0
<|
