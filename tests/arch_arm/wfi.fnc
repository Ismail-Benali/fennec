import lib.arch_arm

func main() |>
    arm_disable_interrupts()
    arm_nop()
    arm_wfi()
    arm_enable_interrupts()
    arm_nop()
<|
