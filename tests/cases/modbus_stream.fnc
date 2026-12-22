import lib.modbus_stream

func main() -> int {
    let s: ModbusTcpStream = modbus_stream_new()
    let frame: array<u8, 12> = [18 as u8, 52 as u8, 0 as u8, 0 as u8, 0 as u8, 6 as u8,
                               1 as u8, 3 as u8, 0 as u8, 0 as u8, 0 as u8, 1 as u8]
    let outbuf: array<u8, 16> = [0 as u8; 16]
    let out: slice<u8> = outbuf[0..16]
    unsafe |>
        let i: i32 = 0
        let ready: i32 = 0
        while i < 12 |>
            let r: Result<i32, ModbusStreamError> = modbus_stream_feed(&s, frame[i])
            if r.ok |> ready = r.val <|
            i = i + 1
        <|
        print("ready=%d len=%d pending=%d\n", ready, modbus_stream_frame_len(&s), modbus_stream_pending(&s))
        let extra: Result<i32, ModbusStreamError> = modbus_stream_feed(&s, 0 as u8)
        if !extra.ok |> print("pending_err=%d\n", extra.err) <|
        let taken: Result<i32, ModbusStreamError> = modbus_stream_take(&s, out)
        if taken.ok |>
            print("take=%d bytes=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n", taken.val,
                  out[0], out[1], out[2], out[3], out[4], out[5],
                  out[6], out[7], out[8], out[9], out[10], out[11])
        <|
        let none: Result<i32, ModbusStreamError> = modbus_stream_take(&s, out)
        if !none.ok |> print("empty_err=%d\n", none.err) <|

        let badp: array<u8, 6> = [0 as u8, 1 as u8, 0 as u8, 2 as u8, 0 as u8, 2 as u8]
        let j: i32 = 0
        while j < 6 |>
            let b: Result<i32, ModbusStreamError> = modbus_stream_feed(&s, badp[j])
            if !b.ok |> print("proto_err=%d\n", b.err) <|
            j = j + 1
        <|
        let badl: array<u8, 6> = [0 as u8, 1 as u8, 0 as u8, 0 as u8, 0 as u8, 1 as u8]
        j = 0
        while j < 6 |>
            let b: Result<i32, ModbusStreamError> = modbus_stream_feed(&s, badl[j])
            if !b.ok |> print("len_err=%d\n", b.err) <|
            j = j + 1
        <|
    <|
    return 0
}
