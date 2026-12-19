	.file	"casts.c"
	.text
.lcomm __fennec_mem_head,8,8
	.def	__fennec_mem_release;	.scl	3;	.type	32;	.endef
	.seh_proc	__fennec_mem_release
__fennec_mem_release:
	pushq	%rbp
	.seh_pushreg	%rbp
	movq	%rsp, %rbp
	.seh_setframe	%rbp, 0
	subq	$48, %rsp
	.seh_stackalloc	48
	.seh_endprologue
	movq	__fennec_mem_head(%rip), %rax
	movq	%rax, -8(%rbp)
	jmp	.L2
.L3:
	movq	-8(%rbp), %rax
	movq	8(%rax), %rax
	movq	%rax, -16(%rbp)
	movq	-8(%rbp), %rax
	movq	(%rax), %rax
	movq	%rax, %rcx
	call	free
	movq	-8(%rbp), %rax
	movq	%rax, %rcx
	call	free
	movq	-16(%rbp), %rax
	movq	%rax, -8(%rbp)
.L2:
	cmpq	$0, -8(%rbp)
	jne	.L3
	movq	$0, __fennec_mem_head(%rip)
	nop
	addq	$48, %rsp
	popq	%rbp
	ret
	.seh_endproc
	.section .rdata,"dr"
.LC0:
	.ascii "fennec: out of memory\12\0"
	.text
	.def	__fennec_alloc;	.scl	3;	.type	32;	.endef
	.seh_proc	__fennec_alloc
__fennec_alloc:
	pushq	%rbp
	.seh_pushreg	%rbp
	movq	%rsp, %rbp
	.seh_setframe	%rbp, 0
	subq	$48, %rsp
	.seh_stackalloc	48
	.seh_endprologue
	movq	%rcx, 16(%rbp)
	cmpq	$0, 16(%rbp)
	jne	.L5
	movq	$1, 16(%rbp)
.L5:
	movq	16(%rbp), %rax
	movq	%rax, %rcx
	call	malloc
	movq	%rax, -8(%rbp)
	cmpq	$0, -8(%rbp)
	jne	.L6
	movl	$2, %ecx
	movq	__imp___acrt_iob_func(%rip), %rax
	call	*%rax
	movq	%rax, %rdx
	leaq	.LC0(%rip), %rax
	movq	%rdx, %r9
	movl	$22, %r8d
	movl	$1, %edx
	movq	%rax, %rcx
	call	fwrite
	movl	$1, %ecx
	call	exit
.L6:
	movl	$16, %ecx
	call	malloc
	movq	%rax, -16(%rbp)
	cmpq	$0, -16(%rbp)
	jne	.L7
	movl	$2, %ecx
	movq	__imp___acrt_iob_func(%rip), %rax
	call	*%rax
	movq	%rax, %rdx
	leaq	.LC0(%rip), %rax
	movq	%rdx, %r9
	movl	$22, %r8d
	movl	$1, %edx
	movq	%rax, %rcx
	call	fwrite
	movl	$1, %ecx
	call	exit
.L7:
	movq	-16(%rbp), %rax
	movq	-8(%rbp), %rdx
	movq	%rdx, (%rax)
	movq	__fennec_mem_head(%rip), %rdx
	movq	-16(%rbp), %rax
	movq	%rdx, 8(%rax)
	movq	-16(%rbp), %rax
	movq	%rax, __fennec_mem_head(%rip)
	movq	-8(%rbp), %rax
	addq	$48, %rsp
	popq	%rbp
	ret
	.seh_endproc
	.def	__fennec_str_concat;	.scl	3;	.type	32;	.endef
	.seh_proc	__fennec_str_concat
