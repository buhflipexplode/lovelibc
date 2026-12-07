/*
 * Arm AArch64 Vector Procedure Call Standard (VPCS) math wrappers (<isa> = 'n').
 *
 * Mangled name grammar: _ZGVnN<vlen><params>_<fn>
 *   'n'  : AArch64 AdvSIMD (NEON) unmasked ('N') vector ABI
 *   vlen : 2 lanes for double (q0 = 2x64b), 4 or 2 lanes for float (q0 = 4x32b
 *          or d0 = 2x32b)
 *   params: 'v' = unary, 'vv' = binary
 *
 * Calling convention notes (AAELF64 / VPCS):
 *   - Every VPCS symbol is marked `.variant_pcs` so the dynamic linker enforces
 *     lazy-binding safety for extended vector register state.
 *   - Under VPCS, full 128-bit registers v8..v23 (q8..q23) are callee-saved,
 *     whereas standard scalar AAPCS64 functions (`bl \fn`) only preserve the
 *     low 64 bits d8..d15 and may clobber upper lanes of v8..v15 as well as
 *     all of v16..v23. A64_VPCS_SAVE / A64_VPCS_RESTORE therefore spill and
 *     restore all 16 full-width q8..q23 registers around scalar libm calls.
 */

.text

.macro A64_VPCS_SAVE
	stp	x29, x30, [sp, #-320]!
	mov	x29, sp
	stp	q8, q9, [sp, #16]
	stp	q10, q11, [sp, #48]
	stp	q12, q13, [sp, #80]
	stp	q14, q15, [sp, #112]
	stp	q16, q17, [sp, #144]
	stp	q18, q19, [sp, #176]
	stp	q20, q21, [sp, #208]
	stp	q22, q23, [sp, #240]
.endm

.macro A64_VPCS_RESTORE
	ldp	q8, q9, [sp, #16]
	ldp	q10, q11, [sp, #48]
	ldp	q12, q13, [sp, #80]
	ldp	q14, q15, [sp, #112]
	ldp	q16, q17, [sp, #144]
	ldp	q18, q19, [sp, #176]
	ldp	q20, q21, [sp, #208]
	ldp	q22, q23, [sp, #240]
	ldp	x29, x30, [sp], #320
.endm

.macro A64_N2V_D fn
.globl _ZGVnN2v_\fn
.variant_pcs _ZGVnN2v_\fn
.type _ZGVnN2v_\fn,%function
_ZGVnN2v_\fn:
	A64_VPCS_SAVE
	str	q0, [sp, #272]
	ldr	d0, [sp, #272]
	bl	\fn
	str	d0, [sp, #288]
	ldr	d0, [sp, #280]
	bl	\fn
	str	d0, [sp, #296]
	ldr	q0, [sp, #288]
	A64_VPCS_RESTORE
	ret
.size _ZGVnN2v_\fn, .-_ZGVnN2v_\fn
.endm

.macro A64_N2VV_D fn
.globl _ZGVnN2vv_\fn
.variant_pcs _ZGVnN2vv_\fn
.type _ZGVnN2vv_\fn,%function
_ZGVnN2vv_\fn:
	A64_VPCS_SAVE
	stp	q0, q1, [sp, #272]
	ldr	d0, [sp, #272]
	ldr	d1, [sp, #288]
	bl	\fn
	str	d0, [sp, #304]
	ldr	d0, [sp, #280]
	ldr	d1, [sp, #296]
	bl	\fn
	str	d0, [sp, #312]
	ldr	q0, [sp, #304]
	A64_VPCS_RESTORE
	ret
.size _ZGVnN2vv_\fn, .-_ZGVnN2vv_\fn
.endm

.macro A64_N4V_F fn
.globl _ZGVnN4v_\fn
.variant_pcs _ZGVnN4v_\fn
.type _ZGVnN4v_\fn,%function
_ZGVnN4v_\fn:
	A64_VPCS_SAVE
	str	q0, [sp, #272]
	ldr	s0, [sp, #272]
	bl	\fn
	str	s0, [sp, #288]
	ldr	s0, [sp, #276]
	bl	\fn
	str	s0, [sp, #292]
	ldr	s0, [sp, #280]
	bl	\fn
	str	s0, [sp, #296]
	ldr	s0, [sp, #284]
	bl	\fn
	str	s0, [sp, #300]
	ldr	q0, [sp, #288]
	A64_VPCS_RESTORE
	ret
.size _ZGVnN4v_\fn, .-_ZGVnN4v_\fn
.endm

.macro A64_N4VV_F fn
.globl _ZGVnN4vv_\fn
.variant_pcs _ZGVnN4vv_\fn
.type _ZGVnN4vv_\fn,%function
_ZGVnN4vv_\fn:
	A64_VPCS_SAVE
	stp	q0, q1, [sp, #272]
	ldr	s0, [sp, #272]
	ldr	s1, [sp, #288]
	bl	\fn
	str	s0, [sp, #304]
	ldr	s0, [sp, #276]
	ldr	s1, [sp, #292]
	bl	\fn
	str	s0, [sp, #308]
	ldr	s0, [sp, #280]
	ldr	s1, [sp, #296]
	bl	\fn
	str	s0, [sp, #312]
	ldr	s0, [sp, #284]
	ldr	s1, [sp, #300]
	bl	\fn
	str	s0, [sp, #316]
	ldr	q0, [sp, #304]
	A64_VPCS_RESTORE
	ret
.size _ZGVnN4vv_\fn, .-_ZGVnN4vv_\fn
.endm

.macro A64_N2V_F fn
.globl _ZGVnN2v_\fn
.variant_pcs _ZGVnN2v_\fn
.type _ZGVnN2v_\fn,%function
_ZGVnN2v_\fn:
	A64_VPCS_SAVE
	str	d0, [sp, #272]
	ldr	s0, [sp, #272]
	bl	\fn
	str	s0, [sp, #288]
	ldr	s0, [sp, #276]
	bl	\fn
	str	s0, [sp, #292]
	ldr	d0, [sp, #288]
	A64_VPCS_RESTORE
	ret
.size _ZGVnN2v_\fn, .-_ZGVnN2v_\fn
.endm

.macro A64_N2VV_F fn
.globl _ZGVnN2vv_\fn
.variant_pcs _ZGVnN2vv_\fn
.type _ZGVnN2vv_\fn,%function
_ZGVnN2vv_\fn:
	A64_VPCS_SAVE
	stp	d0, d1, [sp, #272]
	ldr	s0, [sp, #272]
	ldr	s1, [sp, #280]
	bl	\fn
	str	s0, [sp, #304]
	ldr	s0, [sp, #276]
	ldr	s1, [sp, #284]
	bl	\fn
	str	s0, [sp, #308]
	ldr	d0, [sp, #304]
	A64_VPCS_RESTORE
	ret
.size _ZGVnN2vv_\fn, .-_ZGVnN2vv_\fn
.endm

A64_N2V_D acos
A64_N2V_D acosh
A64_N2V_D asin
A64_N2V_D asinh
A64_N2V_D atan
A64_N2V_D atanh
A64_N2V_D cbrt
A64_N2V_D cos
A64_N2V_D cosh
A64_N2V_D erf
A64_N2V_D erfc
A64_N2V_D exp
A64_N2V_D exp10
A64_N2V_D exp2
A64_N2V_D expm1
A64_N2V_D log
A64_N2V_D log10
A64_N2V_D log1p
A64_N2V_D log2
A64_N2V_D sin
A64_N2V_D sinh
A64_N2V_D tan
A64_N2V_D tanh

A64_N2VV_D atan2
A64_N2VV_D hypot
A64_N2VV_D pow

A64_N4V_F acosf
A64_N4V_F acoshf
A64_N4V_F asinf
A64_N4V_F asinhf
A64_N4V_F atanf
A64_N4V_F atanhf
A64_N4V_F cbrtf
A64_N4V_F cosf
A64_N4V_F coshf
A64_N4V_F erff
A64_N4V_F erfcf
A64_N4V_F expf
A64_N4V_F exp10f
A64_N4V_F exp2f
A64_N4V_F expm1f
A64_N4V_F logf
A64_N4V_F log10f
A64_N4V_F log1pf
A64_N4V_F log2f
A64_N4V_F sinf
A64_N4V_F sinhf
A64_N4V_F tanf
A64_N4V_F tanhf

A64_N4VV_F atan2f
A64_N4VV_F hypotf
A64_N4VV_F powf

A64_N2V_F acosf
A64_N2V_F acoshf
A64_N2V_F asinf
A64_N2V_F asinhf
A64_N2V_F atanf
A64_N2V_F atanhf
A64_N2V_F cbrtf
A64_N2V_F cosf
A64_N2V_F coshf
A64_N2V_F erff
A64_N2V_F erfcf
A64_N2V_F expf
A64_N2V_F exp10f
A64_N2V_F exp2f
A64_N2V_F expm1f
A64_N2V_F logf
A64_N2V_F log10f
A64_N2V_F log1pf
A64_N2V_F log2f
A64_N2V_F sinf
A64_N2V_F sinhf
A64_N2V_F tanf
A64_N2V_F tanhf

A64_N2VV_F atan2f
A64_N2VV_F hypotf
A64_N2VV_F powf

.section .note.GNU-stack,"",%progbits
