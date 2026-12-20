section(".fennec_meta") interrupt func isr_like() |>
    print("isr ok\n")
<|

func main() |>
    isr_like()
<|
