import lib.modbus

func main() |>
    let data: array<u8, 4> = [0, 0, 0, 1]
    let rtu: array<u8, 8> = [0, 0, 0, 0, 0, 0, 0, 0]
    let tcp: array<u8, 12> = [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]

    match modbus_rtu_build(1, 3, data[0..4], rtu[0..8]) |>
        Ok(n) => |> print("rtu len=%d\n", n) <|
        Err(e) => |> print("build err %d\n", e) <|
    <|

    match modbus_rtu_parse(rtu[0..8]) |>
        Ok(m) => |>
            print("rtu addr=%d fn=%d dlen=%d crc=%d\n",
                  m.address as i32, m.function as i32, len(m.data), m.crc as i32)
        <|
        Err(e) => |> print("rtu parse err %d\n", e) <|
    <|

    match modbus_rtu_to_tcp(rtu[0..8], 4660, tcp[0..12]) |>
        Ok(n) => |> print("tcp len=%d\n", n) <|
        Err(e) => |> print("tcp convert err %d\n", e) <|
    <|

    match modbus_tcp_parse(tcp[0..12]) |>
        Ok(m) => |>
            print("tcp tid=%d unit=%d fn=%d dlen=%d\n",
                  m.transaction as i32, m.unit as i32, m.function as i32, len(m.data))
        <|
        Err(e) => |> print("tcp parse err %d\n", e) <|
    <|

    let t = modbus_tcp_parse(tcp[0..12])
    match t |>
        Ok(m) => |> print("pdu=%d %d %d %d\n", m.data[0] as i32, m.data[1] as i32, m.data[2] as i32, m.data[3] as i32) <|
        Err(e) => |> print("unexpected\n") <|
    <|

    match modbus_rtu_parse(rtu[0..3]) |>
        Ok(m) => |> print("unexpected\n") <|
        Err(e) => |>
            if e == ModbusError.TooShort |>
                print("short rejected\n")
            <|
        <|
    <|
<|
