struct Point {
    x: int,
    y: int
}

struct Line {
    a: Point,
    b: Point
}

struct Bundle {
    pts: array<Point, 2>,
    tag: int
}

func next(int i) -> Result<Point, int> {
    if i < 0 {
        return Err(-i)
    }
    if i >= 3 {
        return Err(100 + i)
    }
    return Ok(Point{ x: i * 10, y: 1 })
}

func pair_sum(Point p) -> int {
    return p.x + p.y
}

func main() -> int {
    let line: Line = Line{
        a: Point{ x: 3, y: 4 },
        b: Point{ x: 10, y: 20 }
    }
    let Line { a: Point { x: ax, y: ay }, b: Point { x: bx, y: by } } = line
    print("line=%d,%d,%d,%d sum=%d\n", ax, ay, bx, by, pair_sum(line.a) + pair_sum(line.b))

    let bundle: Bundle = Bundle{
        pts: [Point{ x: 7, y: 8 }, Point{ x: 9, y: 10 }],
        tag: 5
    }
    let Bundle { pts: [first, Point { x: px, y: _ }], tag } = bundle
    print("bundle=%d,%d,%d first=%d\n", first.x, first.y, px, tag)

    let arr: array<int, 2> = [11, 22]
    let [left, right]: array<int, 2> = arr
    print("arr=%d,%d\n", left, right)

    let Point { x, y: renamed } = Point{ x: 2, y: 40 }
    print("rename=%d,%d\n", x, renamed)

    let _ = pair_sum(Point{ x: 1, y: 1 })

    let i: int = 0
    while let Ok(Point { x: wx, y: wy }) = next(i) {
        print("while=%d,%d\n", wx, wy)
        i = i + 1
    }

    let checked: Result<Point, int> = next(2)
    if let Ok(Point { x: ix, y: iy }) = checked {
        print("iflet=%d,%d\n", ix, iy)
    } else {
        print("iflet=err\n")
    }

    match next(5) {
        Ok(Point { x: mx, y: my }) => print("match_ok=%d,%d\n", mx, my)
        Err(code) => print("match_err=%d\n", code)
    }

    let fourth: Point = Point{ x: 30, y: 31 }
    let Line { a: Point { x: _, y: only_y }, b: Point { x: second_x, y: _ } } = Line{ a: fourth, b: line.b }
    print("wild=%d,%d\n", only_y, second_x)
    return 0
}
