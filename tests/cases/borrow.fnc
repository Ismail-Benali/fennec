struct Pair {
    a: int
    b: int
}

func bump(refmut<int> r) {
    *r = *r + 1
}

func read(ref<int> r) -> int {
    return *r
}

func add_refs(ref<int> x, ref<int> y) -> int {
    return *x + *y
}

func main() {
    let x: int = 10
    if true {
        let r: ref<int> = &x
        print("read=%d\n", *r)
    }
    if true {
        let m: refmut<int> = &mut x
        *m = *m + 5
        bump(m)
    }
    print("x=%d\n", x)

    let p: Pair = Pair{ a: 1, b: 2 }
    if true {
        let ra: refmut<int> = &mut p.a
        let rb: refmut<int> = &mut p.b
        *ra = 7
        *rb = 8
    }
    print("p=%d,%d\n", p.a, p.b)

    if true {
        let rp: refmut<Pair> = &mut p
        if true {
            let q: ref<int> = &rp.b
            rp.a = 30
            print("q=%d a=%d\n", *q, rp.a)
        }
        let q2: refmut<int> = &mut rp.b
        *q2 = 40
    }
    print("p2=%d,%d\n", p.a, p.b)

    let sum: int = add_refs(&p.a, &p.b)
    print("sum=%d\n", sum)
    bump(&mut p.a)
    print("pa=%d\n", read(&p.a))

    let y: int = 5
    let z: int = 6
    if true {
        let ry: refmut<int> = &mut y
        let rz: ref<int> = &mut z
        *ry = *ry + 1
        print("yz=%d,%d\n", *ry, *rz)
    }
    print("end=%d,%d\n", y, z)
}