__fennec_str_concat:
	pushq	%rbp
	.seh_pushreg	%rbp
	movq	%rsp, %rbp
	.seh_setframe	%rbp, 0
	subq	$64, %rsp
	.seh_stackalloc	64
	.seh_endprologue
	movq	%rcx, 16(%rbp)
	movq	%rdx, 24(%rbp)
	movq	16(%rbp), %rax
	movq	%rax, %rcx
	call	strlen
	movq	%rax, -8(%rbp)
	movq	24(%rbp), %rax
	movq	%rax, %rcx
	call	strlen
	movq	%rax, -16(%rbp)
	movq	-8(%rbp), %rdx
	movq	-16(%rbp), %rax
	addq	%rdx, %rax
	addq	$1, %rax
	movq	%rax, %rcx
	call	__fennec_alloc
	movq	%rax, -24(%rbp)
	movq	-8(%rbp), %rcx
	movq	16(%rbp), %rdx
	movq	-24(%rbp), %rax
	movq	%rcx, %r8
	movq	%rax, %rcx
	call	memcpy
	movq	-16(%rbp), %rax
	leaq	1(%rax), %r8
	movq	-24(%rbp), %rdx
	movq	-8(%rbp), %rax
	leaq	(%rdx,%rax), %rcx
	movq	24(%rbp), %rax
	movq	%rax, %rdx
	call	memcpy
	movq	-24(%rbp), %rax
	addq	$64, %rsp
	popq	%rbp
	ret
	.seh_endproc
	.section .rdata,"dr"
.LC1:
	.ascii "fennec: %s at line %d\12\0"
	.text
	.def	__fennec_runtime_error;	.scl	3;	.type	32;	.endef
	.seh_proc	__fennec_runtime_error
__fennec_runtime_error:
	pushq	%rbp
	.seh_pushreg	%rbp
	movq	%rsp, %rbp
	.seh_setframe	%rbp, 0
	subq	$32, %rsp
	.seh_stackalloc	32
	.seh_endprologue
	movq	%rcx, 16(%rbp)
	movl	%edx, 24(%rbp)
	movl	$2, %ecx
	movq	__imp___acrt_iob_func(%rip), %rax
	call	*%rax
	movq	%rax, %rcx
	movl	24(%rbp), %r8d
	movq	16(%rbp), %rdx
	leaq	.LC1(%rip), %rax
	movl	%r8d, %r9d
	movq	%rdx, %r8
	movq	%rax, %rdx
	call	fprintf
	movl	$1, %ecx
	call	exit
	nop
	.seh_endproc
	.section .rdata,"dr"
	.align 8
.LC2:
	.ascii "fennec: index %d out of bounds [0,%d) at line %d\12\0"
	.text
	.def	__fennec_index;	.scl	3;	.type	32;	.endef
	.seh_proc	__fennec_index
__fennec_index:
	pushq	%rbp
	.seh_pushreg	%rbp
	movq	%rsp, %rbp
	.seh_setframe	%rbp, 0
	subq	$48, %rsp
	.seh_stackalloc	48
	.seh_endprologue
	movl	%ecx, 16(%rbp)
	movl	%edx, 24(%rbp)
	movl	%r8d, 32(%rbp)
	cmpl	$0, 16(%rbp)
	js	.L13
	movl	16(%rbp), %eax
	cmpl	24(%rbp), %eax
	jl	.L14
.L13:
	movl	$2, %ecx
	movq	__imp___acrt_iob_func(%rip), %rax
	call	*%rax
	movq	%rax, %rcx
	movl	24(%rbp), %r9d
	movl	16(%rbp), %r8d
	leaq	.LC2(%rip), %rax
	movl	32(%rbp), %edx
	movl	%edx, 32(%rsp)
	movq	%rax, %rdx
	call	fprintf
	movl	$1, %ecx
	call	exit
.L14:
	movl	16(%rbp), %eax
	addq	$48, %rsp
	popq	%rbp
	ret
	.seh_endproc
	.def	__fennec_slice_index;	.scl	3;	.type	32;	.endef
	.seh_proc	__fennec_slice_index
__fennec_slice_index:
	pushq	%rbp
	.seh_pushreg	%rbp
	pushq	%rbx
	.seh_pushreg	%rbx
	subq	$72, %rsp
	.seh_stackalloc	72
	leaq	64(%rsp), %rbp
	.seh_setframe	%rbp, 64
	.seh_endprologue
	movq	%rcx, %rbx
	movq	(%rbx), %rcx
	movq	8(%rbx), %rbx
	movq	%rcx, -16(%rbp)
	movq	%rbx, -8(%rbp)
	movl	%edx, 40(%rbp)
	movq	%r8, 48(%rbp)
	movl	%r9d, 56(%rbp)
	cmpl	$0, 40(%rbp)
	js	.L17
	movl	-8(%rbp), %eax
	cmpl	%eax, 40(%rbp)
	jl	.L18
