import lib.arch_arm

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
        result = asm("mov %0, %1; add %0, %2; add %0, %3",
                     "=&l", &result, "l", a, "l", b, "l", c, "cc")
    <|
    return result
<|

func main() |>
    set_output(out)
    set_panic_hook(on_panic)
    arm_disable_interrupts()
    arm_nop()
    arm_enable_interrupts()
    arm_nop()
    print("arch_arm sum=%d\n", sum3(1, 2, 3))
    print("arch_arm ok\n")
<|
