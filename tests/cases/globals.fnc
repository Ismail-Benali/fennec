global counter: i32 = 0
global label: string = "start"
func bump() |> counter = counter + 1 <|
func main() |>
    print("%d %s\n", counter, label)
    bump()
    bump()
    counter = counter + 10
    label = "done"
    print("%d %s\n", counter, label)
<|
