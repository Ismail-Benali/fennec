extern "C" func printf(string fmt, ...) -> i32;

func main() |>
    printf("%d\n", "text")
<|
