// Fennec self-hosted parser (Core Fennec 1.0 syntax front end).
// It performs recursive-descent syntax checking and counts top-level and
// statement/expression constructs. Semantic analysis and codegen come next.

import selfhost.lexer

struct Parser |>
    lx: Lexer,
    cur: Token,
    pending_gt: i32,
    errors: i32,
    first_err_line: i32,
    funcs: i32,
    externs: i32,
    structs: i32,
    enums: i32,
    globals: i32,
    imports: i32,
    stmts: i32,
    exprs: i32
<|

struct ParseStats |>
    errors: i32,
    first_err_line: i32,
    funcs: i32,
    externs: i32,
    structs: i32,
    enums: i32,
    globals: i32,
    imports: i32,
    stmts: i32,
    exprs: i32
<|

func p_new(string src) -> Parser |>
    let lx: Lexer = Lexer{ src: src, len: len(src), pos: 0, line: 1, col: 1 }
    let tok: Token = Token{ kind: 0, line: 1, col: 1, start: 0, len: 0 }
    let p: Parser = Parser{ lx: lx, cur: tok, pending_gt: 0, errors: 0, first_err_line: 0,
                            funcs: 0, externs: 0, structs: 0, enums: 0, globals: 0,
                            imports: 0, stmts: 0, exprs: 0 }
    unsafe |>
        p.cur = lex_next(&p.lx)
    <|
    return p
<|

func p_advance(ptr<Parser> p) |>
    unsafe |>
        p.cur = lex_next(&p.lx)
    <|
<|

func p_start(ptr<Parser> p) -> i32 |>
    return p.cur.start
<|

func p_eof(ptr<Parser> p) -> bool |>
    return p.cur.kind == TokKind.TkEof
<|

func p_is(ptr<Parser> p, string s) -> bool |>
    if p.cur.len != len(s) |> return false <|
    let i: i32 = 0
    while i < p.cur.len |>
        if p.lx.src[p.cur.start + i] != s[i] |> return false <|
        i = i + 1
    <|
    return true
<|

func p_error(ptr<Parser> p) |>
    unsafe |>
        if p.errors == 0 |> p.first_err_line = p.cur.line <|
        p.errors = p.errors + 1
    <|
<|

func p_bump_expr(ptr<Parser> p) |>
    unsafe |>
        p.exprs = p.exprs + 1
    <|
<|

func p_bump_stmt(ptr<Parser> p) |>
    unsafe |>
        p.stmts = p.stmts + 1
    <|
<|

func p_expect(ptr<Parser> p, string s) -> bool |>
    if p_is(p, s) |>
        p_advance(p)
        return true
    <|
    p_error(p)
    return false
<|

func p_close_gt(ptr<Parser> p) -> bool |>
    unsafe |>
        if p.pending_gt > 0 |>
            p.pending_gt = p.pending_gt - 1
            return true
        <|
        if p_is(p, ">") |>
            p_advance(p)
            return true
        <|
        if p_is(p, ">>") |>
            p_advance(p)
            p.pending_gt = 1
            return true
        <|
        p_error(p)
        return false
    <|
<|

func p_parse_type(ptr<Parser> p) |>
    if p_is(p, "volatile") |>
        p_advance(p)
        p_parse_type(p)
        return
    <|
    if p_is(p, "ptr") || p_is(p, "ref") || p_is(p, "refmut") || p_is(p, "slice") |>
        p_advance(p)
        if !p_expect(p, "<") |> return <|
        p_parse_type(p)
        p_close_gt(p)
        return
    <|
    if p_is(p, "array") |>
        p_advance(p)
        if !p_expect(p, "<") |> return <|
        p_parse_type(p)
        if !p_expect(p, ",") |> return <|
        if p.cur.kind != TokKind.TkInt |> p_error(p) <| else |> p_advance(p) <|
        p_close_gt(p)
        return
    <|
    if p_is(p, "Result") |>
        p_advance(p)
        if !p_expect(p, "<") |> return <|
        p_parse_type(p)
        if !p_expect(p, ",") |> return <|
        p_parse_type(p)
        p_close_gt(p)
        return
    <|
    if p_is(p, "fn") |>
        p_advance(p)
        if !p_expect(p, "(") |> return <|
        if !p_is(p, ")") |>
            p_parse_type(p)
            while p_is(p, ",") |>
                p_advance(p)
                p_parse_type(p)
            <|
        <|
        p_expect(p, ")")
        if p_is(p, "->") |>
            p_advance(p)
            p_parse_type(p)
        <|
        return
    <|
    if p_is(p, "noreturn") |>
        p_advance(p)
        return
    <|
    if p.cur.kind == TokKind.TkIdent |>
        p_advance(p)
        return
    <|
    p_error(p)
