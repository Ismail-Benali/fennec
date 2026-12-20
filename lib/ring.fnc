/* Fixed-capacity byte ring buffer: no allocation, kernel/freestanding friendly. */
struct ByteRing |>
    data: array<u8, 256>
    head: i32
    len: i32
<|

func ring_new() -> ByteRing |>
    return ByteRing{ data: [0 as u8; 256], head: 0, len: 0 }
<|

func ring_len(ptr<ByteRing> r) -> i32 |>
    return r.len
<|

func ring_free(ptr<ByteRing> r) -> i32 |>
    return 256 - r.len
<|

func ring_clear(ptr<ByteRing> r) |>
    unsafe |>
        r.head = 0
        r.len = 0
    <|
<|

func ring_push(ptr<ByteRing> r, u8 b) -> bool |>
    if r.len >= 256 |> return false <|
    let idx: i32 = (r.head + r.len) % 256
    unsafe |>
        r.data[idx] = b
        r.len = r.len + 1
    <|
    return true
<|

func ring_pop(ptr<ByteRing> r) -> u8 |>
    if r.len <= 0 |> return 0 as u8 <|
    let b: u8 = 0 as u8
    unsafe |>
        b = r.data[r.head]
        r.head = (r.head + 1) % 256
        r.len = r.len - 1
    <|
    return b
<|

func ring_peek(ptr<ByteRing> r) -> u8 |>
    if r.len <= 0 |> return 0 as u8 <|
    unsafe |> return r.data[r.head] <|
<|
