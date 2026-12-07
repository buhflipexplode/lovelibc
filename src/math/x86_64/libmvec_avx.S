/*
 * SysV x86-64 Vector Function ABI wrappers — 256-bit AVX (<isa> = 'c').
 *
 * Mangled name grammar: _ZGVcN<vlen><params>_<fn>
 *   vlen = 4 for double (%ymm0 = 4x64b), vlen = 8 for float (%ymm0 = 8x32b).
 *
 * Calling convention notes:
 *   - Dynamic 32-byte stack alignment (`and $-32, %rsp`) + `vzeroupper` before
 *     calling scalar libm @PLT functions avoid AVX-to-legacy-SSE transition
 *     penalties while preserving caller %rbp and %rbx.
 *   - Because AVX1 lacks 256-bit integer vector operations, pointer-vector
 *     arguments in `_ZGVcN*vvv_sincos*` are passed in 128-bit XMM pairs rather
 *     than YMM registers: for 8-lane `_ZGVcN8vvv_sincosf`, the 8 sin* and 8 cos*
 *     64-bit pointers span %xmm1..%xmm7 plus 16 bytes at 16(%rbp).
 */

.text

.macro AVX_UNARY_D fn
.globl _ZGVcN4v_\fn
.type _ZGVcN4v_\fn,@function
_ZGVcN4v_\fn:
	push %rbp
	mov %rsp, %rbp
	push %rbx
	and $-32, %rsp
	sub $64, %rsp
	vmovupd %ymm0, (%rsp)
	vzeroupper
	xor %ebx, %ebx
1:
	movsd (%rsp,%rbx,8), %xmm0
	call \fn@PLT
	movsd %xmm0, 32(%rsp,%rbx,8)
	inc %ebx
	cmp $4, %ebx
	jb 1b
	vmovupd 32(%rsp), %ymm0
	lea -8(%rbp), %rsp
	pop %rbx
	pop %rbp
	ret
.size _ZGVcN4v_\fn, .-_ZGVcN4v_\fn
.endm

.macro AVX_BINARY_D fn
.globl _ZGVcN4vv_\fn
.type _ZGVcN4vv_\fn,@function
_ZGVcN4vv_\fn:
	push %rbp
	mov %rsp, %rbp
	push %rbx
	and $-32, %rsp
	sub $96, %rsp
	vmovupd %ymm0, (%rsp)
	vmovupd %ymm1, 32(%rsp)
	vzeroupper
	xor %ebx, %ebx
1:
	movsd (%rsp,%rbx,8), %xmm0
	movsd 32(%rsp,%rbx,8), %xmm1
	call \fn@PLT
	movsd %xmm0, 64(%rsp,%rbx,8)
	inc %ebx
	cmp $4, %ebx
	jb 1b
	vmovupd 64(%rsp), %ymm0
	lea -8(%rbp), %rsp
	pop %rbx
	pop %rbp
	ret
.size _ZGVcN4vv_\fn, .-_ZGVcN4vv_\fn
.endm

.macro AVX_UNARY_F fn
.globl _ZGVcN8v_\fn
.type _ZGVcN8v_\fn,@function
_ZGVcN8v_\fn:
	push %rbp
	mov %rsp, %rbp
	push %rbx
	and $-32, %rsp
	sub $64, %rsp
	vmovups %ymm0, (%rsp)
	vzeroupper
	xor %ebx, %ebx
1:
	movss (%rsp,%rbx,4), %xmm0
	call \fn@PLT
	movss %xmm0, 32(%rsp,%rbx,4)
	inc %ebx
	cmp $8, %ebx
	jb 1b
	vmovups 32(%rsp), %ymm0
	lea -8(%rbp), %rsp
	pop %rbx
	pop %rbp
	ret
.size _ZGVcN8v_\fn, .-_ZGVcN8v_\fn
.endm

.macro AVX_BINARY_F fn
.globl _ZGVcN8vv_\fn
.type _ZGVcN8vv_\fn,@function
_ZGVcN8vv_\fn:
	push %rbp
	mov %rsp, %rbp
	push %rbx
	and $-32, %rsp
	sub $96, %rsp
	vmovups %ymm0, (%rsp)
	vmovups %ymm1, 32(%rsp)
	vzeroupper
	xor %ebx, %ebx
1:
	movss (%rsp,%rbx,4), %xmm0
	movss 32(%rsp,%rbx,4), %xmm1
	call \fn@PLT
	movss %xmm0, 64(%rsp,%rbx,4)
	inc %ebx
	cmp $8, %ebx
	jb 1b
	vmovups 64(%rsp), %ymm0
	lea -8(%rbp), %rsp
	pop %rbx
	pop %rbp
	ret
