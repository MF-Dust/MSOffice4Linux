/* Two assembly trampolines calling a C++ thrower: one without CFI, one with CFI. */
	.text
	.globl nofde_trampoline
	.type nofde_trampoline, @function
nofde_trampoline:
	push %rbp
	push %rbx
	push %r12
	push %r13
	push %r14
	push %r15
	sub $8, %rsp
	call nofde_cpp_thrower
	add $8, %rsp
	pop %r15
	pop %r14
	pop %r13
	pop %r12
	pop %rbx
	pop %rbp
	ret
	.size nofde_trampoline, .-nofde_trampoline

	.globl cfi_trampoline
	.type cfi_trampoline, @function
cfi_trampoline:
	.cfi_startproc
	push %rbp
	.cfi_def_cfa_offset 16
	.cfi_offset %rbp, -16
	push %rbx
	.cfi_def_cfa_offset 24
	.cfi_offset %rbx, -24
	push %r12
	.cfi_def_cfa_offset 32
	.cfi_offset %r12, -32
	push %r13
	.cfi_def_cfa_offset 40
	.cfi_offset %r13, -40
	push %r14
	.cfi_def_cfa_offset 48
	.cfi_offset %r14, -48
	push %r15
	.cfi_def_cfa_offset 56
	.cfi_offset %r15, -56
	sub $8, %rsp
	.cfi_def_cfa_offset 64
	call nofde_cpp_thrower
	add $8, %rsp
	.cfi_def_cfa_offset 56
	pop %r15
	.cfi_restore %r15
	.cfi_def_cfa_offset 48
	pop %r14
	.cfi_restore %r14
	.cfi_def_cfa_offset 40
	pop %r13
	.cfi_restore %r13
	.cfi_def_cfa_offset 32
	pop %r12
	.cfi_restore %r12
	.cfi_def_cfa_offset 24
	pop %rbx
	.cfi_restore %rbx
	.cfi_def_cfa_offset 16
	pop %rbp
	.cfi_restore %rbp
	.cfi_def_cfa_offset 8
	ret
	.cfi_endproc
	.size cfi_trampoline, .-cfi_trampoline
	.section .note.GNU-stack,"",@progbits