.L17:
	movl	-8(%rbp), %ebx
	movl	$2, %ecx
	movq	__imp___acrt_iob_func(%rip), %rax
	call	*%rax
	movq	%rax, %rcx
	movl	40(%rbp), %r8d
	leaq	.LC2(%rip), %rax
	movl	56(%rbp), %edx
	movl	%edx, 32(%rsp)
	movl	%ebx, %r9d
	movq	%rax, %rdx
	call	fprintf
	movl	$1, %ecx
	call	exit
.L18:
	movq	-16(%rbp), %rdx
	movl	40(%rbp), %eax
	cltq
	imulq	48(%rbp), %rax
	addq	%rdx, %rax
	addq	$72, %rsp
	popq	%rbx
	popq	%rbp
	ret
	.seh_endproc
	.section .rdata,"dr"
	.align 8
.LC3:
	.ascii "fennec: bad slice [%d,%d) of length %d at line %d\12\0"
	.text
	.def	__fennec_slice_view;	.scl	3;	.type	32;	.endef
	.seh_proc	__fennec_slice_view
__fennec_slice_view:
	pushq	%rbp
	.seh_pushreg	%rbp
	pushq	%rbx
	.seh_pushreg	%rbx
	subq	$88, %rsp
	.seh_stackalloc	88
	leaq	80(%rsp), %rbp
	.seh_setframe	%rbp, 80
	.seh_endprologue
	movq	%rcx, 32(%rbp)
	movq	%rdx, %rbx
	movq	(%rbx), %rax
	movq	8(%rbx), %rdx
	movq	%rax, -32(%rbp)
	movq	%rdx, -24(%rbp)
	movl	%r8d, 48(%rbp)
	movl	%r9d, 56(%rbp)
	cmpl	$0, 48(%rbp)
	js	.L21
	movl	56(%rbp), %eax
	cmpl	48(%rbp), %eax
	jl	.L21
	movl	-24(%rbp), %eax
	cmpl	%eax, 56(%rbp)
	jle	.L22
.L21:
	movl	-24(%rbp), %ebx
	movl	$2, %ecx
	movq	__imp___acrt_iob_func(%rip), %rax
	call	*%rax
	movq	%rax, %rcx
	movl	56(%rbp), %r9d
	movl	48(%rbp), %r8d
	leaq	.LC3(%rip), %rax
	movl	72(%rbp), %edx
	movl	%edx, 40(%rsp)
	movl	%ebx, 32(%rsp)
	movq	%rax, %rdx
	call	fprintf
	movl	$1, %ecx
	call	exit
.L22:
	movq	-32(%rbp), %rdx
	movl	48(%rbp), %eax
	cltq
	imulq	64(%rbp), %rax
	addq	%rdx, %rax
	movq	%rax, -16(%rbp)
	movl	56(%rbp), %eax
	subl	48(%rbp), %eax
	movl	%eax, -8(%rbp)
	movq	32(%rbp), %rcx
	movq	-16(%rbp), %rax
	movq	-8(%rbp), %rdx
	movq	%rax, (%rcx)
	movq	%rdx, 8(%rcx)
	movq	32(%rbp), %rax
	addq	$88, %rsp
	popq	%rbx
	popq	%rbp
	ret
	.seh_endproc
	.def	__fennec_ord;	.scl	3;	.type	32;	.endef
	.seh_proc	__fennec_ord
__fennec_ord:
	pushq	%rbp
	.seh_pushreg	%rbp
	movq	%rsp, %rbp
	.seh_setframe	%rbp, 0
	.seh_endprologue
	movq	%rcx, 16(%rbp)
	movq	16(%rbp), %rax
	movzbl	(%rax), %eax
	movzbl	%al, %eax
	popq	%rbp
	ret
	.seh_endproc
	.def	__fennec_chr;	.scl	3;	.type	32;	.endef
	.seh_proc	__fennec_chr
__fennec_chr:
	pushq	%rbp
	.seh_pushreg	%rbp
	movq	%rsp, %rbp
	.seh_setframe	%rbp, 0
	subq	$48, %rsp
	.seh_stackalloc	48
	.seh_endprologue
	movl	%ecx, 16(%rbp)
	movl	$2, %ecx
	call	__fennec_alloc
	movq	%rax, -8(%rbp)
	movl	16(%rbp), %eax
	movl	%eax, %edx
	movq	-8(%rbp), %rax
	movb	%dl, (%rax)
	movq	-8(%rbp), %rax
	addq	$1, %rax
	movb	$0, (%rax)
	movq	-8(%rbp), %rax
	addq	$48, %rsp
	popq	%rbp
	ret
	.seh_endproc
	.def	__fennec_hex;	.scl	3;	.type	32;	.endef
	.seh_proc	__fennec_hex
