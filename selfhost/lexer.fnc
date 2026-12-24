// Fennec self-hosted lexer (Core 1.0 target).
// Token text is kept as offsets into the source string and extracted on
// demand with tok_text(), so lexing allocates nothing.

enum TokKind |>
    TkEof, TkIdent, TkInt, TkFloat, TkString, TkPunct, TkError
<|

struct Token |>
    kind: i32,
    line: i32,
    col: i32,
    start: i32,
    len: i32
<|

struct Lexer |>
    src: string,
    len: i32,
    pos: i32,
    line: i32,
    col: i32
<|

func lex_init(ptr<Lexer> lx, string src) |>
    lx.src = src
    lx.len = len(src)
    lx.pos = 0
    lx.line = 1
    lx.col = 1
<|

func lex_at(ptr<Lexer> lx, i32 off) -> u8 |>
    let i: i32 = lx.pos + off
    if i >= 0 && i < lx.len |> return lx.src[i] <|
    return 0 as u8
<|

func lex_advance(ptr<Lexer> lx) -> u8 |>
    let c: u8 = lx.src[lx.pos]
    lx.pos = lx.pos + 1
    if c == 10 |>
        lx.line = lx.line + 1
        lx.col = 1
    <| else |>
        lx.col = lx.col + 1
    <|
    return c
<|

func lex_is_alpha(u8 c) -> bool |>
    return (c >= 65 && c <= 90) || (c >= 97 && c <= 122) || c == 95
<|

func lex_is_digit(u8 c) -> bool |>
    return c >= 48 && c <= 57
<|

func lex_is_alnum(u8 c) -> bool |>
    return lex_is_alpha(c) || lex_is_digit(c)
<|

func lex_make(i32 kind, i32 line, i32 col, i32 start, i32 tlen) -> Token |>
    return Token{ kind: kind, line: line, col: col, start: start, len: tlen }
<|

func lex_next(ptr<Lexer> lx) -> Token |>
    // skip whitespace and comments
    let skipping: bool = true
    while skipping |>
        if lx.pos >= lx.len |>
            skipping = false
        <| else |>
            let c: u8 = lex_at(lx, 0)
            if c == 32 || c == 9 || c == 13 || c == 10 |>
                lex_advance(lx)
            <| else if c == 47 && lex_at(lx, 1) == 47 |>
                lex_advance(lx)
                lex_advance(lx)
                while lx.pos < lx.len && lex_at(lx, 0) != 10 |>
                    lex_advance(lx)
                <|
            <| else if c == 47 && lex_at(lx, 1) == 42 |>
                lex_advance(lx)
                lex_advance(lx)
                let closed: bool = false
                while lx.pos < lx.len && !closed |>
                    if lex_at(lx, 0) == 42 && lex_at(lx, 1) == 47 |>
                        lex_advance(lx)
                        lex_advance(lx)
                        closed = true
                    <| else |>
                        lex_advance(lx)
                    <|
                <|
            <| else |>
                skipping = false
            <|
        <|
    <|

    let line: i32 = lx.line
    let col: i32 = lx.col
    let start: i32 = lx.pos
    if lx.pos >= lx.len |>
        return lex_make(TokKind.TkEof, line, col, start, 0)
    <|

    let c: u8 = lex_at(lx, 0)
    if lex_is_alpha(c) |>
        lex_advance(lx)
        while lx.pos < lx.len && lex_is_alnum(lex_at(lx, 0)) |>
            lex_advance(lx)
        <|
        return lex_make(TokKind.TkIdent, line, col, start, lx.pos - start)
    <|

    if lex_is_digit(c) |>
        let is_float: bool = false
        lex_advance(lx)
        while lx.pos < lx.len && lex_is_digit(lex_at(lx, 0)) |>
            lex_advance(lx)
        <|
        if lex_at(lx, 0) == 46 && lex_is_digit(lex_at(lx, 1)) |>
            is_float = true
            lex_advance(lx)
            while lx.pos < lx.len && lex_is_digit(lex_at(lx, 0)) |>
                lex_advance(lx)
            <|
            if lex_at(lx, 0) == 101 || lex_at(lx, 0) == 69 |>
                let e2: u8 = lex_at(lx, 1)
                if lex_is_digit(e2) ||
                   ((e2 == 43 || e2 == 45) && lex_is_digit(lex_at(lx, 2))) |>
                    lex_advance(lx)
                    if lex_at(lx, 0) == 43 || lex_at(lx, 0) == 45 |>
                        lex_advance(lx)
                    <|
                    while lx.pos < lx.len && lex_is_digit(lex_at(lx, 0)) |>
                        lex_advance(lx)
                    <|
                <|
            <|
        <|
        if is_float |>
            return lex_make(TokKind.TkFloat, line, col, start, lx.pos - start)
        <|
        return lex_make(TokKind.TkInt, line, col, start, lx.pos - start)
    <|

    if c == 34 |>
        lex_advance(lx)
        let closed: bool = false
        let bad: bool = false
        while lx.pos < lx.len && !closed && !bad |>
            let ch: u8 = lex_advance(lx)
            if ch == 92 |>
                if lx.pos < lx.len |> lex_advance(lx) <| else |> bad = true <|
            <| else if ch == 34 |>
                closed = true
            <|
        <|
        if !closed || bad |>
            return lex_make(TokKind.TkError, line, col, start, lx.pos - start)
        <|
        return lex_make(TokKind.TkString, line, col, start, lx.pos - start)
    <|

    lex_advance(lx)
    let n1: u8 = lex_at(lx, 0)
    let n2: u8 = lex_at(lx, 1)
    if c == 46 && n1 == 46 |>
        lex_advance(lx)
        if n2 == 46 || n2 == 61 |>
            lex_advance(lx)
        <|
    <| else if (c == 61 || c == 33 || c == 60 || c == 62 || c == 45 || c == 38 || c == 124) && n1 == 61 |>
        lex_advance(lx)
    <| else if (c == 60 && (n1 == 60 || n1 == 124)) || (c == 62 && n1 == 62) ||
                (c == 45 && n1 == 62) || (c == 61 && n1 == 62) || (c == 124 && n1 == 62) ||
                (c == 124 && n1 == 124) || (c == 38 && n1 == 38) |>
        lex_advance(lx)
    <|
    return lex_make(TokKind.TkPunct, line, col, start, lx.pos - start)
<|

func tok_text(ptr<Lexer> lx, Token t) -> string |>
    let out: string = ""
    let i: i32 = 0
    while i < t.len |>
        out = out + chr(lx.src[t.start + i] as i32)
        i = i + 1
    <|
    return out
<|




