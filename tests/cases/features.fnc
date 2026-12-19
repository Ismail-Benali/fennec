struct Point |> x: int; y: int <|

enum Color |> Red, Green, Blue <|

func describe(Color c) -> string |>
    let s: string = "other"
    match c |>
        Color.Red => |> s = "red" <|
        Color.Green => |> s = "green" <|
        Color.Blue => |> s = "blue" <|
    <|
    return s
<|

func with_defer() -> void |>
    print("start\n")
    defer print("cleanup\n")
    print("work\n")
<|

func add_defer(int a, int b) -> int |>
    defer print("done\n")
    return a + b
<|

func main() -> int |>
    let p: Point = Point{ x: 3, y: 4 }
    print("p=(%d,%d)\n", p.x, p.y)
    p.x = p.x + 1
    print("p.x=%d\n", p.x)

    print("%s %s %s\n", describe(Color.Red), describe(Color.Green), describe(Color.Blue))

    let nums: array<int, 5> = [10, 20, 30, 40, 50]
    print("len=%d\n", len(nums))
    print("%d %d\n", nums[0], nums[4])
    nums[1] = 99
    print("%d\n", nums[1])

    let s: slice<int> = nums[1..4]
    print("slen=%d\n", len(s))
    print("%d %d %d\n", s[0], s[1], s[2])
    s[0] = 7
    print("nums[1]=%d\n", nums[1])

    with_defer()

    print("sum=%d\n", add_defer(3, 4))

    print("%s %s\n", hex("AB"), b64("hi"))
    print("%d %s\n", ord("A"), chr(66))
<|