__fennec_hex:
	pushq	%rbp
	.seh_pushreg	%rbp
	movq	%rsp, %rbp
	.seh_setframe	%rbp, 0
	subq	$64, %rsp
	.seh_stackalloc	64
	.seh_endprologue
	movq	%rcx, 16(%rbp)
	movq	16(%rbp), %rax
	movq	%rax, %rcx
	call	strlen
	movq	%rax, -16(%rbp)
	movq	-16(%rbp), %rax
	addq	%rax, %rax
	addq	$1, %rax
	movq	%rax, %rcx
	call	__fennec_alloc
	movq	%rax, -24(%rbp)
	movq	$0, -8(%rbp)
	jmp	.L29
.L30:
	movq	16(%rbp), %rdx
	movq	-8(%rbp), %rax
	addq	%rdx, %rax
	movzbl	(%rax), %eax
	movb	%al, -25(%rbp)
	movzbl	-25(%rbp), %eax
	shrb	$4, %al
	movzbl	%al, %eax
	movq	-8(%rbp), %rdx
	leaq	(%rdx,%rdx), %rcx
	movq	-24(%rbp), %rdx
	addq	%rcx, %rdx
	cltq
	leaq	d.0(%rip), %rcx
	movzbl	(%rax,%rcx), %eax
	movb	%al, (%rdx)
	movzbl	-25(%rbp), %eax
	andl	$15, %eax
	movl	%eax, %ecx
	movq	-8(%rbp), %rax
	addq	%rax, %rax
	leaq	1(%rax), %rdx
	movq	-24(%rbp), %rax
	addq	%rax, %rdx
	movslq	%ecx, %rax
	leaq	d.0(%rip), %rcx
	movzbl	(%rax,%rcx), %eax
	movb	%al, (%rdx)
	addq	$1, -8(%rbp)
.L29:
	movq	-8(%rbp), %rax
	cmpq	-16(%rbp), %rax
	jb	.L30
	movq	-16(%rbp), %rax
	leaq	(%rax,%rax), %rdx
	movq	-24(%rbp), %rax
	addq	%rdx, %rax
	movb	$0, (%rax)
	movq	-24(%rbp), %rax
	addq	$64, %rsp
	popq	%rbp
	ret
	.seh_endproc
	.def	__fennec_hexval;	.scl	3;	.type	32;	.endef
	.seh_proc	__fennec_hexval
__fennec_hexval:
	pushq	%rbp
	.seh_pushreg	%rbp
	movq	%rsp, %rbp
	.seh_setframe	%rbp, 0
	.seh_endprologue
	movb	%cl, 16(%rbp)
	cmpb	$47, 16(%rbp)
	jle	.L33
	cmpb	$57, 16(%rbp)
	jg	.L33
	movsbl	16(%rbp), %eax
	subl	$48, %eax
	jmp	.L34
.L33:
	cmpb	$96, 16(%rbp)
	jle	.L35
	cmpb	$102, 16(%rbp)
	jg	.L35
	movsbl	16(%rbp), %eax
	subl	$87, %eax
	jmp	.L34
.L35:
	cmpb	$64, 16(%rbp)
	jle	.L36
	cmpb	$70, 16(%rbp)
	jg	.L36
	movsbl	16(%rbp), %eax
	subl	$55, %eax
	jmp	.L34
.L36:
	movl	$0, %eax
.L34:
	popq	%rbp
	ret
	.seh_endproc
	.def	__fennec_unhex;	.scl	3;	.type	32;	.endef
	.seh_proc	__fennec_unhex
__fennec_unhex:
	pushq	%rbp
	.seh_pushreg	%rbp
	pushq	%rbx
	.seh_pushreg	%rbx
	subq	$72, %rsp
	.seh_stackalloc	72
	leaq	64(%rsp), %rbp
	.seh_setframe	%rbp, 64
	.seh_endprologue
	movq	%rcx, 32(%rbp)
	movq	32(%rbp), %rax
	movq	%rax, %rcx
	call	strlen
	movq	%rax, -24(%rbp)
	movq	$0, -16(%rbp)
	movq	-24(%rbp), %rax
	shrq	%rax
	addq	$1, %rax
	movq	%rax, %rcx
	call	__fennec_alloc
	movq	%rax, -32(%rbp)
	movq	$0, -8(%rbp)
	jmp	.L38
