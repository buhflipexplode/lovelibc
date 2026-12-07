.text
# Relocation-free runtime AVX2 probe safe to call from early IFUNC resolvers:
# 1. CPUID.0H:EAX >= 7 (leaf 7 supported)
# 2. CPUID.1H:ECX.(OSXSAVE[27] | AVX[28]) == 0x18000000
# 3. XGETBV(XCR0).(SSE[1] | YMM[2]) == 0x6 (OS saves/restores YMM registers)
# 4. CPUID.(EAX=7,ECX=0):EBX.AVX2[5] == 0x20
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
