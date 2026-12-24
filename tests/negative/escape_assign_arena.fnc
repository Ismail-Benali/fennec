func main() {
    let s: string = ""
    arena {
        s = "a" + "b"
    }
    print("%s\n", s)
}