<|

func p_parse_primary(ptr<Parser> p) |>
    if p_eof(p) |>
        p_error(p)
        return
    <|
    p_bump_expr(p)
    if p.cur.kind == TokKind.TkInt || p.cur.kind == TokKind.TkFloat ||
       p.cur.kind == TokKind.TkString |>
        p_advance(p)
        return
    <|
    if p_is(p, "true") || p_is(p, "false") || p_is(p, "null") |>
        p_advance(p)
        return
    <|
    if p_is(p, "sizeof") |>
        p_advance(p)
        if p_expect(p, "(") |>
            p_parse_type(p)
            p_expect(p, ")")
        <|
        return
    <|
    if p_is(p, "offsetof") |>
        p_advance(p)
        if p_expect(p, "(") |>
            if p.cur.kind == TokKind.TkIdent |> p_advance(p) <| else |> p_error(p) <|
            p_expect(p, ",")
            if p.cur.kind == TokKind.TkIdent |> p_advance(p) <| else |> p_error(p) <|
            p_expect(p, ")")
        <|
        return
    <|
    if p_is(p, "[") |>
        p_advance(p)
        if !p_is(p, "]") |>
            p_parse_expr(p)
            if p_is(p, ";") |>
                p_advance(p)
                if p.cur.kind == TokKind.TkInt |> p_advance(p) <| else |> p_error(p) <|
            <| else |>
                while p_is(p, ",") |>
                    p_advance(p)
                    p_parse_expr(p)
                <|
            <|
        <|
        p_expect(p, "]")
        return
    <|
    if p_is(p, "(") |>
        p_advance(p)
        p_parse_expr(p)
        p_expect(p, ")")
        return
    <|
    if p.cur.kind == TokKind.TkIdent |>
        p_advance(p)
        if p_is(p, "{") |>
            p_advance(p)
            if !p_is(p, "}") |>
                while true |> 
                    if p.cur.kind == TokKind.TkIdent |> p_advance(p) <| else |> p_error(p) <|
                    p_expect(p, ":")
                    p_parse_expr(p)
                    if p_is(p, ",") |>
                        p_advance(p)
                        if p_is(p, "}") |> break <|
                    <| else |>
                        break
                    <|
                <|
            <|
            p_expect(p, "}")
        <|
        return
    <|
    p_error(p)
    p_advance(p)
<|

func p_parse_postfix(ptr<Parser> p) |>
    p_parse_primary(p)
    let more: bool = true
    while more |>
        if p_is(p, "(") |>
            p_advance(p)
            if !p_is(p, ")") |>
                p_parse_expr(p)
                while p_is(p, ",") |>
                    p_advance(p)
                    p_parse_expr(p)
                <|
            <|
            p_expect(p, ")")
        <| else if p_is(p, "[") |>
            p_advance(p)
            p_parse_expr(p)
            if p_is(p, "..") |>
                p_advance(p)
                p_parse_expr(p)
            <|
            p_expect(p, "]")
        <| else if p_is(p, ".") |>
            p_advance(p)
            if p.cur.kind == TokKind.TkIdent |> p_advance(p) <| else |> p_error(p) <|
        <| else if p_is(p, "?") |>
            p_advance(p)
        <| else |>
            more = false
        <|
    <|
<|

func p_parse_unary(ptr<Parser> p) |>
    if p_is(p, "!") || p_is(p, "-") || p_is(p, "+") || p_is(p, "~") ||
       p_is(p, "*") |>
        p_advance(p)
        p_parse_unary(p)
        return
    <|
    if p_is(p, "&") |>
        p_advance(p)
        if p_is(p, "mut") |> p_advance(p) <|
        p_parse_unary(p)
        return
    <|
    p_parse_postfix(p)
    while p_is(p, "as") |>
        p_advance(p)
        p_parse_type(p)
    <|
<|

func p_bin_prec(ptr<Parser> p) -> i32 |>
    if p_is(p, "=") |> return 1 <|
    if p_is(p, "||") |> return 2 <|
    if p_is(p, "&&") |> return 3 <|
    if p_is(p, "|") |> return 4 <|
    if p_is(p, "^") |> return 5 <|
    if p_is(p, "&") |> return 6 <|
    if p_is(p, "==") || p_is(p, "!=") |> return 7 <|
    if p_is(p, "<") || p_is(p, "<=") || p_is(p, ">") || p_is(p, ">=") |> return 8 <|
    if p_is(p, "<<") || p_is(p, ">>") |> return 9 <|
    if p_is(p, "+") || p_is(p, "-") |> return 10 <|
    if p_is(p, "*") || p_is(p, "/") || p_is(p, "%") |> return 11 <|
    return 0
