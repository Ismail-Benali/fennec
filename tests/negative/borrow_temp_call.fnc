func bump2(refmut<int> a, refmut<int> b) {
    *a = *a + 1
    *b = *b + 1
}

func main() {
    let x: int = 1
    bump2(&mut x, &mut x)
}
