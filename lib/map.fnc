extern "C" func malloc(u64 n) -> ptr<void>;
extern "C" func free(ptr<void> p);

struct MapEntry |> key: string; value: i64; used: bool <|
struct Map |> entries: ptr<MapEntry>; cap: i64; len: i64 <|

func map_hash(string s) -> i64 |>
    let h: u64 = 1469598103934665603
    let i: i64 = 0
    let n: i64 = len(s)
    while i < n |>
        h = (h ^ (s[i] as u64)) * 1099511628211
        i = i + 1
    <|
    return (h % 9007199254740991) as i64
<|

func map_new() -> Map |>
    return Map{ entries: null, cap: 0, len: 0 }
<|

func map_grow(ptr<Map> m) |>
    unsafe |>
        let ncap: i64 = 16
        if m.cap > 0 |> ncap = m.cap * 2 <|
        let ne: ptr<MapEntry> = malloc((ncap as u64) * sizeof(MapEntry)) as ptr<MapEntry>
        if ne == null |> return <|
        let i: i64 = 0
        while i < ncap |>
            ne[i] = MapEntry{ key: "", value: 0, used: false }
            i = i + 1
        <|
        let j: i64 = 0
        while j < m.cap |>
            if m.entries[j].used |>
                let idx: i64 = map_hash(m.entries[j].key) % ncap
                while ne[idx].used |> idx = (idx + 1) % ncap <|
                ne[idx] = MapEntry{ key: m.entries[j].key, value: m.entries[j].value, used: true }
            <|
            j = j + 1
        <|
        if m.entries != null |> free(m.entries as ptr<void>) <|
        m.entries = ne
        m.cap = ncap
    <|
<|

func map_set(ptr<Map> m, string key, i64 value) |>
    unsafe |>
        if m.cap == 0 || (m.len + 1) * 4 >= m.cap * 3 |> map_grow(m) <|
        if m.cap == 0 |> return <|
        let idx: i64 = map_hash(key) % m.cap
        while m.entries[idx].used |>
            if m.entries[idx].key == key |>
                m.entries[idx].value = value
                return
            <|
            idx = (idx + 1) % m.cap
        <|
        m.entries[idx] = MapEntry{ key: key, value: value, used: true }
        m.len = m.len + 1
    <|
<|

func map_get(ptr<Map> m, string key) -> i64 |>
    unsafe |>
        if m.cap == 0 |> return 0 <|
        let idx: i64 = map_hash(key) % m.cap
        while m.entries[idx].used |>
            if m.entries[idx].key == key |> return m.entries[idx].value <|
            idx = (idx + 1) % m.cap
        <|
        return 0
    <|
<|

func map_has(ptr<Map> m, string key) -> bool |>
    unsafe |>
        if m.cap == 0 |> return false <|
        let idx: i64 = map_hash(key) % m.cap
        while m.entries[idx].used |>
            if m.entries[idx].key == key |> return true <|
            idx = (idx + 1) % m.cap
        <|
        return false
    <|
<|

func map_free(ptr<Map> m) |>
    unsafe |>
        if m.entries != null |> free(m.entries as ptr<void>) <|
        m.entries = null
        m.cap = 0
        m.len = 0
    <|
<|