.L39:
	movq	32(%rbp), %rdx
	movq	-8(%rbp), %rax
	addq	%rdx, %rax
	movzbl	(%rax), %eax
	movsbl	%al, %eax
	movl	%eax, %ecx
	call	__fennec_hexval
	sall	$4, %eax
	movl	%eax, %ebx
	movq	-8(%rbp), %rax
	leaq	1(%rax), %rdx
	movq	32(%rbp), %rax
	addq	%rdx, %rax
	movzbl	(%rax), %eax
	movsbl	%al, %eax
	movl	%eax, %ecx
	call	__fennec_hexval
	movl	%eax, %ecx
	movq	-16(%rbp), %rax
	leaq	1(%rax), %rdx
	movq	%rdx, -16(%rbp)
	movq	-32(%rbp), %rdx
	addq	%rdx, %rax
	orl	%ecx, %ebx
	movl	%ebx, %edx
	movb	%dl, (%rax)
	addq	$2, -8(%rbp)
.L38:
	movq	-8(%rbp), %rax
	addq	$1, %rax
	cmpq	-24(%rbp), %rax
	jb	.L39
	movq	-32(%rbp), %rdx
	movq	-16(%rbp), %rax
	addq	%rdx, %rax
	movb	$0, (%rax)
	movq	-32(%rbp), %rax
	addq	$72, %rsp
	popq	%rbx
	popq	%rbp
	ret
	.seh_endproc
	.section .rdata,"dr"
	.align 32
__fennec_b64tab:
	.ascii "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/\0"
	.text
	.def	__fennec_b64;	.scl	3;	.type	32;	.endef
	.seh_proc	__fennec_b64
__fennec_b64:
	pushq	%rbp
	.seh_pushreg	%rbp
	movq	%rsp, %rbp
	.seh_setframe	%rbp, 0
	subq	$96, %rsp
	.seh_stackalloc	96
	.seh_endprologue
	movq	%rcx, 16(%rbp)
	movq	16(%rbp), %rax
	movq	%rax, %rcx
	call	strlen
	movq	%rax, -32(%rbp)
	movq	$0, -8(%rbp)
	movq	$0, -16(%rbp)
	movq	-32(%rbp), %rax
	addq	$2, %rax
	movabsq	$-6148914691236517205, %rdx
	mulq	%rdx
	movq	%rdx, %rax
	shrq	%rax
	salq	$2, %rax
	addq	$1, %rax
	movq	%rax, %rcx
	call	__fennec_alloc
	movq	%rax, -40(%rbp)
	jmp	.L42
.L51:
	movq	-32(%rbp), %rax
	subq	-8(%rbp), %rax
	movq	%rax, -48(%rbp)
	movq	16(%rbp), %rdx
	movq	-8(%rbp), %rax
	addq	%rdx, %rax
	movzbl	(%rax), %eax
	movzbl	%al, %eax
	movl	%eax, -52(%rbp)
	cmpq	$1, -48(%rbp)
	jbe	.L43
	movq	-8(%rbp), %rax
	leaq	1(%rax), %rdx
	movq	16(%rbp), %rax
	addq	%rdx, %rax
	movzbl	(%rax), %eax
	movzbl	%al, %eax
	movl	%eax, -20(%rbp)
	jmp	.L44
.L43:
	movl	$0, -20(%rbp)
.L44:
	cmpq	$2, -48(%rbp)
	jbe	.L45
	movq	-8(%rbp), %rax
	leaq	2(%rax), %rdx
	movq	16(%rbp), %rax
	addq	%rdx, %rax
	movzbl	(%rax), %eax
	movzbl	%al, %eax
	movl	%eax, -24(%rbp)
	jmp	.L46
.L45:
	movl	$0, -24(%rbp)
