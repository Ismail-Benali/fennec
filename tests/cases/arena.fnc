extern "C" func malloc(u64 n) -> ptr<void>;
extern "C" func free(ptr<void> p);
global live: i64 = 0;
func my_alloc(u64 n) -> ptr<void> {
    live = live + 1
    return malloc(n)
}
func my_free(ptr<void> p) {
    live = live - 1
    free(p)
}
func make() -> int {
    arena {
        let s: string = "early" + " return"
        print("%s\n", s)
        return 7
    }
}
func main() -> int {
    set_allocator(my_alloc, my_free)
    let before: i64 = live
    arena {
        let s: string = "arena" + " value"
        print("%s\n", s)
    }
    print("balanced=%d\n", (live == before) as int)
    let x: int = make()
    print("x=%d balanced2=%d\n", x, (live == before) as int)
}
