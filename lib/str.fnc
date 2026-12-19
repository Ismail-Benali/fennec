extern "C" func malloc(u64 n) -> ptr<void>;
extern "C" func realloc(ptr<void> p, u64 n) -> ptr<void>;
extern "C" func free(ptr<void> p);

struct Buffer |> data: ptr<u8>; len: i64; cap: i64 <|

func buf_new() -> Buffer |>
    return Buffer{ data: null, len: 0, cap: 0 }
<|

func buf_reserve(ptr<Buffer> b, i64 need) |>
    unsafe |>
        if b.cap >= need |> return <|
        let ncap: i64 = 8
        while ncap < need |> ncap = ncap * 2 <|
        let np: ptr<u8> = realloc(b.data as ptr<void>, ncap as u64) as ptr<u8>
        if np == null |> return <|
        b.data = np
        b.cap = ncap
    <|
<|

func buf_push(ptr<Buffer> b, u8 byte) |>
    unsafe |>
        buf_reserve(b, b.len + 1)
        b.data[b.len] = byte
        b.len = b.len + 1
    <|
<|

func buf_at(ptr<Buffer> b, i64 i) -> u8 |>
    unsafe |>
        return b.data[i]
    <|
<|

func buf_free(ptr<Buffer> b) |>
    unsafe |>
        if b.data != null |> free(b.data as ptr<void>) <|
        b.data = null
        b.len = 0
        b.cap = 0
    <|
<|

func buf_push_str(ptr<Buffer> b, string s) |>
    let n: i64 = len(s)
    buf_reserve(b, b.len + n + 1)
    let i: i64 = 0
    while i < n |>
        unsafe |> b.data[b.len] = s[i] as u8 <|
        b.len = b.len + 1
        i = i + 1
    <|
<|

func buf_cstr(ptr<Buffer> b) -> string |>
    buf_reserve(b, b.len + 1)
    unsafe |>
        b.data[b.len] = 0
        return b.data as string
    <|
<|
