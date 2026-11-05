.global swapcontext
.type swapcontext,@function
swapcontext:
	test %rdi,%rdi
	jz 3f
	test %rsi,%rsi
	jz 3f
	mov %r8,40(%rdi)
	mov %r9,48(%rdi)
	mov %r10,56(%rdi)
	mov %r11,64(%rdi)
	mov %r12,72(%rdi)
	mov %r13,80(%rdi)
	mov %r14,88(%rdi)
	mov %r15,96(%rdi)
	mov %rdi,104(%rdi)
	mov %rsi,112(%rdi)
	mov %rbp,120(%rdi)
	mov %rbx,128(%rdi)
	mov %rdx,136(%rdi)
	movq $0,144(%rdi)
	mov %rcx,152(%rdi)
	lea 8(%rsp),%rcx
	mov %rcx,160(%rdi)
	mov (%rsp),%rcx
	mov %rcx,168(%rdi)
	lea 424(%rdi),%rcx
	mov %rcx,224(%rdi)
	fnstcw (%rcx)
	stmxcsr 24(%rcx)

	mov %rsi,%r8
	lea 296(%rdi),%rdx
	lea 296(%r8),%rsi
	mov $2,%edi
	mov $8,%r10d
	mov $14,%eax
	syscall
	cmp $-4095,%rax
	ja 2f
	.hidden __setcontext_restore
	jmp __setcontext_restore
2:
	mov %rax,%rdi
	.hidden __syscall_ret
	jmp __syscall_ret
3:
	mov $-22,%rdi
	.hidden __syscall_ret
	jmp __syscall_ret
