import lib.framing

func main() -> int {
    let input: array<u8, 4> = [17 as u8, 34 as u8, 0 as u8, 51 as u8]
    let ins: slice<u8> = input[0..4]
    let encbuf: array<u8, 16> = [0 as u8; 16]
    let enc: slice<u8> = encbuf[0..16]
    let decbuf: array<u8, 16> = [0 as u8; 16]
    let dec: slice<u8> = decbuf[0..16]

    let r: Result<i32, FramingError> = framing_cobs_encode(ins, enc)
    if r.ok {
        print("cobs n=%d bytes=%d,%d,%d,%d,%d\n", r.val, enc[0], enc[1], enc[2], enc[3], enc[4])
        let d: Result<i32, FramingError> = framing_cobs_decode(enc[0..r.val], dec)
        if d.ok {
            print("cobs dec=%d,%d,%d,%d len=%d\n", dec[0], dec[1], dec[2], dec[3], d.val)
        }
    }

    let s: Result<i32, FramingError> = framing_slip_encode(ins, enc)
    if s.ok {
        print("slip n=%d bytes=%d,%d,%d,%d,%d\n", s.val, enc[0], enc[1], enc[2], enc[3], enc[4])
        let u: Result<i32, FramingError> = framing_slip_decode(enc[0..s.val], dec)
        if u.ok {
            print("slip dec=%d,%d,%d,%d len=%d\n", dec[0], dec[1], dec[2], dec[3], u.val)
        }
    }

    let small: array<u8, 1> = [0 as u8]
    let tiny: Result<i32, FramingError> = framing_cobs_encode(ins, small[0..1])
    if !tiny.ok {
        print("small err=%d\n", tiny.err)
    }
    let bad: array<u8, 1> = [0 as u8]
    let badr: Result<i32, FramingError> = framing_cobs_decode(bad[0..1], dec)
    if !badr.ok {
        print("bad err=%d\n", badr.err)
    }
    return 0
}