.L46:
	movl	-52(%rbp), %eax
	shrl	$2, %eax
	andl	$63, %eax
	movl	%eax, %ecx
	movq	-16(%rbp), %rax
	leaq	1(%rax), %rdx
	movq	%rdx, -16(%rbp)
	movq	-40(%rbp), %rdx
	addq	%rax, %rdx
	movl	%ecx, %ecx
	leaq	__fennec_b64tab(%rip), %rax
	movzbl	(%rcx,%rax), %eax
	movb	%al, (%rdx)
	movl	-52(%rbp), %eax
	sall	$4, %eax
	andl	$48, %eax
	movl	%eax, %edx
	movl	-20(%rbp), %eax
	shrl	$4, %eax
	movl	%edx, %ecx
	orl	%eax, %ecx
	movq	-16(%rbp), %rax
	leaq	1(%rax), %rdx
	movq	%rdx, -16(%rbp)
	movq	-40(%rbp), %rdx
	addq	%rax, %rdx
	movl	%ecx, %ecx
	leaq	__fennec_b64tab(%rip), %rax
	movzbl	(%rcx,%rax), %eax
	movb	%al, (%rdx)
	cmpq	$1, -48(%rbp)
	jbe	.L47
	movl	-20(%rbp), %eax
	sall	$2, %eax
	andl	$60, %eax
	movl	%eax, %edx
	movl	-24(%rbp), %eax
	shrl	$6, %eax
	orl	%edx, %eax
	movl	%eax, %edx
	leaq	__fennec_b64tab(%rip), %rax
	movzbl	(%rdx,%rax), %edx
	jmp	.L48
.L47:
	movl	$61, %edx
.L48:
	movq	-16(%rbp), %rax
	leaq	1(%rax), %rcx
	movq	%rcx, -16(%rbp)
	movq	-40(%rbp), %rcx
	addq	%rcx, %rax
	movb	%dl, (%rax)
	cmpq	$2, -48(%rbp)
	jbe	.L49
	movl	-24(%rbp), %eax
	andl	$63, %eax
	movl	%eax, %edx
	leaq	__fennec_b64tab(%rip), %rax
	movzbl	(%rdx,%rax), %edx
	jmp	.L50
.L49:
	movl	$61, %edx
.L50:
	movq	-16(%rbp), %rax
	leaq	1(%rax), %rcx
	movq	%rcx, -16(%rbp)
	movq	-40(%rbp), %rcx
	addq	%rcx, %rax
	movb	%dl, (%rax)
	addq	$3, -8(%rbp)
.L42:
	movq	-8(%rbp), %rax
	cmpq	-32(%rbp), %rax
	jb	.L51
	movq	-40(%rbp), %rdx
	movq	-16(%rbp), %rax
	addq	%rdx, %rax
	movb	$0, (%rax)
	movq	-40(%rbp), %rax
	addq	$96, %rsp
	popq	%rbp
	ret
	.seh_endproc
	.def	__fennec_b64val;	.scl	3;	.type	32;	.endef
	.seh_proc	__fennec_b64val
__fennec_b64val:
	pushq	%rbp
	.seh_pushreg	%rbp
	movq	%rsp, %rbp
	.seh_setframe	%rbp, 0
	.seh_endprologue
	movb	%cl, 16(%rbp)
	cmpb	$64, 16(%rbp)
	jle	.L54
	cmpb	$90, 16(%rbp)
	jg	.L54
	movsbl	16(%rbp), %eax
	subl	$65, %eax
	jmp	.L55
.L54:
	cmpb	$96, 16(%rbp)
	jle	.L56
	cmpb	$122, 16(%rbp)
	jg	.L56
	movsbl	16(%rbp), %eax
	subl	$71, %eax
	jmp	.L55
.L56:
	cmpb	$47, 16(%rbp)
	jle	.L57
	cmpb	$57, 16(%rbp)
	jg	.L57
	movsbl	16(%rbp), %eax
	addl	$4, %eax
	jmp	.L55
.L57:
	cmpb	$43, 16(%rbp)
	jne	.L58
	movl	$62, %eax
	jmp	.L55
.L58:
	cmpb	$47, 16(%rbp)
	jne	.L59
	movl	$63, %eax
	jmp	.L55
.L59:
	movl	$-1, %eax
.L55:
	popq	%rbp
	ret
	.seh_endproc
	.def	__fennec_unb64;	.scl	3;	.type	32;	.endef
	.seh_proc	__fennec_unb64