<|

func p_parse_bin(ptr<Parser> p, i32 min_prec) |>
    p_parse_unary(p)
    let more: bool = true
    while more |>
        let prec: i32 = p_bin_prec(p)
        if prec == 0 || prec < min_prec |>
            more = false
        <| else |>
            let assign: bool = prec == 1
            p_advance(p)
            if assign |>
                p_parse_bin(p, prec)
            <| else |>
                p_parse_bin(p, prec + 1)
            <|
        <|
    <|
<|

func p_parse_expr(ptr<Parser> p) |>
    p_parse_bin(p, 1)
<|

func p_parse_block(ptr<Parser> p) |>
    let pipe: bool = p_is(p, "|>")
    if !pipe && !p_is(p, "{") |>
        p_error(p)
        return
    <|
    p_advance(p)
    while !p_eof(p) && !p_is(p, "<|") && !p_is(p, "}") |>
        if p_is(p, ";") |>
            p_advance(p)
        <| else |>
            let before: i32 = p_start(p)
            p_parse_stmt(p)
            if p_start(p) == before && !p_eof(p) |>
                p_advance(p)
            <|
        <|
    <|
    if pipe |>
        p_expect(p, "<|")
    <| else |>
        p_expect(p, "}")
    <|
<|

func p_parse_if_tail(ptr<Parser> p) |>
    p_bump_stmt(p)
    p_advance(p)
    if p_is(p, "let") |>
        p_advance(p)
        if p.cur.kind == TokKind.TkIdent |> p_advance(p) <| else |> p_error(p) <|
        if p_is(p, "(") |>
            p_advance(p)
            if p_is(p, "_") || p.cur.kind == TokKind.TkIdent |>
                p_advance(p)
            <| else |>
                p_error(p)
            <|
            p_expect(p, ")")
        <|
        p_expect(p, "=")
        p_parse_expr(p)
    <| else |>
        p_parse_expr(p)
    <|
    p_parse_block(p)
    if p_is(p, "else") |>
        p_advance(p)
        if p_is(p, "if") |>
            p_parse_if_tail(p)
        <| else |>
            p_parse_block(p)
        <|
    <|
<|

func p_parse_match(ptr<Parser> p) |>
    p_bump_stmt(p)
    p_advance(p)
    p_parse_expr(p)
    let pipe: bool = p_is(p, "|>")
    if !pipe && !p_is(p, "{") |>
        p_error(p)
        return
    <|
    p_advance(p)
    let close: string = "}"
    if pipe |> close = "<|" <|
    while !p_eof(p) && !p_is(p, close) |>
        if p_is(p, ";") |>
            p_advance(p)
        <| else |>
            let before: i32 = p_start(p)
            while !p_eof(p) && !p_is(p, "=>") && !p_is(p, "if") && !p_is(p, close) |>
                if p_is(p, "(") |>
                    p_advance(p)
                    while !p_eof(p) && !p_is(p, ")") |>
                        p_advance(p)
                    <|
                    if p_is(p, ")") |> p_advance(p) <|
                <| else |>
                    p_advance(p)
                <|
            <|
            if p_is(p, "if") |>
                p_advance(p)
                p_parse_expr(p)
            <|
            if p_is(p, "=>") |>
                p_advance(p)
                if p_is(p, "|>") || p_is(p, "{") |>
                    p_parse_block(p)
                <| else |>
                    p_parse_stmt(p)
                <|
                if p_is(p, ";") |> p_advance(p) <|
            <| else |>
                p_error(p)
            <|
            if p_start(p) == before && !p_eof(p) |>
                p_advance(p)
            <|
        <|
    <|
    p_expect(p, close)
<|

func p_parse_switch(ptr<Parser> p) |>
    p_bump_stmt(p)
    p_advance(p)
    p_parse_expr(p)
    let pipe: bool = p_is(p, "|>")
    if !pipe && !p_is(p, "{") |>
        p_error(p)
        return
    <|
    p_advance(p)
    let close: string = "}"
    if pipe |> close = "<|" <|
    while !p_eof(p) && !p_is(p, close) |>
        if p_is(p, "case") |>
            p_advance(p)
            p_parse_expr(p)
            p_parse_block(p)
            if p_is(p, ";") |> p_advance(p) <|
        <| else if p_is(p, "else") |>
            p_advance(p)
            p_parse_block(p)
            if p_is(p, ";") |> p_advance(p) <|
        <| else if p_is(p, ";") |>
            p_advance(p)
        <| else |>
            p_error(p)
            p_advance(p)
        <|
    <|
    p_expect(p, close)
