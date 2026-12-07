.text
.hidden __x86_64_has_avx2

# Page-safety & bounds invariants for __memchr_sse2 / __memchr_avx2:
# - Initial vector load aligns `rdi` down to 16B/32B (`and $-16` / `and $-32`),
#   which never crosses a 4 KiB page boundary, then shifts out pre-`rdi` lanes
#   with `shr %cl` and clamps any `bsf` match index strictly `< rdx`.
# - `__memchr_avx2` steps 32B vectors until `%rax` is 128B-aligned before
#   entering `.Lavx2_loop128`, and requires `%rdx >= 128` per 4x32B iteration
#   so loads never cross past `rdi + n` into an unmapped guard page.

.global __memchr_sse2
.hidden __memchr_sse2
.type __memchr_sse2,@function
__memchr_sse2:
	test %rdx, %rdx
	jz .Lsse2_notfound
	movzbl %sil, %esi
	movd %esi, %xmm0
	punpcklbw %xmm0, %xmm0
	punpcklwd %xmm0, %xmm0
	pshufd $0, %xmm0, %xmm0
	mov %rdi, %rax
	mov %edi, %ecx
	and $15, %ecx
	and $-16, %rax
	movdqa (%rax), %xmm1
	pcmpeqb %xmm0, %xmm1
	pmovmskb %xmm1, %r8d
	shr %cl, %r8d
	mov $16, %r9d
	sub %ecx, %r9d
	test %r8d, %r8d
	jnz .Lsse2_head_hit
	cmp %r9, %rdx
	jbe .Lsse2_notfound
	sub %r9, %rdx
	add $16, %rax
.Lsse2_loop:
	movdqa (%rax), %xmm1
	pcmpeqb %xmm0, %xmm1
	pmovmskb %xmm1, %r8d
	test %r8d, %r8d
	jnz .Lsse2_hit
	cmp $16, %rdx
	jbe .Lsse2_notfound
	sub $16, %rdx
	add $16, %rax
	jmp .Lsse2_loop
.Lsse2_head_hit:
	bsf %r8d, %r8d
	cmp %rdx, %r8
	jae .Lsse2_notfound
	lea (%rdi, %r8), %rax
	ret
.Lsse2_hit:
	bsf %r8d, %r8d
	cmp %rdx, %r8
	jae .Lsse2_notfound
	add %r8, %rax
	ret
.Lsse2_notfound:
	xor %eax, %eax
	ret

.global __memchr_avx2
.hidden __memchr_avx2
.type __memchr_avx2,@function
__memchr_avx2:
	test %rdx, %rdx
	jz .Lavx2_ret0
	movzbl %sil, %esi
	vmovd %esi, %xmm0
	vpbroadcastb %xmm0, %ymm0
	mov %rdi, %rax
	mov %edi, %ecx
	and $31, %ecx
	and $-32, %rax
	vpcmpeqb (%rax), %ymm0, %ymm1
	vpmovmskb %ymm1, %r8d
	shr %cl, %r8d
	mov $32, %r9d
	sub %ecx, %r9d
	test %r8d, %r8d
	jnz .Lavx2_head_hit
	cmp %r9, %rdx
	jbe .Lavx2_notfound
	sub %r9, %rdx
	add $32, %rax
.Lavx2_align128:
	test $127, %al
	jz .Lavx2_loop128
	vpcmpeqb (%rax), %ymm0, %ymm1
	vpmovmskb %ymm1, %r8d
	test %r8d, %r8d
	jnz .Lavx2_tail_hit
	cmp $32, %rdx
	jbe .Lavx2_notfound
	sub $32, %rdx
	add $32, %rax
	jmp .Lavx2_align128
.Lavx2_loop128:
	cmp $128, %rdx
	jb .Lavx2_loop32
	vpcmpeqb (%rax), %ymm0, %ymm1
	vpcmpeqb 32(%rax), %ymm0, %ymm2
	vpcmpeqb 64(%rax), %ymm0, %ymm3
	vpcmpeqb 96(%rax), %ymm0, %ymm4
	vpor %ymm1, %ymm2, %ymm5
	vpor %ymm3, %ymm4, %ymm6
	vpor %ymm5, %ymm6, %ymm5
	vpmovmskb %ymm5, %r8d
	test %r8d, %r8d
	jnz .Lavx2_hit128
	sub $128, %rdx
	sub $-128, %rax
	jmp .Lavx2_loop128
.Lavx2_hit128:
	vpmovmskb %ymm1, %r8d
	test %r8d, %r8d
	jnz .Lavx2_hit128_found
	vpmovmskb %ymm2, %r8d
	test %r8d, %r8d
	jnz .Lavx2_hit32
	vpmovmskb %ymm3, %r8d
	test %r8d, %r8d
	jnz .Lavx2_hit64
	vpmovmskb %ymm4, %r8d
	add $96, %rax
	jmp .Lavx2_hit128_found
.Lavx2_hit32:
	add $32, %rax
	jmp .Lavx2_hit128_found
.Lavx2_hit64:
	add $64, %rax
.Lavx2_hit128_found:
	bsf %r8d, %r8d
	add %r8, %rax
	vzeroupper
	ret
.Lavx2_loop32:
	test %rdx, %rdx
	jz .Lavx2_notfound
	vpcmpeqb (%rax), %ymm0, %ymm1
	vpmovmskb %ymm1, %r8d
	test %r8d, %r8d
	jnz .Lavx2_tail_hit
	cmp $32, %rdx
	jbe .Lavx2_notfound
	sub $32, %rdx
	add $32, %rax
	jmp .Lavx2_loop32
.Lavx2_head_hit:
	bsf %r8d, %r8d
	cmp %rdx, %r8
	jae .Lavx2_notfound
	lea (%rdi, %r8), %rax
	vzeroupper
	ret
.Lavx2_tail_hit:
	bsf %r8d, %r8d
	cmp %rdx, %r8
	jae .Lavx2_notfound
	add %r8, %rax
	vzeroupper
	ret
.Lavx2_notfound:
	vzeroupper
.Lavx2_ret0:
	xor %eax, %eax
	ret

.global __memchr_ifunc
.hidden __memchr_ifunc
.type __memchr_ifunc,@function
__memchr_ifunc:
	call __x86_64_has_avx2
	test %eax, %eax
	jnz 1f
	lea __memchr_sse2(%rip), %rax
	ret
1:
	lea __memchr_avx2(%rip), %rax
	ret

.global memchr
.type memchr,@gnu_indirect_function
.set memchr, __memchr_ifunc
