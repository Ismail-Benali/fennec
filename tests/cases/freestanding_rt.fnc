extern "C" func malloc(u64 n) -> ptr<void>;
extern "C" func free(ptr<void> p);
extern "C" func putchar(i32 c) -> i32;

func out(string s) |>
    let i: i32 = 0
    while i < len(s) |>
        putchar(s[i] as i32)
        i = i + 1
    <|
<|

func on_panic(string msg, i32 line) |>
    if line < 0 |> putchar(63) <|
    let i: i32 = 0
    while i < len(msg) |>
        putchar(msg[i] as i32)
        i = i + 1
    <|
<|

func main() |>
    set_allocator(malloc, free)
    set_panic_hook(on_panic)
    set_output(out)
    let s: string = "he" + "llo"
    print("%s %d %x %f\n", s, 42, 255, 3.5)
    unsafe |>
        let b: ptr<u8> = malloc(4) as ptr<u8>
        b[0] = 65
        print("%d\n", b[0] as i32)
        free(b as ptr<void>)
    <|
<|

