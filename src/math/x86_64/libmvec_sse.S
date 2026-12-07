/*
 * SysV x86-64 Vector Function ABI wrappers — 128-bit SSE2/SSE4 (<isa> = 'b').
 *
 * Mangled name grammar: _ZGV<isa><mask><vlen><params>_<fn>
 *   <isa>    : 'b' = 128-bit XMM (SSE2), 'c' = AVX, 'd' = AVX2, 'e' = AVX-512F
 *   <mask>   : 'N' = unmasked ('M' = masked)
 *   <vlen>   : 2 lanes for double (2x64b), 4 lanes for float (4x32b)
 *   <params> : 'v' per vector operand ('v' = unary, 'vv' = binary, 'vvv' = sincos)
 *
 * Calling convention notes:
 *   - All XMM registers are caller-saved in SysV x86-64, so vector inputs are
 *     spilled to a 16-byte-aligned stack frame across scalar libm @PLT calls.
 *   - For _ZGVbN2vvv_sincos, %xmm0 holds 2 doubles, %xmm1 holds 2 sin* pointers,
 *     and %xmm2 holds 2 cos* pointers.
 *   - For _ZGVbN4vvv_sincosf, %xmm0 holds 4 floats while 4x64-bit sin* pointers
 *     arrive in (%xmm1, %xmm2) and 4x64-bit cos* pointers in (%xmm3, %xmm4).
 */

.text

.macro SSE_UNARY_D fn
.globl _ZGVbN2v_\fn
.type _ZGVbN2v_\fn,@function
_ZGVbN2v_\fn:
	sub $40, %rsp
	movups %xmm0, (%rsp)
	call \fn@PLT
	movsd %xmm0, 16(%rsp)
	movsd 8(%rsp), %xmm0
	call \fn@PLT
	movsd %xmm0, 24(%rsp)
	movups 16(%rsp), %xmm0
	add $40, %rsp
	ret
.size _ZGVbN2v_\fn, .-_ZGVbN2v_\fn
.endm

.macro SSE_BINARY_D fn
.globl _ZGVbN2vv_\fn
.type _ZGVbN2vv_\fn,@function
_ZGVbN2vv_\fn:
	sub $56, %rsp
	movups %xmm0, (%rsp)
	movups %xmm1, 16(%rsp)
	call \fn@PLT
	movsd %xmm0, 32(%rsp)
	movsd 8(%rsp), %xmm0
	movsd 24(%rsp), %xmm1
	call \fn@PLT
	movsd %xmm0, 40(%rsp)
	movups 32(%rsp), %xmm0
	add $56, %rsp
	ret
.size _ZGVbN2vv_\fn, .-_ZGVbN2vv_\fn
.endm

.macro SSE_UNARY_F fn
.globl _ZGVbN4v_\fn
.type _ZGVbN4v_\fn,@function
_ZGVbN4v_\fn:
	push %rbx
	sub $32, %rsp
	movups %xmm0, (%rsp)
	xor %ebx, %ebx
1:
	movss (%rsp,%rbx,4), %xmm0
	call \fn@PLT
	movss %xmm0, 16(%rsp,%rbx,4)
	inc %ebx
	cmp $4, %ebx
	jb 1b
	movups 16(%rsp), %xmm0
	add $32, %rsp
	pop %rbx
	ret
.size _ZGVbN4v_\fn, .-_ZGVbN4v_\fn
.endm

.macro SSE_BINARY_F fn
.globl _ZGVbN4vv_\fn
.type _ZGVbN4vv_\fn,@function
_ZGVbN4vv_\fn:
	push %rbx
	sub $48, %rsp
	movups %xmm0, (%rsp)
	movups %xmm1, 16(%rsp)
	xor %ebx, %ebx
1:
	movss (%rsp,%rbx,4), %xmm0
	movss 16(%rsp,%rbx,4), %xmm1
	call \fn@PLT
	movss %xmm0, 32(%rsp,%rbx,4)
	inc %ebx
	cmp $4, %ebx
	jb 1b
	movups 32(%rsp), %xmm0
	add $48, %rsp
	pop %rbx
	ret
.size _ZGVbN4vv_\fn, .-_ZGVbN4vv_\fn
.endm

.globl _ZGVbN2vvv_sincos
.type _ZGVbN2vvv_sincos,@function
_ZGVbN2vvv_sincos:
	sub $56, %rsp
	movups %xmm0, (%rsp)
	movups %xmm1, 16(%rsp)
	movups %xmm2, 32(%rsp)
	mov 16(%rsp), %rdi
	mov 32(%rsp), %rsi
	call sincos@PLT
	movsd 8(%rsp), %xmm0
	mov 24(%rsp), %rdi
	mov 40(%rsp), %rsi
	call sincos@PLT
	add $56, %rsp
	ret
.size _ZGVbN2vvv_sincos, .-_ZGVbN2vvv_sincos

.globl _ZGVbN4vvv_sincosf
.type _ZGVbN4vvv_sincosf,@function
_ZGVbN4vvv_sincosf:
	push %rbx
	sub $80, %rsp
	movups %xmm0, (%rsp)
	movups %xmm1, 16(%rsp)
	movups %xmm2, 32(%rsp)
	movups %xmm3, 48(%rsp)
	movups %xmm4, 64(%rsp)
	xor %ebx, %ebx
1:
	movss (%rsp,%rbx,4), %xmm0
	mov 16(%rsp,%rbx,8), %rdi
	mov 48(%rsp,%rbx,8), %rsi
	call sincosf@PLT
	inc %ebx
	cmp $4, %ebx
	jb 1b
	add $80, %rsp
	pop %rbx
	ret
.size _ZGVbN4vvv_sincosf, .-_ZGVbN4vvv_sincosf

SSE_UNARY_D acos
SSE_UNARY_D acosh
SSE_UNARY_D asin
SSE_UNARY_D asinh
SSE_UNARY_D atan
SSE_UNARY_D atanh
SSE_UNARY_D cbrt
SSE_UNARY_D cos
SSE_UNARY_D cosh
SSE_UNARY_D erf
SSE_UNARY_D erfc
SSE_UNARY_D exp
SSE_UNARY_D exp10
SSE_UNARY_D exp2
SSE_UNARY_D expm1
SSE_UNARY_D log
SSE_UNARY_D log10
SSE_UNARY_D log1p
SSE_UNARY_D log2
SSE_UNARY_D sin
SSE_UNARY_D sinh
SSE_UNARY_D tan
SSE_UNARY_D tanh

SSE_BINARY_D atan2
SSE_BINARY_D hypot
SSE_BINARY_D pow

SSE_UNARY_F acosf
SSE_UNARY_F acoshf
SSE_UNARY_F asinf
SSE_UNARY_F asinhf
SSE_UNARY_F atanf
SSE_UNARY_F atanhf
SSE_UNARY_F cbrtf
SSE_UNARY_F cosf
SSE_UNARY_F coshf
SSE_UNARY_F erff
SSE_UNARY_F erfcf
SSE_UNARY_F expf
SSE_UNARY_F exp10f
SSE_UNARY_F exp2f
SSE_UNARY_F expm1f
SSE_UNARY_F logf
SSE_UNARY_F log10f
SSE_UNARY_F log1pf
SSE_UNARY_F log2f
SSE_UNARY_F sinf
SSE_UNARY_F sinhf
SSE_UNARY_F tanf
SSE_UNARY_F tanhf

SSE_BINARY_F atan2f
SSE_BINARY_F hypotf
SSE_BINARY_F powf

.section .note.GNU-stack,"",%progbits
