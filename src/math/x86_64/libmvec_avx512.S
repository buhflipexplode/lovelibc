/*
 * SysV x86-64 Vector Function ABI wrappers — 512-bit AVX-512F (<isa> = 'e').
 *
 * Mangled name grammar: _ZGVeN<vlen><params>_<fn>
 *   vlen = 8 for double (%zmm0 = 8x64b), vlen = 16 for float (%zmm0 = 16x32b).
 *
 * Calling convention notes:
 *   - Stack frames are aligned to 64 bytes (`and $-64, %rsp`) for ZMM spills.
 *   - For `_ZGVeN8vvv_sincos`, 8 sin* and 8 cos* pointers arrive in %zmm1/%zmm2;
 *     for `_ZGVeN16vvv_sincosf`, 16 sin* pointers arrive in (%zmm1, %zmm2) and
 *     16 cos* pointers in (%zmm3, %zmm4).
 */

.text

.macro AVX512_UNARY_D fn
.globl _ZGVeN8v_\fn
.type _ZGVeN8v_\fn,@function
_ZGVeN8v_\fn:
	push %rbp
	mov %rsp, %rbp
	push %rbx
	and $-64, %rsp
	sub $128, %rsp
	vmovupd %zmm0, (%rsp)
	vzeroupper
	xor %ebx, %ebx
1:
	movsd (%rsp,%rbx,8), %xmm0
	call \fn@PLT
	movsd %xmm0, 64(%rsp,%rbx,8)
	inc %ebx
	cmp $8, %ebx
	jb 1b
	vmovupd 64(%rsp), %zmm0
	lea -8(%rbp), %rsp
	pop %rbx
	pop %rbp
	ret
.size _ZGVeN8v_\fn, .-_ZGVeN8v_\fn
.endm

.macro AVX512_BINARY_D fn
.globl _ZGVeN8vv_\fn
.type _ZGVeN8vv_\fn,@function
_ZGVeN8vv_\fn:
	push %rbp
	mov %rsp, %rbp
	push %rbx
	and $-64, %rsp
	sub $192, %rsp
	vmovupd %zmm0, (%rsp)
	vmovupd %zmm1, 64(%rsp)
	vzeroupper
	xor %ebx, %ebx
1:
	movsd (%rsp,%rbx,8), %xmm0
	movsd 64(%rsp,%rbx,8), %xmm1
	call \fn@PLT
	movsd %xmm0, 128(%rsp,%rbx,8)
	inc %ebx
	cmp $8, %ebx
	jb 1b
	vmovupd 128(%rsp), %zmm0
	lea -8(%rbp), %rsp
	pop %rbx
	pop %rbp
	ret
.size _ZGVeN8vv_\fn, .-_ZGVeN8vv_\fn
.endm

.macro AVX512_UNARY_F fn
.globl _ZGVeN16v_\fn
.type _ZGVeN16v_\fn,@function
_ZGVeN16v_\fn:
	push %rbp
	mov %rsp, %rbp
	push %rbx
	and $-64, %rsp
	sub $128, %rsp
	vmovups %zmm0, (%rsp)
	vzeroupper
	xor %ebx, %ebx
1:
	movss (%rsp,%rbx,4), %xmm0
	call \fn@PLT
	movss %xmm0, 64(%rsp,%rbx,4)
	inc %ebx
	cmp $16, %ebx
	jb 1b
	vmovups 64(%rsp), %zmm0
	lea -8(%rbp), %rsp
	pop %rbx
	pop %rbp
	ret
.size _ZGVeN16v_\fn, .-_ZGVeN16v_\fn
.endm

.macro AVX512_BINARY_F fn
.globl _ZGVeN16vv_\fn
.type _ZGVeN16vv_\fn,@function
_ZGVeN16vv_\fn:
	push %rbp
	mov %rsp, %rbp
	push %rbx
	and $-64, %rsp
	sub $192, %rsp
	vmovups %zmm0, (%rsp)
	vmovups %zmm1, 64(%rsp)
	vzeroupper
	xor %ebx, %ebx
1:
	movss (%rsp,%rbx,4), %xmm0
	movss 64(%rsp,%rbx,4), %xmm1
	call \fn@PLT
	movss %xmm0, 128(%rsp,%rbx,4)
	inc %ebx
	cmp $16, %ebx
	jb 1b
	vmovups 128(%rsp), %zmm0
	lea -8(%rbp), %rsp
	pop %rbx
	pop %rbp
	ret