__fennec_unb64:
	pushq	%rbp
	.seh_pushreg	%rbp
	movq	%rsp, %rbp
	.seh_setframe	%rbp, 0
	subq	$96, %rsp
	.seh_stackalloc	96
	.seh_endprologue
	movq	%rcx, 16(%rbp)
	movq	16(%rbp), %rax
	movq	%rax, %rcx
	call	strlen
	movq	%rax, -32(%rbp)
	movq	$0, -16(%rbp)
	movq	-32(%rbp), %rax
	shrq	$2, %rax
	leaq	1(%rax), %rdx
	movq	%rdx, %rax
	addq	%rax, %rax
	addq	%rdx, %rax
	movq	%rax, %rcx
	call	__fennec_alloc
	movq	%rax, -40(%rbp)
	movl	$0, -20(%rbp)
	movq	$0, -8(%rbp)
	jmp	.L61
.L66:
	movq	16(%rbp), %rdx
	movq	-8(%rbp), %rax
	addq	%rdx, %rax
	movzbl	(%rax), %eax
	movb	%al, -41(%rbp)
	cmpb	$61, -41(%rbp)
	je	.L70
	movsbl	-41(%rbp), %eax
	movl	%eax, %ecx
	call	__fennec_b64val
	movl	%eax, -48(%rbp)
	cmpl	$0, -48(%rbp)
	js	.L71
	movl	-20(%rbp), %eax
	leal	1(%rax), %edx
	movl	%edx, -20(%rbp)
	cltq
	movl	-48(%rbp), %edx
	movl	%edx, -64(%rbp,%rax,4)
	cmpl	$4, -20(%rbp)
	jne	.L65
	movl	-64(%rbp), %eax
	leal	0(,%rax,4), %ecx
	movl	-60(%rbp), %eax
	sarl	$4, %eax
	movl	%eax, %r8d
	movq	-16(%rbp), %rax
	leaq	1(%rax), %rdx
	movq	%rdx, -16(%rbp)
	movq	-40(%rbp), %rdx
	addq	%rdx, %rax
	orl	%r8d, %ecx
	movl	%ecx, %edx
	movb	%dl, (%rax)
	movl	-60(%rbp), %eax
	sall	$4, %eax
	movl	%eax, %ecx
	movl	-56(%rbp), %eax
	sarl	$2, %eax
	movl	%eax, %r8d
	movq	-16(%rbp), %rax
	leaq	1(%rax), %rdx
	movq	%rdx, -16(%rbp)
	movq	-40(%rbp), %rdx
	addq	%rdx, %rax
	orl	%r8d, %ecx
	movl	%ecx, %edx
	movb	%dl, (%rax)
	movl	-56(%rbp), %eax
	sall	$6, %eax
	movl	%eax, %ecx
	movl	-52(%rbp), %eax
	movl	%eax, %r8d
	movq	-16(%rbp), %rax
	leaq	1(%rax), %rdx
	movq	%rdx, -16(%rbp)
	movq	-40(%rbp), %rdx
	addq	%rdx, %rax
	orl	%r8d, %ecx
	movl	%ecx, %edx
	movb	%dl, (%rax)
	movl	$0, -20(%rbp)
	jmp	.L65
.L71:
	nop
.L65:
	addq	$1, -8(%rbp)
.L61:
	movq	-8(%rbp), %rax
	cmpq	-32(%rbp), %rax
	jb	.L66
	jmp	.L63
.L70:
	nop
.L63:
	cmpl	$2, -20(%rbp)
	jne	.L67
	movl	-64(%rbp), %eax
	leal	0(,%rax,4), %ecx
	movl	-60(%rbp), %eax
	sarl	$4, %eax
	movl	%eax, %r8d
	movq	-16(%rbp), %rax
	leaq	1(%rax), %rdx
	movq	%rdx, -16(%rbp)
	movq	-40(%rbp), %rdx
	addq	%rdx, %rax
	orl	%r8d, %ecx
	movl	%ecx, %edx
	movb	%dl, (%rax)
	jmp	.L68
