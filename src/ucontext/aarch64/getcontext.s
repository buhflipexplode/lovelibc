.global getcontext
.type getcontext,%function
getcontext:
	cbz x0, 1f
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

	add x1, x0, #464
	movz w2, #0x8001
	movk w2, #0x4650, lsl #16
	mov w3, #528
	stp w2, w3, [x1, #0]
	mrs x2, fpsr
	mrs x3, fpcr
	stp w2, w3, [x1, #8]
	str d8,  [x1, #144]
	str d9,  [x1, #160]
	str d10, [x1, #176]
	str d11, [x1, #192]
	str d12, [x1, #208]
	str d13, [x1, #224]
	str d14, [x1, #240]
	str d15, [x1, #256]

	add x2, x0, #40
	mov x0, #0
	mov x1, #0
	mov x3, #8
	mov x8, #135
	svc #0
	.hidden __syscall_ret
	b __syscall_ret
1:
	mov x0, #-22
	.hidden __syscall_ret
	b __syscall_ret
