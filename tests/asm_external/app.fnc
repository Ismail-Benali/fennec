extern "C" func asm_add(i32 a, i32 b) -> i32;
extern "C" func putchar(i32 c) -> i32;
extern "C" func fennec_target_exit(i32 code);

func out(string s) |>
    let i: i32 = 0
    while i < len(s) |>
        putchar(s[i] as i32)
        i = i + 1
    <|
<|

func on_panic(string msg, i32 line) |>
    print("PANIC line %d: %s\n", line, msg)
    fennec_target_exit(1)
<|

func main() |>
    set_output(out)
    set_panic_hook(on_panic)
    let a: i32 = asm_add(40, 2)
    let b: i32 = asm_add(-5, 3)
    print("asm_external ok a=%d b=%d\n", a, b)
<|
