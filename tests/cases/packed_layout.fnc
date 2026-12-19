struct packed Tiny |> a: u8; b: u32 <|
struct Plain |> a: u8; b: u32 <|
struct Node |> value: i32; next: ptr<Node> <|

func main() |>
    print("%llu\n", sizeof(Tiny))
    print("%llu\n", sizeof(Plain))
    print("%llu\n", offsetof(Plain, b))
    print("%llu\n", sizeof(Node))
    let t: Tiny = Tiny{ a: 1, b: 2 }
    print("%d\n", t.b)
<|