.L67:
	cmpl	$3, -20(%rbp)
	jne	.L68
	movl	-64(%rbp), %eax
	leal	0(,%rax,4), %ecx
	movl	-60(%rbp), %eax
	sarl	$4, %eax
	movl	%eax, %r8d
	movq	-16(%rbp), %rax
	leaq	1(%rax), %rdx
	movq	%rdx, -16(%rbp)
	movq	-40(%rbp), %rdx
	addq	%rdx, %rax
	orl	%r8d, %ecx
	movl	%ecx, %edx
	movb	%dl, (%rax)
	movl	-60(%rbp), %eax
	sall	$4, %eax
	movl	%eax, %ecx
	movl	-56(%rbp), %eax
	sarl	$2, %eax
	movl	%eax, %r8d
	movq	-16(%rbp), %rax
	leaq	1(%rax), %rdx
	movq	%rdx, -16(%rbp)
	movq	-40(%rbp), %rdx
	addq	%rdx, %rax
	orl	%r8d, %ecx
	movl	%ecx, %edx
	movb	%dl, (%rax)
.L68:
	movq	-40(%rbp), %rdx
	movq	-16(%rbp), %rax
	addq	%rdx, %rax
	movb	$0, (%rax)
	movq	-40(%rbp), %rax
	addq	$96, %rsp
	popq	%rbp
	ret
	.seh_endproc
	.def	__fennec_runtime_init;	.scl	3;	.type	32;	.endef
	.seh_proc	__fennec_runtime_init
__fennec_runtime_init:
	pushq	%rbp
	.seh_pushreg	%rbp
	movq	%rsp, %rbp
	.seh_setframe	%rbp, 0
	subq	$32, %rsp
	.seh_stackalloc	32
	.seh_endprologue
	leaq	__fennec_mem_release(%rip), %rax
	movq	%rax, %rcx
	call	atexit
	nop
	addq	$32, %rsp
	popq	%rbp
	ret
	.seh_endproc
	.section .rdata,"dr"
.LC4:
	.ascii "%d %d\12\0"
.LC6:
	.ascii "%d\12\0"
	.text
	.globl	main
	.def	main;	.scl	2;	.type	32;	.endef
	.seh_proc	main
main:
	pushq	%rbp
	.seh_pushreg	%rbp
	movq	%rsp, %rbp
	.seh_setframe	%rbp, 0
	subq	$80, %rsp
	.seh_stackalloc	80
	.seh_endprologue
	call	__main
	call	__fennec_runtime_init
	movb	$-56, -1(%rbp)
	movzbl	-1(%rbp), %eax
	movl	%eax, -8(%rbp)
	movzbl	-1(%rbp), %eax
	movl	-8(%rbp), %edx
	leaq	.LC4(%rip), %rcx
	movl	%edx, %r8d
	movl	%eax, %edx
	call	printf
	movsd	.LC5(%rip), %xmm0
	movsd	%xmm0, -16(%rbp)
	movsd	-16(%rbp), %xmm0
	cvttsd2sil	%xmm0, %eax
	leaq	.LC6(%rip), %rcx
	movl	%eax, %edx
	call	printf
	movl	$1, -44(%rbp)
	movq	$0, -24(%rbp)
	leaq	-44(%rbp), %rax
	movq	%rax, -32(%rbp)
	movq	-32(%rbp), %rax
	movq	%rax, -24(%rbp)
	movq	-24(%rbp), %rax
	movq	%rax, -40(%rbp)
	movq	-40(%rbp), %rax
	movl	$7, (%rax)
	movl	-44(%rbp), %eax
	leaq	.LC6(%rip), %rcx
	movl	%eax, %edx
	call	printf
	movl	$0, %eax
	addq	$80, %rsp
	popq	%rbp
	ret
	.seh_endproc
	.section .rdata,"dr"
	.align 16
d.0:
	.ascii "0123456789abcdef\0"
	.align 8
.LC5:
	.long	858993459
	.long	1074737971
	.def	__main;	.scl	2;	.type	32;	.endef
	.ident	"GCC: (MinGW-W64 x86_64-ucrt-posix-seh, built by Brecht Sanders, r4) 16.1.0"
	.def	free;	.scl	2;	.type	32;	.endef
	.def	malloc;	.scl	2;	.type	32;	.endef
	.def	fwrite;	.scl	2;	.type	32;	.endef
	.def	exit;	.scl	2;	.type	32;	.endef
	.def	strlen;	.scl	2;	.type	32;	.endef
	.def	memcpy;	.scl	2;	.type	32;	.endef
	.def	fprintf;	.scl	2;	.type	32;	.endef
	.def	atexit;	.scl	2;	.type	32;	.endef
	.def	printf;	.scl	2;	.type	32;	.endef
