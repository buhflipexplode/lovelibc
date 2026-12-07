/*
 * SysV x86-64 Vector Function ABI wrappers — 256-bit AVX2 (<isa> = 'd').
 *
 * Mangled name grammar: _ZGVdN<vlen><params>_<fn>
 *   vlen = 4 for double (%ymm0 = 4x64b), vlen = 8 for float (%ymm0 = 8x32b).
 *
 * Calling convention notes:
 *   - Unlike AVX1 ('c'), AVX2 ('d') passes 64-bit pointer vectors in full
 *     256-bit YMM registers: `_ZGVdN4vvv_sincos` receives sinp/cosp pointers
 *     in %ymm1/%ymm2, and `_ZGVdN8vvv_sincosf` receives 8 sinp pointers in
 *     (%ymm1, %ymm2) and 8 cosp pointers in (%ymm3, %ymm4).
 *   - `vzeroupper` is issued before scalar @PLT calls (and before returning
 *     from void `sincos` / `sincosf`) to avoid AVX/SSE state transition stalls.
 */

.text

.macro AVX2_UNARY_D fn
.globl _ZGVdN4v_\fn
.type _ZGVdN4v_\fn,@function
_ZGVdN4v_\fn:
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
.size _ZGVdN4v_\fn, .-_ZGVdN4v_\fn
.endm

.macro AVX2_BINARY_D fn
.globl _ZGVdN4vv_\fn
.type _ZGVdN4vv_\fn,@function
_ZGVdN4vv_\fn:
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
.size _ZGVdN4vv_\fn, .-_ZGVdN4vv_\fn
.endm

.macro AVX2_UNARY_F fn
.globl _ZGVdN8v_\fn
.type _ZGVdN8v_\fn,@function
_ZGVdN8v_\fn:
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
.size _ZGVdN8v_\fn, .-_ZGVdN8v_\fn
.endm

.macro AVX2_BINARY_F fn
.globl _ZGVdN8vv_\fn
.type _ZGVdN8vv_\fn,@function
_ZGVdN8vv_\fn:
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
.size _ZGVdN8vv_\fn, .-_ZGVdN8vv_\fn
.endm

.globl _ZGVdN4vvv_sincos
.type _ZGVdN4vvv_sincos,@function
_ZGVdN4vvv_sincos:
	push %rbp
	mov %rsp, %rbp
	push %rbx
	and $-32, %rsp
	sub $96, %rsp
	vmovupd %ymm0, (%rsp)
	vmovdqu %ymm1, 32(%rsp)
	vmovdqu %ymm2, 64(%rsp)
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
.size _ZGVdN4vvv_sincos, .-_ZGVdN4vvv_sincos

.globl _ZGVdN8vvv_sincosf
.type _ZGVdN8vvv_sincosf,@function
_ZGVdN8vvv_sincosf:
	push %rbp
	mov %rsp, %rbp
	push %rbx
	and $-32, %rsp
	sub $160, %rsp
	vmovups %ymm0, (%rsp)
	vmovdqu %ymm1, 32(%rsp)
	vmovdqu %ymm2, 64(%rsp)
	vmovdqu %ymm3, 96(%rsp)
	vmovdqu %ymm4, 128(%rsp)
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
.size _ZGVdN8vvv_sincosf, .-_ZGVdN8vvv_sincosf

AVX2_UNARY_D acos
AVX2_UNARY_D acosh
AVX2_UNARY_D asin
AVX2_UNARY_D asinh
AVX2_UNARY_D atan
AVX2_UNARY_D atanh
AVX2_UNARY_D cbrt
AVX2_UNARY_D cos
AVX2_UNARY_D cosh
AVX2_UNARY_D erf
AVX2_UNARY_D erfc
AVX2_UNARY_D exp
AVX2_UNARY_D exp10
AVX2_UNARY_D exp2
AVX2_UNARY_D expm1
AVX2_UNARY_D log
AVX2_UNARY_D log10
AVX2_UNARY_D log1p
AVX2_UNARY_D log2
AVX2_UNARY_D sin
AVX2_UNARY_D sinh
AVX2_UNARY_D tan
AVX2_UNARY_D tanh

AVX2_BINARY_D atan2
AVX2_BINARY_D hypot
AVX2_BINARY_D pow

AVX2_UNARY_F acosf
AVX2_UNARY_F acoshf
AVX2_UNARY_F asinf
AVX2_UNARY_F asinhf
AVX2_UNARY_F atanf
AVX2_UNARY_F atanhf
AVX2_UNARY_F cbrtf
AVX2_UNARY_F cosf
AVX2_UNARY_F coshf
AVX2_UNARY_F erff
AVX2_UNARY_F erfcf
AVX2_UNARY_F expf
AVX2_UNARY_F exp10f
AVX2_UNARY_F exp2f
AVX2_UNARY_F expm1f
AVX2_UNARY_F logf
AVX2_UNARY_F log10f
AVX2_UNARY_F log1pf
AVX2_UNARY_F log2f
AVX2_UNARY_F sinf
AVX2_UNARY_F sinhf
AVX2_UNARY_F tanf
AVX2_UNARY_F tanhf

AVX2_BINARY_F atan2f
AVX2_BINARY_F hypotf
AVX2_BINARY_F powf

.section .note.GNU-stack,"",%progbits