.size _ZGVeN16vv_\fn, .-_ZGVeN16vv_\fn
.endm

.globl _ZGVeN8vvv_sincos
.type _ZGVeN8vvv_sincos,@function
_ZGVeN8vvv_sincos:
	push %rbp
	mov %rsp, %rbp
	push %rbx
	and $-64, %rsp
	sub $192, %rsp
	vmovupd %zmm0, (%rsp)
	vmovdqu64 %zmm1, 64(%rsp)
	vmovdqu64 %zmm2, 128(%rsp)
	vzeroupper
	xor %ebx, %ebx
1:
	movsd (%rsp,%rbx,8), %xmm0
	mov 64(%rsp,%rbx,8), %rdi
	mov 128(%rsp,%rbx,8), %rsi
	call sincos@PLT
	inc %ebx
	cmp $8, %ebx
	jb 1b
	vzeroupper
	lea -8(%rbp), %rsp
	pop %rbx
	pop %rbp
	ret
.size _ZGVeN8vvv_sincos, .-_ZGVeN8vvv_sincos

.globl _ZGVeN16vvv_sincosf
.type _ZGVeN16vvv_sincosf,@function
_ZGVeN16vvv_sincosf:
	push %rbp
	mov %rsp, %rbp
	push %rbx
	and $-64, %rsp
	sub $320, %rsp
	vmovups %zmm0, (%rsp)
	vmovdqu64 %zmm1, 64(%rsp)
	vmovdqu64 %zmm2, 128(%rsp)
	vmovdqu64 %zmm3, 192(%rsp)
	vmovdqu64 %zmm4, 256(%rsp)
	vzeroupper
	xor %ebx, %ebx
1:
	movss (%rsp,%rbx,4), %xmm0
	mov 64(%rsp,%rbx,8), %rdi
	mov 192(%rsp,%rbx,8), %rsi
	call sincosf@PLT
	inc %ebx
	cmp $16, %ebx
	jb 1b
	vzeroupper
	lea -8(%rbp), %rsp
	pop %rbx
	pop %rbp
	ret
.size _ZGVeN16vvv_sincosf, .-_ZGVeN16vvv_sincosf

AVX512_UNARY_D acos
AVX512_UNARY_D acosh
AVX512_UNARY_D asin
AVX512_UNARY_D asinh
AVX512_UNARY_D atan
AVX512_UNARY_D atanh
AVX512_UNARY_D cbrt
AVX512_UNARY_D cos
AVX512_UNARY_D cosh
AVX512_UNARY_D erf
AVX512_UNARY_D erfc
AVX512_UNARY_D exp
AVX512_UNARY_D exp10
AVX512_UNARY_D exp2
AVX512_UNARY_D expm1
AVX512_UNARY_D log
AVX512_UNARY_D log10
AVX512_UNARY_D log1p
AVX512_UNARY_D log2
AVX512_UNARY_D sin
AVX512_UNARY_D sinh
AVX512_UNARY_D tan
AVX512_UNARY_D tanh

AVX512_BINARY_D atan2
AVX512_BINARY_D hypot
AVX512_BINARY_D pow

AVX512_UNARY_F acosf
AVX512_UNARY_F acoshf
AVX512_UNARY_F asinf
AVX512_UNARY_F asinhf
AVX512_UNARY_F atanf
AVX512_UNARY_F atanhf
AVX512_UNARY_F cbrtf
AVX512_UNARY_F cosf
AVX512_UNARY_F coshf
AVX512_UNARY_F erff
AVX512_UNARY_F erfcf
AVX512_UNARY_F expf
AVX512_UNARY_F exp10f
AVX512_UNARY_F exp2f
AVX512_UNARY_F expm1f
AVX512_UNARY_F logf
AVX512_UNARY_F log10f
AVX512_UNARY_F log1pf
AVX512_UNARY_F log2f
AVX512_UNARY_F sinf
AVX512_UNARY_F sinhf
AVX512_UNARY_F tanf
AVX512_UNARY_F tanhf

AVX512_BINARY_F atan2f
AVX512_BINARY_F hypotf
AVX512_BINARY_F powf

.section .note.GNU-stack,"",%progbits
