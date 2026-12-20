import "string"

func path_slice(string s, i64 from, i64 to) -> String {
    let r: String = string_new()
    unsafe {
        while from < to {
            string_push(&r, s[from] as u8)
            from = from + 1
        }
    }
    return r
}

func path_last_sep(string s) -> i64 {
    let i: i64 = len(s) - 1
    while i >= 0 {
        if s[i] == 47 as u8 || s[i] == 92 as u8 {
            return i
        }
        i = i - 1
    }
    return -1
}

func path_basename(string p) -> String {
    let k: i64 = path_last_sep(p) + 1
    return path_slice(p, k, len(p))
}

func path_dirname(string p) -> String {
    let k: i64 = path_last_sep(p)
    if k < 0 { return string_from(".") }
    if k == 0 { return path_slice(p, 0, 1) }
    return path_slice(p, 0, k)
}

func path_extension(string p) -> String {
    let k: i64 = path_last_sep(p)
    let dot: i64 = -1
    let i: i64 = k + 1
    while i < len(p) {
        if p[i] == 46 as u8 { dot = i }
        i = i + 1
    }
    if dot < 0 { return string_new() }
    return path_slice(p, dot + 1, len(p))
}

func path_join(string a, string b) -> String {
    if len(b) == 0 { return string_from(a) }
    if len(a) == 0 { return string_from(b) }
    let r: String = string_from(a)
    unsafe {
        if a[len(a) - 1] != 47 as u8 && a[len(a) - 1] != 92 as u8 {
            string_push(&r, 47 as u8)
        }
        string_push_str(&r, b)
    }
    return r
}
