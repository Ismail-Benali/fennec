import lib.string
import lib.vec
import lib.path
import lib.io

func main() -> int {
    unsafe {
        let s: String = string_from("hello")
        string_push_str(&s, " fennec")
        print("%s (%lld)\n", string_cstr(&s), string_len(&s))
        string_free(&s)
        let v: I64Vec = vec_new()
        vec_push(&v, 3)
        vec_push(&v, 4)
        vec_push(&v, 5)
        vec_set(&v, 1, 40)
        let popped: i64 = vec_pop(&v)
        print("%lld %lld %lld pop=%lld\n", vec_get(&v, 0), vec_get(&v, 1), vec_get(&v, 2), popped)
        vec_free(&v)
        let j: String = path_join("dir/sub", "file.txt")
        print("join=%s\n", string_cstr(&j))
        string_free(&j)
        let bn: String = path_basename("a/b/c.fnc")
        let dn: String = path_dirname("a/b/c.fnc")
        let ex: String = path_extension("a/b/c.fnc")
        print("base=%s dir=%s ext=%s\n", string_cstr(&bn), string_cstr(&dn), string_cstr(&ex))
        string_free(&bn)
        string_free(&dn)
        string_free(&ex)
    }
    let p: string = "tests/build/stdlib_io.txt"
    io_write(p, "one")
    io_append(p, " two")
    print("io=%d %s\n", io_exists(p) as int, io_read(p))
}
