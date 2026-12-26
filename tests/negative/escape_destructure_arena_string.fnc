struct Holder {
    text: string
    tag: int
}

func make() -> string {
    arena {
        let s: string = "a" + "b"
        let h: Holder = Holder{ text: s, tag: 1 }
        let Holder { text: out, tag: _ } = h
        return out
    }
}

func main() {
    print("%s\n", make())
}
