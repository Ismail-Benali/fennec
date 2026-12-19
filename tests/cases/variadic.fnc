extern "C" func printf(string fmt, ...) -> i32;

func main() |>
    printf("%d %s\n", 7, "ok")
    printf("%d\n", printf("%s\n", "nested"))
<|
