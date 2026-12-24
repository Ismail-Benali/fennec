.section .text.asm_add, "ax", @progbits
.globl asm_add
.type asm_add, @function
asm_add:
    add a0, a0, a1
    ret
.size asm_add, .-asm_add
