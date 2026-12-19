import lib.map

func main() |>
    let m: Map = map_new()
    unsafe |>
        map_set(&m, "one", 1)
        map_set(&m, "two", 2)
        map_set(&m, "three", 3)
        map_set(&m, "two", 22)
        let i: i32 = 0
        let sum: i64 = 0
        while i < 30 |>
            let k: string = "k" + chr(97 + (i / 10)) + chr(97 + (i % 10))
            map_set(&m, k, i as i64)
            i = i + 1
        <|
        i = 0
        while i < 30 |>
            let k: string = "k" + chr(97 + (i / 10)) + chr(97 + (i % 10))
            sum = sum + map_get(&m, k)
            i = i + 1
        <|
        print("%lld %lld %lld\n", map_get(&m, "one"), map_get(&m, "two"), sum)
        print("%d %d\n", map_has(&m, "kac"), map_has(&m, "zzz"))
        print("%lld\n", m.len)
        map_free(&m)
    <|
<|
