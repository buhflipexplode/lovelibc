.text
.global __x86_64_has_avx2
.hidden __x86_64_has_avx2
.type __x86_64_has_avx2,@function
__x86_64_has_avx2:
	push %rbx
	xor %eax, %eax
	cpuid
	cmp $7, %eax
	jb 1f
	mov $1, %eax
	cpuid
	and $0x18000000, %ecx
	cmp $0x18000000, %ecx
	jne 1f
	xor %ecx, %ecx
	xgetbv
	and $6, %eax
	cmp $6, %eax
	jne 1f
	mov $7, %eax
	xor %ecx, %ecx
	cpuid
	test $0x20, %ebx
	jz 1f
	mov $1, %eax
	pop %rbx
	ret
1:
	xor %eax, %eax
	pop %rbx
	ret
