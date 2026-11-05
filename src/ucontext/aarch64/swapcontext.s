.global swapcontext
.type swapcontext,%function
swapcontext:
	cbz x0, 3f
	cbz x1, 3f
	str xzr, [x0, #184]
	stp x19, x20, [x0, #336]
	stp x21, x22, [x0, #352]
	stp x23, x24, [x0, #368]
	stp x25, x26, [x0, #384]
	stp x27, x28, [x0, #400]
	stp x29, x30, [x0, #416]
	mov x2, sp
	str x2, [x0, #432]
	str x30, [x0, #440]

	add x4, x0, #464
	movz w2, #0x8001
	movk w2, #0x4650, lsl #16
	mov w3, #528
	stp w2, w3, [x4, #0]
	mrs x2, fpsr
	mrs x3, fpcr
	stp w2, w3, [x4, #8]
	str d8,  [x4, #144]
	str d9,  [x4, #160]
	str d10, [x4, #176]
	str d11, [x4, #192]
	str d12, [x4, #208]
	str d13, [x4, #224]
	str d14, [x4, #240]
	str d15, [x4, #256]

	str x1, [sp, #-16]!
	add x2, x0, #40
	add x1, x1, #40
	mov x0, #2
	mov x3, #8
	mov x8, #135
	svc #0
	cmn x0, #4095
	b.hi 2f
	ldr x9, [sp], #16
	.hidden __setcontext_restore
	b __setcontext_restore
2:
	add sp, sp, #16
	.hidden __syscall_ret
	b __syscall_ret
3:
	mov x0, #-22
	.hidden __syscall_ret
	b __syscall_ret
