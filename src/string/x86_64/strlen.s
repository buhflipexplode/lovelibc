.text
.hidden __x86_64_has_avx2

# Page-safety invariants for __strlen_sse2 / __strlen_avx2:
# - Aligning the head pointer down to 16B/32B stays within the starting 4 KiB
#   page; `shr %cl` discards bytes before `%rdi`.
# - `.Lavx2_align128` checks one 32B vector at a time until `%rax` is 128B-aligned.
#   Because 4096 is a multiple of 128, all four 32B loads in `.Lavx2_loop128`
#   fall inside the same 4 KiB page and cannot fault past a NUL byte at page end.

.global __strlen_sse2
.hidden __strlen_sse2
.type __strlen_sse2,@function
__strlen_sse2:
	pxor %xmm1, %xmm1
	mov %rdi, %rax
	mov %edi, %ecx
	and $15, %ecx
	and $-16, %rax
	movdqa (%rax), %xmm0
	pcmpeqb %xmm1, %xmm0
	pmovmskb %xmm0, %edx
	shr %cl, %edx
	test %edx, %edx
	jnz .Lsse2_head
.Lsse2_loop:
	add $16, %rax
	movdqa (%rax), %xmm0
	pcmpeqb %xmm1, %xmm0
	pmovmskb %xmm0, %edx
	test %edx, %edx
	jz .Lsse2_loop
	bsf %edx, %edx
	add %rdx, %rax
	sub %rdi, %rax
	ret
.Lsse2_head:
	bsf %edx, %eax
	ret

.global __strlen_avx2
.hidden __strlen_avx2
.type __strlen_avx2,@function
__strlen_avx2:
	vpxor %xmm0, %xmm0, %xmm0
	mov %rdi, %rax
	mov %edi, %ecx
	and $31, %ecx
	and $-32, %rax
	vpcmpeqb (%rax), %ymm0, %ymm1
	vpmovmskb %ymm1, %edx
	shr %cl, %edx
	test %edx, %edx
	jnz .Lavx2_head
.Lavx2_align128:
	add $32, %rax
	test $127, %al
	jz .Lavx2_loop128
	vpcmpeqb (%rax), %ymm0, %ymm1
	vpmovmskb %ymm1, %edx
	test %edx, %edx
	jz .Lavx2_align128
	bsf %edx, %edx
	add %rdx, %rax
	sub %rdi, %rax
	vzeroupper
	ret
.Lavx2_loop128:
	vpcmpeqb (%rax), %ymm0, %ymm1
	vpcmpeqb 32(%rax), %ymm0, %ymm2
	vpcmpeqb 64(%rax), %ymm0, %ymm3
	vpcmpeqb 96(%rax), %ymm0, %ymm4
	vpor %ymm1, %ymm2, %ymm5
	vpor %ymm3, %ymm4, %ymm6
	vpor %ymm5, %ymm6, %ymm5
	vpmovmskb %ymm5, %edx
	test %edx, %edx
	jnz .Lavx2_hit128
	sub $-128, %rax
	jmp .Lavx2_loop128
.Lavx2_hit128:
	vpmovmskb %ymm1, %edx
	test %edx, %edx
	jnz .Lavx2_done
	vpmovmskb %ymm2, %edx
	test %edx, %edx
	jnz .Lavx2_hit32
	vpmovmskb %ymm3, %edx
	test %edx, %edx
	jnz .Lavx2_hit64
	vpmovmskb %ymm4, %edx
	add $96, %rax
	jmp .Lavx2_done
.Lavx2_hit32:
	add $32, %rax
	jmp .Lavx2_done
.Lavx2_hit64:
	add $64, %rax
.Lavx2_done:
	bsf %edx, %edx
	add %rdx, %rax
	sub %rdi, %rax
	vzeroupper
	ret
.Lavx2_head:
	bsf %edx, %eax
	vzeroupper
	ret

.global __strlen_ifunc
.hidden __strlen_ifunc
.type __strlen_ifunc,@function
__strlen_ifunc:
	call __x86_64_has_avx2
	test %eax, %eax
	jnz 1f
	lea __strlen_sse2(%rip), %rax
	ret
1:
	lea __strlen_avx2(%rip), %rax
	ret

.global strlen
.type strlen,@gnu_indirect_function
.set strlen, __strlen_ifunc
