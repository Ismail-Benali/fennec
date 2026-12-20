// tests/lib/protocol.fnc -- Fennec static-library component example.
// A frame is a legacy serial protocol: command bytes followed by a
// little-endian CRC-16/MODBUS trailer. No main: built with `fennec lib`.

extern "C" func host_note(i32 code) -> i32

struct ProtoStatus |>
    ok: i32
    crc: u32
<|

func proto_crc16(slice<u8> data) -> u16 {
    let crc: u32 = 65535
    let i: i64 = 0
    let n: i64 = len(data)
    while i < n {
        crc = crc ^ (data[i] as u32)
        let bit: i32 = 0
        while bit < 8 {
            if (crc & 1) == 1 {
                crc = (crc >> 1) ^ 40961
            } else {
                crc = crc >> 1
            }
            bit = bit + 1
        }
        i = i + 1
    }
    return (crc & 65535) as u16
}

func proto_status(slice<u8> frame) -> ProtoStatus {
    let st: ProtoStatus = ProtoStatus{ ok: 0, crc: 0 }
    let n: i64 = len(frame)
    if n < 3 {
        host_note(-1)
        return st
    }
    let crc: u32 = proto_crc16(frame[0..n - 2]) as u32
    st.crc = crc
    let want: u32 = (frame[n - 2] as u32) | ((frame[n - 1] as u32) << 8)
    if crc == want {
        st.ok = 1
        host_note(1)
    } else {
        host_note(0)
    }
    return st
}
