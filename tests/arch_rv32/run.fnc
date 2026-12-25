import lib.arch_rv32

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

func sum3(i32 a, i32 b, i32 c) -> i32 |>
    let result: i32 = 0
    unsafe |>
        result = asm("add %0, %1, %2; add %0, %0, %3",
                     "=&r", &result, "r", a, "r", b, "r", c)
    <|
    return result
<|

func main() |>
    set_output(out)
    set_panic_hook(on_panic)
    rv_nop()
    rv_fence()
    rv_nop()
    print("arch_rv32 sum=%d\n", sum3(10, 20, 30))
    print("arch_rv32 ok\n")
<|
