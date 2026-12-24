.syntax unified
.thumb
.section .text.asm_add, "ax", %progbits
.global asm_add
.type asm_add, %function
.thumb_func
asm_add:
    adds r0, r0, r1
    bx lr
.size asm_add, .-asm_add
