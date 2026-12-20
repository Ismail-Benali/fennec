extern "C" func malloc(u64 n) -> ptr<void>;
extern "C" func realloc(ptr<void> p, u64 n) -> ptr<void>;
extern "C" func free(ptr<void> p);

struct I64Vec |>
    data: ptr<i64>
    len: i64
    cap: i64
<|

func vec_new() -> I64Vec |>
    return I64Vec{ data: null, len: 0, cap: 0 }
<|

func vec_reserve(ptr<I64Vec> v, i64 need) |>
    unsafe |>
        if v.cap >= need |> return <|
        let ncap: i64 = 8
        while ncap < need |> ncap = ncap * 2 <|
        let np: ptr<i64> = realloc(v.data as ptr<void>, (ncap as u64) * (sizeof(i64) as u64)) as ptr<i64>
        if np == null |> return <|
        v.data = np
        v.cap = ncap
    <|
<|

func vec_push(ptr<I64Vec> v, i64 value) |>
    unsafe |>
        vec_reserve(v, v.len + 1)
        if v.len >= v.cap |> return <|
        v.data[v.len] = value
        v.len = v.len + 1
    <|
<|

func vec_get(ptr<I64Vec> v, i64 idx) -> i64 |>
    unsafe |>
        if idx < 0 || idx >= v.len |> return 0 <|
        return v.data[idx]
    <|
<|

func vec_set(ptr<I64Vec> v, i64 idx, i64 value) -> bool |>
    unsafe |>
        if idx < 0 || idx >= v.len |> return false <|
        v.data[idx] = value
        return true
    <|
<|

func vec_pop(ptr<I64Vec> v) -> i64 |>
    unsafe |>
        if v.len <= 0 |> return 0 <|
        v.len = v.len - 1
        return v.data[v.len]
    <|
<|

func vec_clear(ptr<I64Vec> v) |>
    unsafe |>
        v.len = 0
    <|
<|

func vec_free(ptr<I64Vec> v) |>
    unsafe |>
        if v.data != null |> free(v.data as ptr<void>) <|
        v.data = null
        v.len = 0
        v.cap = 0
    <|
<|
