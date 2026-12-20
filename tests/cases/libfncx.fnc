import lib.hex

func main() -> int {
    print("%s %s %s\n", hex_digit(0), hex_digit(10), hex_digit(15))
    print("%s %s\n", hex_byte(0), hex_byte(171))
    print("%lld %lld %lld\n", hex_nibble(48 as u8), hex_nibble(102 as u8), hex_nibble(122 as u8))
    print("%lld %lld\n", hex_value("7f"), hex_value("bad"))
    return 0
}
