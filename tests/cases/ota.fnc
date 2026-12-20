import lib.ota

func build_demo(slice<u8> payload, slice<u8> manifest) -> Result<i32, OtaError> |>
    let v16: array<u8, 2> = [2, 0]
    let v32: array<u8, 4> = [120, 86, 52, 18]
    let name: array<u8, 5> = [104, 101, 108, 108, 111]
    let cap: i32 = len(payload)
    let p: i32 = 0
    p = p + ota_tlv_write(1, v16[0..2], payload[p..cap])?
    p = p + ota_tlv_write(2, v32[0..4], payload[p..cap])?
    p = p + ota_tlv_write(3, name[0..5], payload[p..cap])?
    let m: i32 = ota_build(1, 7, payload[0..p], manifest)?
    return Ok(m)
<|

func main() |>
    let payload: array<u8, 64> = [0; 64]
    let frame: array<u8, 128> = [0; 128]
    match build_demo(payload[0..64], frame[0..128]) |>
        Ok(n) => |>
            print("built len=%d\n", n)
            match ota_parse(frame[0..n]) |>
                Ok(m) => |>
                    print("version=%d flags=%d plen=%d crc=%u\n",
                          m.version as i32, m.flags as i32, len(m.payload), m.crc)
                    match ota_validate(m.payload) |>
                        Ok(count) => |> print("entries=%d\n", count) <|
                        Err(e) => |> print("validate err=%d\n", e) <|
                    <|
                    match ota_find(m.payload, 2) |>
                        Ok(e) => |>
                            match ota_value_u32(e.value) |>
                                Ok(x) => |> print("kind2=%u next=%d\n", x, e.next) <|
                                Err(e2) => |> print("value err=%d\n", e2) <|
                            <|
                        <|
                        Err(e) => |> print("find err=%d\n", e) <|
                    <|
                    match ota_find(m.payload, 3) |>
                        Ok(e) => |>
                            print("name len=%d first=%d\n", len(e.value), e.value[0] as i32)
                        <|
                        Err(e) => |> print("find err=%d\n", e) <|
                    <|
                    match ota_find(m.payload, 99) |>
                        Ok(e) => |> print("unexpected\n") <|
                        Err(e) => |> print("missing=%d\n", e) <|
                    <|
                <|
                Err(e) => |> print("parse err=%d\n", e) <|
            <|
            frame[20] = ((frame[20] as i32) ^ 1) as u8
            match ota_parse(frame[0..n]) |>
                Ok(m) => |> print("unexpected\n") <|
                Err(e) => |> print("corrupt=%d\n", e) <|
            <|
        <|
        Err(e) => |> print("build err=%d\n", e) <|
    <|
    match ota_parse(frame[0..10]) |>
        Ok(m) => |> print("unexpected\n") <|
        Err(e) => |> print("short=%d\n", e) <|
    <|
<|
