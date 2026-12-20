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

func crc16(slice<u8> data) -> u16 |>
    let crc: u16 = 65535
    for x in data |>
        crc = crc ^ (x as u16)
        let bit: i32 = 0
        while bit < 8 |>
            if (crc & (1 as u16)) != (0 as u16) |>
                crc = ((crc >> 1) as u16) ^ (40961 as u16)
            <| else |>
                crc = (crc >> 1) as u16
            <|
            bit = bit + 1
        <|
    <|
    return crc
<|

func main() |>
    set_output(out)
    set_panic_hook(on_panic)
    let frame: array<u8, 5> = [1, 3, 0, 0, 0]
    let crc = crc16(frame[0..3])
    print("cross ok crc=%d hi=%d lo=%d\n", crc as i32, (crc >> 8) as i32, (crc & (255 as u16)) as i32)
<|
