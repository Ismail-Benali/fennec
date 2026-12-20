import lib.ring

func main() |>
    let r: ByteRing = ring_new()
    unsafe |>
        let i: i32 = 0
        while i < 256 |>
            ring_push(&r, (i % 251) as u8)
            i = i + 1
        <|
        let full: i32 = ring_len(&r)
        let avail: i32 = ring_free(&r)
        let added: bool = ring_push(&r, 9 as u8)
        print("full=%d free=%d add=%d\n", full, avail, added as i32)
        let first: u8 = ring_pop(&r)
        let second: u8 = ring_peek(&r)
        print("first=%d peek=%d len=%d\n", first as i32, second as i32, ring_len(&r))
        ring_clear(&r)
        print("cleared=%d\n", ring_len(&r))
        let pushed: bool = ring_push(&r, 65 as u8)
        let popped: u8 = ring_pop(&r)
        print("push=%d pop=%d\n", pushed as i32, popped as i32)
    <|
<|

