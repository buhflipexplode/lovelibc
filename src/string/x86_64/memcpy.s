.text
# Fast forward/non-overlapping copy (SSE2 baseline + AVX2 IFUNC):
# - Small/medium sizes (<= 64B SSE2, <= 128B AVX2) use branchless overlapping
#   head + tail unaligned loads/stores.
# - Larger copies pre-load the final tail vector before aligning `%rdi` so the
#   unrolled main loop issues aligned stores (`movdqa` / `vmovdqa`).
.global __memcpy_sse2
.hidden __memcpy_sse2
.global __memcpy_fwd
.hidden __memcpy_fwd
.type __memcpy_sse2,@function
.type __memcpy_fwd,@function
__memcpy_sse2:
__memcpy_fwd:
	mov %rdi, %rax
	cmp $16, %rdx
	jb .Lsse2_small
	cmp $64, %rdx
	jbe .Lsse2_16_64
	movdqu -16(%rsi,%rdx), %xmm1
	lea -16(%rdi,%rdx), %r9
	mov %rdi, %rcx
	and $15, %rcx
	mov $16, %r8
	sub %rcx, %r8
	movdqu (%rsi), %xmm0
	movdqu (%rsi,%r8), %xmm5
	movdqu %xmm0, (%rdi)
	movdqa %xmm5, (%rdi,%r8)
	add $16, %r8
	add %r8, %rsi
	add %r8, %rdi
	sub %r8, %rdx
.Lsse2_loop64:
	cmp $64, %rdx
	jb .Lsse2_tail16
	movdqu (%rsi), %xmm0
	movdqu 16(%rsi), %xmm2
	movdqu 32(%rsi), %xmm3
	movdqu 48(%rsi), %xmm4
	movdqa %xmm0, (%rdi)
	movdqa %xmm2, 16(%rdi)
	movdqa %xmm3, 32(%rdi)
	movdqa %xmm4, 48(%rdi)
	add $64, %rsi
	add $64, %rdi
	sub $64, %rdx
	jmp .Lsse2_loop64
.Lsse2_tail16:
	cmp $16, %rdx
	jb .Lsse2_last16
	movdqu (%rsi), %xmm0
	movdqa %xmm0, (%rdi)
	add $16, %rsi
	add $16, %rdi
	sub $16, %rdx
	jmp .Lsse2_tail16
.Lsse2_last16:
	movdqu %xmm1, (%r9)
	ret
.Lsse2_16_64:
	cmp $32, %rdx
	ja .Lsse2_33_64
	movdqu (%rsi), %xmm0
	movdqu -16(%rsi,%rdx), %xmm1
	movdqu %xmm0, (%rdi)
	movdqu %xmm1, -16(%rdi,%rdx)
	ret
.Lsse2_33_64:
	movdqu (%rsi), %xmm0
	movdqu 16(%rsi), %xmm1
	movdqu -32(%rsi,%rdx), %xmm2
	movdqu -16(%rsi,%rdx), %xmm3
	movdqu %xmm0, (%rdi)
	movdqu %xmm1, 16(%rdi)
	movdqu %xmm2, -32(%rdi,%rdx)
	movdqu %xmm3, -16(%rdi,%rdx)
	ret
.Lsse2_small:
	cmp $8, %edx
	jb 1f
	mov (%rsi), %rcx
	mov -8(%rsi,%rdx), %r8
	mov %rcx, (%rdi)
	mov %r8, -8(%rdi,%rdx)
	ret
1:
	cmp $4, %edx
	jb 2f
	mov (%rsi), %ecx
	mov -4(%rsi,%rdx), %r8d
	mov %ecx, (%rdi)
	mov %r8d, -4(%rdi,%rdx)
	ret
2:
	cmp $2, %edx
	jb 3f
	movzwl (%rsi), %ecx
	movzwl -2(%rsi,%rdx), %r8d
	mov %cx, (%rdi)
	mov %r8w, -2(%rdi,%rdx)
	ret
3:
	test %edx, %edx
	jz 4f
	mov (%rsi), %cl
	mov %cl, (%rdi)
4:
	ret

.global __memcpy_avx2
.hidden __memcpy_avx2
.type __memcpy_avx2,@function
__memcpy_avx2:
	mov %rdi, %rax
	cmp $32, %rdx
	jb .Lavx2_small
	cmp $64, %rdx
	jbe .Lavx2_32_64
	cmp $128, %rdx
	jbe .Lavx2_65_128
	vmovdqu -32(%rsi,%rdx), %ymm4
	lea -32(%rdi,%rdx), %r9
	mov %rdi, %rcx
	and $31, %rcx
	mov $32, %r8
	sub %rcx, %r8
	vmovdqu (%rsi), %ymm0
	vmovdqu (%rsi,%r8), %ymm5
	vmovdqu %ymm0, (%rdi)
	vmovdqa %ymm5, (%rdi,%r8)
	add $32, %r8
	add %r8, %rsi
	add %r8, %rdi
	sub %r8, %rdx
.Lavx2_loop128:
	cmp $128, %rdx
	jb .Lavx2_tail32
	vmovdqu (%rsi), %ymm0
	vmovdqu 32(%rsi), %ymm1
	vmovdqu 64(%rsi), %ymm2
	vmovdqu 96(%rsi), %ymm3
	vmovdqa %ymm0, (%rdi)
	vmovdqa %ymm1, 32(%rdi)
	vmovdqa %ymm2, 64(%rdi)
	vmovdqa %ymm3, 96(%rdi)
	add $128, %rsi
	add $128, %rdi
	sub $128, %rdx
	jmp .Lavx2_loop128
.Lavx2_tail32:
	cmp $32, %rdx
	jb .Lavx2_last32
	vmovdqu (%rsi), %ymm0
	vmovdqa %ymm0, (%rdi)
	add $32, %rsi
	add $32, %rdi
	sub $32, %rdx
	jmp .Lavx2_tail32
.Lavx2_last32:
	vmovdqu %ymm4, (%r9)
	vzeroupper
	ret
.Lavx2_32_64:
	vmovdqu (%rsi), %ymm0
	vmovdqu -32(%rsi,%rdx), %ymm1
	vmovdqu %ymm0, (%rdi)
	vmovdqu %ymm1, -32(%rdi,%rdx)
	vzeroupper
	ret
.Lavx2_65_128:
	vmovdqu (%rsi), %ymm0
	vmovdqu 32(%rsi), %ymm1
	vmovdqu -64(%rsi,%rdx), %ymm2
	vmovdqu -32(%rsi,%rdx), %ymm3
	vmovdqu %ymm0, (%rdi)
	vmovdqu %ymm1, 32(%rdi)
	vmovdqu %ymm2, -64(%rdi,%rdx)
	vmovdqu %ymm3, -32(%rdi,%rdx)
	vzeroupper
	ret
.Lavx2_small:
	cmp $16, %edx
	jb .Lsse2_small
	movdqu (%rsi), %xmm0
	movdqu -16(%rsi,%rdx), %xmm1
	movdqu %xmm0, (%rdi)
	movdqu %xmm1, -16(%rdi,%rdx)
	ret

.global __memcpy_ifunc
.hidden __memcpy_ifunc
.hidden __x86_64_has_avx2
.type __memcpy_ifunc,@function
__memcpy_ifunc:
	call __x86_64_has_avx2
	test %eax, %eax
	jnz 1f
	lea __memcpy_sse2(%rip), %rax
	ret
1:
	lea __memcpy_avx2(%rip), %rax
	ret

.global memcpy
.type memcpy,@gnu_indirect_function
.set memcpy, __memcpy_ifunc
