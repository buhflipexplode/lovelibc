.text
# Overlapping memory move:
# - Unsigned `(dst - src) >= len` covers both `dst < src` (forward copy safe)
#   and non-overlapping `dst >= src + len`, tail-jumping directly to memcpy.
# - Only `0 < dst - src < len` copies backward; `__memmove_avx2` pre-loads both
#   ends (`%ymm4`, `%ymm5`) before aligning the write cursor `%r8` down to 32B.
.hidden __memcpy_sse2
.hidden __memcpy_avx2
.hidden __x86_64_has_avx2

.global __memmove_sse2
.hidden __memmove_sse2
.type __memmove_sse2,@function
__memmove_sse2:
	mov %rdi, %rax
	sub %rsi, %rax
	cmp %rdx, %rax
	jae __memcpy_sse2
	mov %rdx, %rcx
	lea -1(%rdi,%rdx), %rdi
	lea -1(%rsi,%rdx), %rsi
	std
	rep movsb
	cld
	lea 1(%rdi), %rax
	ret

.global __memmove_avx2
.hidden __memmove_avx2
.type __memmove_avx2,@function
__memmove_avx2:
	mov %rdi, %rax
	sub %rsi, %rax
	cmp %rdx, %rax
	jae __memcpy_avx2
	cmp $32, %rdx
	jb .Lmove_small_back
	cmp $64, %rdx
	jbe .Lmove_32_64_back
	mov %rdi, %rax
	vmovdqu (%rsi), %ymm4
	vmovdqu -32(%rsi,%rdx), %ymm5
	lea -32(%rdi,%rdx), %r10
	lea (%rdi,%rdx), %r8
	lea (%rsi,%rdx), %r9
	mov %r8, %rcx
	and $31, %rcx
	sub %rcx, %r8
	sub %rcx, %r9
	sub %rcx, %rdx
.Lmove_loop128:
	cmp $128, %rdx
	jb .Lmove_tail32
	vmovdqu -32(%r9), %ymm0
	vmovdqu -64(%r9), %ymm1
	vmovdqu -96(%r9), %ymm2
	vmovdqu -128(%r9), %ymm3
	vmovdqa %ymm0, -32(%r8)
	vmovdqa %ymm1, -64(%r8)
	vmovdqa %ymm2, -96(%r8)
	vmovdqa %ymm3, -128(%r8)
	sub $128, %r9
	sub $128, %r8
	sub $128, %rdx
	jmp .Lmove_loop128
.Lmove_tail32:
	cmp $32, %rdx
	jb .Lmove_last_ends
	vmovdqu -32(%r9), %ymm0
	vmovdqa %ymm0, -32(%r8)
	sub $32, %r9
	sub $32, %r8
	sub $32, %rdx
	jmp .Lmove_tail32
.Lmove_last_ends:
	vmovdqu %ymm4, (%rdi)
	vmovdqu %ymm5, (%r10)
	vzeroupper
	ret
.Lmove_32_64_back:
	mov %rdi, %rax
	vmovdqu (%rsi), %ymm0
	vmovdqu -32(%rsi,%rdx), %ymm1
	vmovdqu %ymm0, (%rdi)
	vmovdqu %ymm1, -32(%rdi,%rdx)
	vzeroupper
	ret
.Lmove_small_back:
	mov %rdx, %rcx
	lea -1(%rdi,%rdx), %rdi
	lea -1(%rsi,%rdx), %rsi
	std
	rep movsb
	cld
	lea 1(%rdi), %rax
	ret

.global __memmove_ifunc
.hidden __memmove_ifunc
.type __memmove_ifunc,@function
__memmove_ifunc:
	call __x86_64_has_avx2
	test %eax, %eax
	jnz 1f
	lea __memmove_sse2(%rip), %rax
	ret
1:
	lea __memmove_avx2(%rip), %rax
	ret

.global memmove
.type memmove,@gnu_indirect_function
.set memmove, __memmove_ifunc
