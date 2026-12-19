func die() -> noreturn |>
    unsafe |> asm("nop") <|
    while true |>
    <|
<|

func main() |>
    let x: u8 = 10
    let vp: ptr<volatile u8> = null
    unsafe |>
        vp = &x
        *vp = 20
        let y: u8 = *vp
        print("%d\n", y)
        asm("nop")
    <|
<|
