func label() -> string {
    arena {
        let s: string = "a" + "b"
        return s
    }
}
func main() {
    print("%s\n", label())
}
