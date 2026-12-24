func main() {
    let p: ptr<u8> = null
    let s: string = ""
    unsafe { s = p as string }
    print("%d\n", len(s))
}
