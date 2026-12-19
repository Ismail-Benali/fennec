import selfhost.lexer

func main() |>
    let src: string = "let x = 42 + 3.5\nprint(\"ok\")"
    let lx: Lexer = Lexer{ src: src, len: len(src), pos: 0, line: 1, col: 1 }
    unsafe |>
        let t: Token = lex_next(&lx)
        while t.kind != TokKind.TkEof |>
            print("%d %d:%d [%s]\n", t.kind, t.line, t.col, tok_text(&lx, t))
            t = lex_next(&lx)
        <|
        print("%d %d:%d\n", t.kind, t.line, t.col)
    <|
<|
