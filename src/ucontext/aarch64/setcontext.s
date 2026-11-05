.global setcontext
.type setcontext,%function
setcontext:
	cbz x0, 3f
	str x0, [sp, #-16]!
	add x1, x0, #40
	mov x0, #2
	mov x2, #0
	mov x3, #8
	mov x8, #135
	svc #0
	cmn x0, #4095
	b.hi 2f
	ldr x9, [sp], #16
.hidden __setcontext_restore
.global __setcontext_restore
.type __setcontext_restore,%function
__setcontext_restore:
	add x10, x9, #464
	ldr w11, [x10, #0]
	movz w12, #0x8001
	movk w12, #0x4650, lsl #16
	cmp w11, w12
	b.ne 1f
	ldp w11, w12, [x10, #8]
	msr fpsr, x11
	msr fpcr, x12
	ldr d8,  [x10, #144]
	ldr d9,  [x10, #160]
	ldr d10, [x10, #176]
	ldr d11, [x10, #192]
	ldr d12, [x10, #208]
	ldr d13, [x10, #224]
	ldr d14, [x10, #240]
	ldr d15, [x10, #256]
1:
	ldr x16, [x9, #432]
	mov sp, x16
	ldp x19, x20, [x9, #336]
	ldp x21, x22, [x9, #352]
	ldp x23, x24, [x9, #368]
	ldp x25, x26, [x9, #384]
	ldp x27, x28, [x9, #400]
	ldp x29, x30, [x9, #416]
	ldp x0, x1, [x9, #184]
	ldp x2, x3, [x9, #200]
	ldp x4, x5, [x9, #216]
	ldp x6, x7, [x9, #232]
	ldr x16, [x9, #440]
	ldr x9, [x9, #256]
	br x16
2:
	add sp, sp, #16
	.hidden __syscall_ret
	b __syscall_ret
3:
	mov x0, #-22
	.hidden __syscall_ret
	b __syscall_ret

.hidden __start_context
.global __start_context
.type __start_context,%function
__start_context:
	ldr x0, [x19, #8]
	cbz x0, 1f
	bl setcontext
	mov w0, #-1
	b 2f
1:
	mov w0, #0
2:
	bl exit
	brk #0