<|

func p_parse_stmt(ptr<Parser> p) |>
    if p_eof(p) |>
        p_error(p)
        return
    <|
    if p_is(p, "let") |>
        p_bump_stmt(p)
        p_advance(p)
        if p.cur.kind == TokKind.TkIdent |> p_advance(p) <| else |> p_error(p) <|
        if p_is(p, ":") |>
            p_advance(p)
            p_parse_type(p)
        <|
        p_expect(p, "=")
        p_parse_expr(p)
        if p_is(p, ";") |> p_advance(p) <|
        return
    <|
    if p_is(p, "if") |>
        p_parse_if_tail(p)
        return
    <|
    if p_is(p, "while") |>
        p_bump_stmt(p)
        p_advance(p)
        if p_is(p, "let") |>
            p_advance(p)
            if p.cur.kind == TokKind.TkIdent |> p_advance(p) <| else |> p_error(p) <|
            if p_is(p, "(") |>
                p_advance(p)
                if p_is(p, "_") || p.cur.kind == TokKind.TkIdent |>
                    p_advance(p)
                <| else |>
                    p_error(p)
                <|
                p_expect(p, ")")
            <|
            p_expect(p, "=")
            p_parse_expr(p)
        <| else |>
            p_parse_expr(p)
        <|
        p_parse_block(p)
        return
    <|
    if p_is(p, "for") |>
        p_bump_stmt(p)
        p_advance(p)
        if p.cur.kind == TokKind.TkIdent |> p_advance(p) <| else |> p_error(p) <|
        p_expect(p, "in")
        p_parse_expr(p)
        if p_is(p, "..") |>
            p_advance(p)
            p_parse_expr(p)
        <|
        p_parse_block(p)
        return
    <|
    if p_is(p, "match") |>
        p_parse_match(p)
        return
    <|
    if p_is(p, "switch") |>
        p_parse_switch(p)
        return
    <|
    if p_is(p, "return") |>
        p_bump_stmt(p)
        let line: i32 = p.cur.line
        p_advance(p)
        if !p_eof(p) && p.cur.line == line && !p_is(p, ";") &&
           !p_is(p, "<|") && !p_is(p, "}") |>
            p_parse_expr(p)
        <|
        if p_is(p, ";") |> p_advance(p) <|
        return
    <|
    if p_is(p, "defer") |>
        p_bump_stmt(p)
        p_advance(p)
        p_parse_stmt(p)
        return
    <|
    if p_is(p, "break") || p_is(p, "continue") |>
        p_bump_stmt(p)
        p_advance(p)
        if p_is(p, ";") |> p_advance(p) <|
        return
    <|
    if p_is(p, "unsafe") || p_is(p, "arena") |>
        p_bump_stmt(p)
        p_advance(p)
        p_parse_block(p)
        return
    <|
    p_bump_stmt(p)
    p_parse_expr(p)
    if p_is(p, ";") |> p_advance(p) <|
<|

func p_parse_params(ptr<Parser> p) |>
    if !p_expect(p, "(") |> return <|
    if !p_is(p, ")") |>
        while true |>
            if p_is(p, "...") |>
                p_advance(p)
                break
            <|
            p_parse_type(p)
            if p.cur.kind == TokKind.TkIdent |> p_advance(p) <| else |> p_error(p) <|
            if p_is(p, ",") |>
                p_advance(p)
                if p_is(p, ")") |> break <|
            <| else |>
                break
            <|
        <|
    <|
    p_expect(p, ")")
<|

func p_parse_members(ptr<Parser> p) |>
    let pipe: bool = p_is(p, "|>")
    if !pipe && !p_is(p, "{") |>
        p_error(p)
        return
    <|
    p_advance(p)
    while !p_eof(p) && !p_is(p, "<|") && !p_is(p, "}") |>
        if p_is(p, ";") || p_is(p, ",") |>
            p_advance(p)
        <| else if p.cur.kind == TokKind.TkIdent |>
            p_advance(p)
            if p_is(p, ":") |>
                p_advance(p)
                p_parse_type(p)
            <|
            if p_is(p, ",") || p_is(p, ";") |> p_advance(p) <|
        <| else |>
            p_error(p)
            p_advance(p)
        <|
    <|
    if pipe |>
        p_expect(p, "<|")
    <| else |>
        p_expect(p, "}")
    <|
