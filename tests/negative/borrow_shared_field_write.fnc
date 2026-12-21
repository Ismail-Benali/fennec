struct Holder {
    a: int
    b: int
}

func main() {
    let p: Holder = Holder{ a: 1, b: 2 }
    let r: ref<Holder> = &p
    r.a = 5
}
