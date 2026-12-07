.text
# Small sizes use power-of-two overlapping head/tail scalar stores; larger sizes
# align `%rdi` (16B + `rep stosq` on SSE2, 32B + 4x32B `vmovdqa` on AVX2).
.hidden __x86_64_has_avx2

.global __memset_sse2
.hidden __memset_sse2
.type __memset_sse2,@function
__memset_sse2:
	movzbq %sil, %rax
	mov $0x101010101010101, %r8
	imul %r8, %rax

	cmp $126, %rdx
	ja 2f
.Lset_small:
	test %edx, %edx
	jz 1f

	mov %sil, (%rdi)
	mov %sil, -1(%rdi,%rdx)
	cmp $2, %edx
	jbe 1f

	mov %ax, 1(%rdi)
	mov %ax, (-1-2)(%rdi,%rdx)
	cmp $6, %edx
	jbe 1f

	mov %eax, (1+2)(%rdi)
	mov %eax, (-1-2-4)(%rdi,%rdx)
	cmp $14, %edx
	jbe 1f

	mov %rax, (1+2+4)(%rdi)
	mov %rax, (-1-2-4-8)(%rdi,%rdx)
	cmp $30, %edx
	jbe 1f

	mov %rax, (1+2+4+8)(%rdi)
	mov %rax, (1+2+4+8+8)(%rdi)
	mov %rax, (-1-2-4-8-16)(%rdi,%rdx)
	mov %rax, (-1-2-4-8-8)(%rdi,%rdx)
	cmp $62, %edx
	jbe 1f

	mov %rax, (1+2+4+8+16)(%rdi)
	mov %rax, (1+2+4+8+16+8)(%rdi)
	mov %rax, (1+2+4+8+16+16)(%rdi)
	mov %rax, (1+2+4+8+16+24)(%rdi)
	mov %rax, (-1-2-4-8-16-32)(%rdi,%rdx)
	mov %rax, (-1-2-4-8-16-24)(%rdi,%rdx)
	mov %rax, (-1-2-4-8-16-16)(%rdi,%rdx)
	mov %rax, (-1-2-4-8-16-8)(%rdi,%rdx)

1:
	mov %rdi, %rax
	ret

2:
	test $15, %edi
	mov %rdi, %r8
	mov %rax, -8(%rdi,%rdx)
	mov %rdx, %rcx
	jnz 2f

1:
	shr $3, %rcx
	rep
	stosq
	mov %r8, %rax
	ret

2:
	xor %edx, %edx
	sub %edi, %edx
	and $15, %edx
	mov %rax, (%rdi)
	mov %rax, 8(%rdi)
	sub %rdx, %rcx
	add %rdx, %rdi
	jmp 1b

.global __memset_avx2
.hidden __memset_avx2
.type __memset_avx2,@function
__memset_avx2:
	cmp $32, %rdx
	jae .Lset_avx2_vec
	movzbq %sil, %rax
	mov $0x101010101010101, %r8
	imul %r8, %rax
	jmp .Lset_small
.Lset_avx2_vec:
	mov %rdi, %r8
	movd %esi, %xmm0
	vpbroadcastb %xmm0, %ymm0
	cmp $64, %rdx
	jbe .Lset_avx2_32_64
	vmovdqu %ymm0, (%rdi)
	lea -32(%rdi,%rdx), %r9
	add $32, %rdi
	and $-32, %rdi
.Lset_avx2_loop128:
	lea 96(%rdi), %rcx
	cmp %r9, %rcx
	jae .Lset_avx2_loop32
	vmovdqa %ymm0, (%rdi)
	vmovdqa %ymm0, 32(%rdi)
	vmovdqa %ymm0, 64(%rdi)
	vmovdqa %ymm0, 96(%rdi)
	sub $-128, %rdi
	jmp .Lset_avx2_loop128
.Lset_avx2_loop32:
	cmp %r9, %rdi
	jae .Lset_avx2_tail
	vmovdqa %ymm0, (%rdi)
	add $32, %rdi
	jmp .Lset_avx2_loop32
.Lset_avx2_tail:
	vmovdqu %ymm0, (%r9)
	vzeroupper
	mov %r8, %rax
	ret
.Lset_avx2_32_64:
	vmovdqu %ymm0, (%rdi)
	vmovdqu %ymm0, -32(%rdi,%rdx)
	vzeroupper
	mov %r8, %rax
	ret

.global __memset_ifunc
.hidden __memset_ifunc
.type __memset_ifunc,@function
__memset_ifunc:
	call __x86_64_has_avx2
	test %eax, %eax
	jnz 1f
	lea __memset_sse2(%rip), %rax
	ret
1:
	lea __memset_avx2(%rip), %rax
	ret

.global memset
.type memset,@gnu_indirect_function
.set memset, __memset_ifunc
