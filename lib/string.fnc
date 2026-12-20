import "str"

struct String |>
    b: Buffer
<|

func string_new() -> String |>
    return String{ b: buf_new() }
<|

func string_from(string s) -> String |>
    let r: String = string_new()
    unsafe { string_push_str(&r, s) }
    return r
<|

func string_push(ptr<String> s, u8 c) |>
    unsafe |>
        buf_push(&s.b, c)
    <|
<|

func string_push_str(ptr<String> s, string text) |>
    unsafe |>
        buf_push_str(&s.b, text)
    <|
<|

func string_len(ptr<String> s) -> i64 |>
    unsafe |>
        return s.b.len
    <|
<|

func string_cstr(ptr<String> s) -> string |>
    unsafe |>
        return buf_cstr(&s.b)
    <|
<|

func string_clear(ptr<String> s) |>
    unsafe |>
        s.b.len = 0
    <|
<|

func string_free(ptr<String> s) |>
    unsafe |>
        buf_free(&s.b)
    <|
<|