.size _ZGVcN8vv_\fn, .-_ZGVcN8vv_\fn
.endm

.globl _ZGVcN4vvv_sincos
.type _ZGVcN4vvv_sincos,@function
_ZGVcN4vvv_sincos:
	push %rbp
	mov %rsp, %rbp
	push %rbx
	and $-32, %rsp
	sub $96, %rsp
	vmovupd %ymm0, (%rsp)
	vmovdqu %xmm1, 32(%rsp)
	vmovdqu %xmm2, 48(%rsp)
	vmovdqu %xmm3, 64(%rsp)
	vmovdqu %xmm4, 80(%rsp)
	vzeroupper
	xor %ebx, %ebx
1:
	movsd (%rsp,%rbx,8), %xmm0
	mov 32(%rsp,%rbx,8), %rdi
	mov 64(%rsp,%rbx,8), %rsi
	call sincos@PLT
	inc %ebx
	cmp $4, %ebx
	jb 1b
	vzeroupper
	lea -8(%rbp), %rsp
	pop %rbx
	pop %rbp
	ret
.size _ZGVcN4vvv_sincos, .-_ZGVcN4vvv_sincos

.globl _ZGVcN8vvv_sincosf
.type _ZGVcN8vvv_sincosf,@function
_ZGVcN8vvv_sincosf:
	push %rbp
	mov %rsp, %rbp
	push %rbx
	and $-32, %rsp
	sub $160, %rsp
	vmovups %ymm0, (%rsp)
	vmovdqu %xmm1, 32(%rsp)
	vmovdqu %xmm2, 48(%rsp)
	vmovdqu %xmm3, 64(%rsp)
	vmovdqu %xmm4, 80(%rsp)
	vmovdqu %xmm5, 96(%rsp)
	vmovdqu %xmm6, 112(%rsp)
	vmovdqu %xmm7, 128(%rsp)
	vmovdqu 16(%rbp), %xmm0
	vmovdqu %xmm0, 144(%rsp)
	vzeroupper
	xor %ebx, %ebx
1:
	movss (%rsp,%rbx,4), %xmm0
	mov 32(%rsp,%rbx,8), %rdi
	mov 96(%rsp,%rbx,8), %rsi
	call sincosf@PLT
	inc %ebx
	cmp $8, %ebx
	jb 1b
	vzeroupper
	lea -8(%rbp), %rsp
	pop %rbx
	pop %rbp
	ret
.size _ZGVcN8vvv_sincosf, .-_ZGVcN8vvv_sincosf

AVX_UNARY_D acos
AVX_UNARY_D acosh
AVX_UNARY_D asin
AVX_UNARY_D asinh
AVX_UNARY_D atan
AVX_UNARY_D atanh
AVX_UNARY_D cbrt
AVX_UNARY_D cos
AVX_UNARY_D cosh
AVX_UNARY_D erf
AVX_UNARY_D erfc
AVX_UNARY_D exp
AVX_UNARY_D exp10
AVX_UNARY_D exp2
AVX_UNARY_D expm1
AVX_UNARY_D log
AVX_UNARY_D log10
AVX_UNARY_D log1p
AVX_UNARY_D log2
AVX_UNARY_D sin
AVX_UNARY_D sinh
AVX_UNARY_D tan
AVX_UNARY_D tanh

AVX_BINARY_D atan2
AVX_BINARY_D hypot
AVX_BINARY_D pow

AVX_UNARY_F acosf
AVX_UNARY_F acoshf
AVX_UNARY_F asinf
AVX_UNARY_F asinhf
AVX_UNARY_F atanf
AVX_UNARY_F atanhf
AVX_UNARY_F cbrtf
AVX_UNARY_F cosf
AVX_UNARY_F coshf
AVX_UNARY_F erff
AVX_UNARY_F erfcf
AVX_UNARY_F expf
AVX_UNARY_F exp10f
AVX_UNARY_F exp2f
AVX_UNARY_F expm1f
AVX_UNARY_F logf
AVX_UNARY_F log10f
AVX_UNARY_F log1pf
AVX_UNARY_F log2f
AVX_UNARY_F sinf
AVX_UNARY_F sinhf
AVX_UNARY_F tanf
AVX_UNARY_F tanhf

AVX_BINARY_F atan2f
AVX_BINARY_F hypotf
AVX_BINARY_F powf

.section .note.GNU-stack,"",%progbits