<|

func p_parse_function(ptr<Parser> p) |>
    unsafe |>
        p.funcs = p.funcs + 1
    <|
    p_advance(p)
    if p.cur.kind == TokKind.TkIdent |> p_advance(p) <| else |> p_error(p) <|
    p_parse_params(p)
    if p_is(p, "->") |>
        p_advance(p)
        p_parse_type(p)
    <|
    if p_is(p, ";") |>
        p_advance(p)
    <| else |>
        p_parse_block(p)
    <|
<|

func p_parse_program(ptr<Parser> p) |>
    while !p_eof(p) |>
        let before: i32 = p_start(p)
        if p_is(p, "import") |>
            p_advance(p)
            if p.cur.kind == TokKind.TkString |>
                p_advance(p)
            <| else if p.cur.kind == TokKind.TkIdent |>
                p_advance(p)
                while p_is(p, ".") |>
                    p_advance(p)
                    if p.cur.kind == TokKind.TkIdent |> p_advance(p) <| else |> p_error(p) <|
                <|
            <| else |>
                p_error(p)
            <|
            if p_is(p, ";") |> p_advance(p) <|
            unsafe |> p.imports = p.imports + 1 <|
        <| else if p_is(p, "const") || p_is(p, "global") |>
            p_advance(p)
            if p.cur.kind == TokKind.TkIdent |> p_advance(p) <| else |> p_error(p) <|
            if p_is(p, ":") |>
                p_advance(p)
                p_parse_type(p)
                p_expect(p, "=")
                p_parse_expr(p)
            <|
            if p_is(p, ";") |> p_advance(p) <|
            unsafe |> p.globals = p.globals + 1 <|
        <| else if p_is(p, "extern") |>
            unsafe |> p.externs = p.externs + 1 <|
            p_advance(p)
            if p.cur.kind == TokKind.TkString |> p_advance(p) <|
            if p_is(p, "func") |>
                p_advance(p)
                if p.cur.kind == TokKind.TkIdent |> p_advance(p) <| else |> p_error(p) <|
                p_parse_params(p)
                if p_is(p, "->") |>
                    p_advance(p)
                    p_parse_type(p)
                <|
                if p_is(p, ";") |> p_advance(p) <|
            <| else |>
                p_error(p)
            <|
        <| else if p_is(p, "struct") |>
            unsafe |> p.structs = p.structs + 1 <|
            p_advance(p)
            if p_is(p, "packed") |> p_advance(p) <|
            if p.cur.kind == TokKind.TkIdent |> p_advance(p) <| else |> p_error(p) <|
            if p_is(p, ":") |>
                p_advance(p)
                p_parse_type(p)
            <| else |>
                p_parse_members(p)
            <|
        <| else if p_is(p, "enum") |>
            unsafe |> p.enums = p.enums + 1 <|
            p_advance(p)
            if p.cur.kind == TokKind.TkIdent |> p_advance(p) <| else |> p_error(p) <|
            p_parse_members(p)
        <| else if p_is(p, "section") || p_is(p, "interrupt") || p_is(p, "export") |>
            while p_is(p, "section") || p_is(p, "interrupt") || p_is(p, "export") |>
                if p_is(p, "section") |>
                    p_advance(p)
                    if p_is(p, "(") |>
                        p_advance(p)
                        if p.cur.kind == TokKind.TkString |> p_advance(p) <| else |> p_error(p) <|
                        p_expect(p, ")")
                    <| else |>
                        p_error(p)
                    <|
                <| else |>
                    p_advance(p)
                <|
            <|
            if p_is(p, "func") |>
                p_parse_function(p)
            <| else |>
                p_error(p)
            <|
        <| else if p_is(p, "func") |>
            p_parse_function(p)
        <| else if p_is(p, ";") |>
            p_advance(p)
        <| else |>
            p_error(p)
            while !p_eof(p) && p_start(p) == before |>
                p_advance(p)
            <|
            if p_start(p) == before && !p_eof(p) |> p_advance(p) <|
        <|
        if p_start(p) == before && !p_eof(p) |> p_advance(p) <|
    <|
<|

func parse_source(string src) -> ParseStats |>
    let p: Parser = p_new(src)
    unsafe |>
        p_parse_program(&p)
    <|
    return ParseStats{ errors: p.errors, first_err_line: p.first_err_line,
                       funcs: p.funcs, externs: p.externs, structs: p.structs,
                       enums: p.enums, globals: p.globals, imports: p.imports,
                       stmts: p.stmts, exprs: p.exprs }
<|