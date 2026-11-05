.global setcontext
.type setcontext,@function
setcontext:
	test %rdi,%rdi
	jz 3f
	mov %rdi,%r8
	mov $2,%edi
	lea 296(%r8),%rsi
	xor %edx,%edx
	mov $8,%r10d
	mov $14,%eax
	syscall
	cmp $-4095,%rax
	ja 2f
.hidden __setcontext_restore
.global __setcontext_restore
.type __setcontext_restore,@function
__setcontext_restore:
	mov 224(%r8),%rcx
	test %rcx,%rcx
	jz 1f
	fldcw (%rcx)
	ldmxcsr 24(%rcx)
1:
	mov 160(%r8),%rsp
	pushq 168(%r8)
	mov 48(%r8),%r9
	mov 56(%r8),%r10
	mov 64(%r8),%r11
	mov 72(%r8),%r12
	mov 80(%r8),%r13
	mov 88(%r8),%r14
	mov 96(%r8),%r15
	mov 104(%r8),%rdi
	mov 112(%r8),%rsi
	mov 120(%r8),%rbp
	mov 128(%r8),%rbx
	mov 136(%r8),%rdx
	mov 144(%r8),%rax
	mov 152(%r8),%rcx
	mov 40(%r8),%r8
	ret
2:
	mov %rax,%rdi
	.hidden __syscall_ret
	jmp __syscall_ret
3:
	mov $-22,%rdi
	.hidden __syscall_ret
	jmp __syscall_ret

.hidden __start_context
.global __start_context
.type __start_context,@function
__start_context:
	mov 8(%rbx),%rdi
	test %rdi,%rdi
	jz 1f
	call setcontext@PLT
	mov $-1,%edi
	jmp 2f
1:
	xor %edi,%edi
2:
	call exit@PLT
	hlt
