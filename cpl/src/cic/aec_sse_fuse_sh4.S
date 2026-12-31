/*
 * Fused filter + deferred adaptation, masked filter, masked gain spectrum, masked copy,
 * zero-block check, and peak-block kernels for the SH4 FPU (SH7785, SH-4A, little endian).
 * What they compute is the #ifndef __SH4__ C reference in aec_sse_fuse.c, operation by
 * operation. Leaf code, position independent, no relocations. Complex values are (re, im).
 *
 * FPSCR.SZ = 1: fmov moves a pair of single-precision registers at 8-byte-aligned addresses
 * (lower address in the even register). Bank-1 pairs xd0..xd6 hold four bins' adaptation
 * gains G[i..i+3] across the block loop.
 */
	.text

	.macro	FUNC name
	.align	2
	.global	\name
	.type	\name,@function
\name:
	.endm

/* void aec_k_filter_adapt(float *y, const float *const *xp, float *const *w, const float *g,
 *                         int blocks, int n, const uint32_t g_mask[3], const uint32_t w_mask[3])
 * For each block k = 0..blocks-1:
 *   w[k] += g * conj(xp[k + 1])          (exact aec_k_mac_conj rounding; skipped when g_mask bit is 0)
 *   y    += xp[k] * w[k]                 (exact aec_k_filter rounding; skipped as 0 when both g_mask & w_mask bits are 0)
 * Processes 4 complex bins (32 bytes) per outer pass so X and W stream through cache once; tail n % 4 one by one.
 * blocks > 0, 0 < n <= 259, every array at 8 bytes. */
	FUNC	aec_k_filter_adapt
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	mov.l	r12,@-r15
	mov.l	r13,@-r15
	mov.l	r14,@-r15
	sts.l	fpscr,@-r15
	fmov.s	fr12,@-r15
	fmov.s	fr13,@-r15
	fmov.s	fr14,@-r15
	fmov.s	fr15,@-r15
	mov.l	@(48,r15),r12
	mov.l	@(52,r15),r13
	mov	#0x14,r1
	shll16	r1
	lds	r1,fpscr
	mov	#0,r11
	shlr2	r13
	tst	r13,r13
	bt	4f
	mov.l	@(56,r15),r1
	mov.l	@r1,r14
	mov	#32,r1
	cmp/hi	r1,r13
	bf	2f
	mov	#32,r13
2:
	fldi0	fr4
	fldi0	fr5
	fldi0	fr6
	fldi0	fr7
	fldi0	fr8
	fldi0	fr9
	fldi0	fr10
	fldi0	fr11
	shlr	r14
	bf	12f
	fmov	@r7+,xd0
	fmov	@r7+,xd2
	fmov	@r7+,xd4
	fmov	@r7+,xd6
	mov	#8,r0
	mov	r5,r1
	mov	r6,r2
	mov	r12,r3
	mov.l	@r1+,r8
	add	r11,r8
	add	#32,r8
	.align	2
3:
	mov	r8,r10
	add	#-32,r10
	mov.l	@r1+,r8
	mov.l	@r2+,r9
	add	r11,r8
	add	r11,r9
	fmov	@r8+,dr0
	fmov	@r9,dr12
	fmov	xd0,dr2
	fmac	fr0,fr2,fr12
	fmac	fr0,fr3,fr13
	fmul	fr1,fr2
	fmul	fr1,fr3
	fmov	@r10+,dr0
	fmov	@(r0,r9),dr14
	fsub	fr2,fr13
	fadd	fr3,fr12
	fmov	dr12,@r9
	fmac	fr0,fr12,fr4
	fmac	fr0,fr13,fr5
	fmul	fr1,fr12
	fmul	fr1,fr13
	fmov	@r8+,dr0
	fmov	xd2,dr2
	fmac	fr0,fr2,fr14
	fmac	fr0,fr3,fr15
	fadd	fr12,fr5
	fsub	fr13,fr4
	fmul	fr1,fr2
	fmul	fr1,fr3
	fmov	@r10+,dr0
	fsub	fr2,fr15
	fadd	fr3,fr14
	fmov	dr14,@(r0,r9)
	fmac	fr0,fr14,fr6
	fmac	fr0,fr15,fr7
	fmul	fr1,fr14
	fmul	fr1,fr15
	add	#16,r9
	fadd	fr14,fr7
	fsub	fr15,fr6
	fmov	@r8+,dr0
	fmov	@r9,dr12
	fmov	xd4,dr2
	fmac	fr0,fr2,fr12
	fmac	fr0,fr3,fr13
	fmul	fr1,fr2
	fmul	fr1,fr3
	fmov	@r10+,dr0
	fmov	@(r0,r9),dr14
	fsub	fr2,fr13
	fadd	fr3,fr12
	fmov	dr12,@r9
	fmac	fr0,fr12,fr8
	fmac	fr0,fr13,fr9
	fmul	fr1,fr12
	fmul	fr1,fr13
	fmov	@r8+,dr0
	fmov	xd6,dr2
	fmac	fr0,fr2,fr14
	fmac	fr0,fr3,fr15
	fadd	fr12,fr9
	fsub	fr13,fr8
	fmul	fr1,fr2
	fmul	fr1,fr3
	fmov	@r10+,dr0
	fsub	fr2,fr15
	fadd	fr3,fr14
	fmov	dr14,@(r0,r9)
	fmac	fr0,fr14,fr10
	fmac	fr0,fr15,fr11
	fmul	fr1,fr14
	fmul	fr1,fr15
	add	#16,r9
	pref	@r8
	pref	@r9
	fadd	fr14,fr11
	fsub	fr15,fr10
	dt	r3
	bf	3b
	bra	14f
	nop
12:
	add	#32,r7
	mov.l	@(60,r15),r1
	mov	r11,r0
	shlr2	r0
	shlr2	r0
	shlr	r0
	mov	#31,r2
	cmp/hi	r2,r0
	bf	120f
	add	#4,r1
	add	#-32,r0
120:
	mov.l	@r1,r1
	neg	r0,r0
	shld	r0,r1
	mov	#1,r0
	tst	r0,r1
	bt	14f
	mov	r5,r1
	mov	r6,r2
	mov	r12,r3
	.align	2
13:
	mov.l	@r1+,r8
	mov.l	@r2+,r9
	add	r11,r8
	add	r11,r9
	fmov	@r8+,dr0
	fmov	@r9+,dr2
	fmac	fr0,fr2,fr4
	fmac	fr0,fr3,fr5
	fmul	fr1,fr2
	fmul	fr1,fr3
	fmov	@r8+,dr0
	fmov	@r9+,dr12
	fmac	fr0,fr12,fr6
	fmac	fr0,fr13,fr7
	fmul	fr1,fr12
	fmul	fr1,fr13
	fadd	fr2,fr5
	fsub	fr3,fr4
	fmov	@r8+,dr0
	fmov	@r9+,dr2
	fmac	fr0,fr2,fr8
	fmac	fr0,fr3,fr9
	fmul	fr1,fr2
	fmul	fr1,fr3
	fadd	fr12,fr7
	fsub	fr13,fr6
	fmov	@r8+,dr0
	fmov	@r9+,dr12
	fmac	fr0,fr12,fr10
	fmac	fr0,fr13,fr11
	fmul	fr1,fr12
	fmul	fr1,fr13
	pref	@r8
	pref	@r9
	fadd	fr2,fr9
	fsub	fr3,fr8
	fadd	fr12,fr11
	fsub	fr13,fr10
	dt	r3
	bf	13b
14:
	fmov	dr4,@r4
	add	#8,r4
	fmov	dr6,@r4
	add	#8,r4
	fmov	dr8,@r4
	add	#8,r4
	fmov	dr10,@r4
	add	#8,r4
	dt	r13
	bf.s	2b
	add	#32,r11
	mov.l	@(52,r15),r13
	shlr2	r13
	mov	#32,r1
	cmp/hi	r1,r13
	bf	4f
	shll2	r1
	shll2	r1
	shll	r1
	cmp/eq	r1,r11
	bf	4f
	add	#-32,r13
	mov.l	@(56,r15),r1
	bra	2b
	mov.l	@(4,r1),r14
4:
	mov.l	@(52,r15),r13
	mov	#3,r0
	and	r0,r13
	tst	r13,r13
	bt	7f
	mov.l	@(56,r15),r1
	mov.l	@(8,r1),r14
	mov.l	@(60,r15),r1
	mov.l	@(8,r1),r10
5:
	fldi0	fr4
	fldi0	fr5
	shlr	r14
	bf	15f
	shlr	r10
	fmov	@r7+,xd0
	mov	r5,r1
	mov	r6,r2
	mov	r12,r3
	mov.l	@r1+,r8
	add	r11,r8
	add	#8,r8
	mov.l	r10,@-r15
	.align	2
6:
	mov	r8,r10
	add	#-8,r10
	mov.l	@r1+,r8
	mov.l	@r2+,r9
	add	r11,r8
	add	r11,r9
	fmov	@r8+,dr0
	fmov	@r9,dr12
	fmov	xd0,dr2
	fmac	fr0,fr2,fr12
	fmac	fr0,fr3,fr13
	fmul	fr1,fr2
	fmul	fr1,fr3
	fmov	@r10+,dr0
	fsub	fr2,fr13
	fadd	fr3,fr12
	fmov	dr12,@r9
	fmac	fr0,fr12,fr4
	fmac	fr0,fr13,fr5
	fmul	fr1,fr12
	fmul	fr1,fr13
	fadd	fr12,fr5
	dt	r3
	bf.s	6b
	fsub	fr13,fr4
	bra	17f
	mov.l	@r15+,r10
15:
	add	#8,r7
	shlr	r10
	bf	17f
	mov	r5,r1
	mov	r6,r2
	mov	r12,r3
	.align	2
16:
	mov.l	@r1+,r8
	mov.l	@r2+,r9
	add	r11,r8
	add	r11,r9
	fmov	@r8+,dr0
	fmov	@r9+,dr2
	fmac	fr0,fr2,fr4
	fmac	fr0,fr3,fr5
	fmul	fr1,fr2
	fmul	fr1,fr3
	fadd	fr2,fr5
	dt	r3
	bf.s	16b
	fsub	fr3,fr4
17:
	fmov	dr4,@r4
	add	#8,r4
	dt	r13
	bf.s	5b
	add	#8,r11
7:
	fschg
	fmov.s	@r15+,fr15
	fmov.s	@r15+,fr14
	fmov.s	@r15+,fr13
	fmov.s	@r15+,fr12
	lds.l	@r15+,fpscr
	mov.l	@r15+,r14
	mov.l	@r15+,r13
	mov.l	@r15+,r12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8

/* void aec_k_filter_masked(float *y, const float *const *x, const float *const *w,
 *                          int blocks, int n, const uint32_t w_mask[3])
 * Exact aec_k_filter, skipping 4-bin groups and tail bins whose w_mask bit is 0 (writing +0.0f).
 * blocks > 0, 0 < n <= 259, every array at 8 bytes. */
	FUNC	aec_k_filter_masked
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r11,@-r15
	mov.l	r12,@-r15
	mov.l	r13,@-r15
	mov.l	r14,@-r15
	sts.l	fpscr,@-r15
	fmov.s	fr12,@-r15
	fmov.s	fr13,@-r15
	mov	r7,r12
	mov.l	@(36,r15),r13
	mov	#0x14,r1
	shll16	r1
	lds	r1,fpscr
	mov	#0,r11
	shlr2	r13
	tst	r13,r13
	bt	4f
	mov.l	@(40,r15),r1
	mov.l	@r1,r14
	mov	#32,r1
	cmp/hi	r1,r13
	bf	2f
	mov	#32,r13
2:
	fldi0	fr4
	fldi0	fr5
	fldi0	fr6
	fldi0	fr7
	fldi0	fr8
	fldi0	fr9
	fldi0	fr10
	fldi0	fr11
	shlr	r14
	bf	30f
	mov	r5,r1
	mov	r6,r2
	mov	r12,r3
	.align	2
3:
	mov.l	@r1+,r8
	mov.l	@r2+,r9
	add	r11,r8
	add	r11,r9
	fmov	@r8+,dr0
	fmov	@r9+,dr2
	fmac	fr0,fr2,fr4
	fmac	fr0,fr3,fr5
	fmul	fr1,fr2
	fmul	fr1,fr3
	fmov	@r8+,dr0
	fmov	@r9+,dr12
	fmac	fr0,fr12,fr6
	fmac	fr0,fr13,fr7
	fmul	fr1,fr12
	fmul	fr1,fr13
	fadd	fr2,fr5
	fsub	fr3,fr4
	fmov	@r8+,dr0
	fmov	@r9+,dr2
	fmac	fr0,fr2,fr8
	fmac	fr0,fr3,fr9
	fmul	fr1,fr2
	fmul	fr1,fr3
	fadd	fr12,fr7
	fsub	fr13,fr6
	fmov	@r8+,dr0
	fmov	@r9+,dr12
	fmac	fr0,fr12,fr10
	fmac	fr0,fr13,fr11
	fmul	fr1,fr12
	fmul	fr1,fr13
	pref	@r8
	pref	@r9
	fadd	fr2,fr9
	fsub	fr3,fr8
	fadd	fr12,fr11
	fsub	fr13,fr10
	dt	r3
	bf	3b
30:
	fmov	dr4,@r4
	add	#8,r4
	fmov	dr6,@r4
	add	#8,r4
	fmov	dr8,@r4
	add	#8,r4
	fmov	dr10,@r4
	add	#8,r4
	dt	r13
	bf.s	2b
	add	#32,r11
	mov.l	@(36,r15),r13
	shlr2	r13
	mov	#32,r1
	cmp/hi	r1,r13
	bf	4f
	shll2	r1
	shll2	r1
	shll	r1
	cmp/eq	r1,r11
	bf	4f
	add	#-32,r13
	mov.l	@(40,r15),r1
	bra	2b
	mov.l	@(4,r1),r14
4:
	mov.l	@(36,r15),r13
	mov	#3,r0
	and	r0,r13
	tst	r13,r13
	bt	7f
	mov.l	@(40,r15),r1
	mov.l	@(8,r1),r14
5:
	fldi0	fr4
	fldi0	fr5
	shlr	r14
	bf	60f
	mov	r5,r1
	mov	r6,r2
	mov	r12,r3
	.align	2
6:
	mov.l	@r1+,r8
	mov.l	@r2+,r9
	add	r11,r8
	add	r11,r9
	fmov	@r8+,dr0
	fmov	@r9+,dr2
	fmac	fr0,fr2,fr4
	fmac	fr0,fr3,fr5
	fmul	fr1,fr2
	fmul	fr1,fr3
	fadd	fr2,fr5
	dt	r3
	bf.s	6b
	fsub	fr3,fr4
60:
	fmov	dr4,@r4
	add	#8,r4
	dt	r13
	bf.s	5b
	add	#8,r11
7:
	fschg
	fmov.s	@r15+,fr13
	fmov.s	@r15+,fr12
	lds.l	@r15+,fpscr
	mov.l	@r15+,r14
	mov.l	@r15+,r13
	mov.l	@r15+,r12
	mov.l	@r15+,r11
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8

/* int aec_k_is_zero(const float *x, int n)
 * Returns 1 if all 2*n floats at x are +0.0f or -0.0f, else 0. Works at 4-byte alignment. */
	FUNC	aec_k_is_zero
	cmp/pl	r5
	bf	8f
	shll	r5
	mov	r5,r3
	shlr2	r3
	tst	r3,r3
	bt	2f
	.align	2
1:
	mov.l	@r4+,r0
	mov.l	@r4+,r1
	or	r1,r0
	mov.l	@r4+,r2
	or	r2,r0
	mov.l	@r4+,r1
	or	r1,r0
	shll	r0
	tst	r0,r0
	bf	9f
	dt	r3
	bf	1b
2:
	mov	#3,r0
	and	r0,r5
	tst	r5,r5
	bt	8f
3:
	mov.l	@r4+,r0
	shll	r0
	tst	r0,r0
	bf	9f
	dt	r5
	bf	3b
8:
	rts
	mov	#1,r0
9:
	rts
	mov	#0,r0

/* int aec_k_calc_g_masked(float *g, const float *e, const float *ref_pow, const float *floor_p,
 *                         const float *inv_pow, const float *mu, int n, uint32_t mask[3])
 * For each 4-bin group j (0..(n>>2)-1), checks if any of the 4 bins has ref_pow > 2*floor_p && mu != 0.
 * If none, skips writing g (and reading e/inv_pow) and leaves mask bit 0.
 * If any, sets mask bit 1 and writes all 4 complex bins of g (0.0f for inactive bins in that group).
 * Tail bins n % 4 are recorded in mask[2] and written only when active.
 * Returns mask[0] | mask[1] | mask[2]. Works at 4-byte alignment; n <= 259. */
	FUNC	aec_k_calc_g_masked
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	mov.l	r12,@-r15
	sts.l	fpscr,@-r15
	mov.l	@(24,r15),r1
	mov.l	@(28,r15),r2
	mov.l	@(32,r15),r11
	mov.l	@(36,r15),r10
	mov	#0,r0
	mov.l	r0,@r10
	mov.l	r0,@(4,r10)
	mov.l	r0,@(8,r10)
	cmp/pl	r11
	bf	9f
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	fldi0	fr4
	mov	r11,r3
	shlr2	r3
	tst	r3,r3
	bt	5f
	mov	#0,r12
	mov	#32,r0
	cmp/hi	r0,r3
	bf	1f
	mov	r3,r12
	add	#-32,r12
	mov	#32,r3
1:
	mov	#1,r8
	mov	#0,r9
	.align	2
2:
	mov	#0,r0
	fmov.s	@r7+,fr0
	fmov.s	@r6+,fr1
	fadd	fr0,fr0
	fcmp/gt	fr0,fr1
	bf	20f
	fmov.s	@r2,fr3
	fcmp/eq	fr4,fr3
	bt	20f
	or	#1,r0
20:
	add	#4,r2
	fmov.s	@r7+,fr0
	fmov.s	@r6+,fr1
	fadd	fr0,fr0
	fcmp/gt	fr0,fr1
	bf	21f
	fmov.s	@r2,fr3
	fcmp/eq	fr4,fr3
	bt	21f
	or	#2,r0
21:
	add	#4,r2
	fmov.s	@r7+,fr0
	fmov.s	@r6+,fr1
	fadd	fr0,fr0
	fcmp/gt	fr0,fr1
	bf	22f
	fmov.s	@r2,fr3
	fcmp/eq	fr4,fr3
	bt	22f
	or	#4,r0
22:
	add	#4,r2
	fmov.s	@r7+,fr0
	fmov.s	@r6+,fr1
	fadd	fr0,fr0
	fcmp/gt	fr0,fr1
	bf	23f
	fmov.s	@r2,fr3
	fcmp/eq	fr4,fr3
	bt	23f
	or	#8,r0
23:
	add	#4,r2
	tst	r0,r0
	bf	3f
	add	#32,r4
	add	#32,r5
	bra	4f
	add	#16,r1
3:
	or	r8,r9
	add	#-16,r2
	mov.l	r8,@-r15
	mov	#4,r8
30:
	shlr	r0
	bf	31f
	fmov.s	@r1+,fr2
	fmov.s	@r2+,fr3
	fmul	fr2,fr3
	fmov.s	@r5+,fr0
	fmov.s	@r5+,fr1
	fmul	fr3,fr0
	fmul	fr3,fr1
	fmov.s	fr0,@r4
	add	#4,r4
	fmov.s	fr1,@r4
	bra	32f
	add	#4,r4
31:
	add	#4,r1
	add	#4,r2
	add	#8,r5
	fmov.s	fr4,@r4
	add	#4,r4
	fmov.s	fr4,@r4
	add	#4,r4
32:
	dt	r8
	bf	30b
	mov.l	@r15+,r8
4:
	dt	r3
	bf.s	2b
	shll	r8
	mov.l	r9,@r10
	tst	r12,r12
	bt	5f
	add	#4,r10
	mov	r12,r3
	bra	1b
	mov	#0,r12
5:
	mov.l	@(36,r15),r10
	mov	r11,r3
	mov	#3,r0
	and	r0,r3
	tst	r3,r3
	bt	8f
	mov	#1,r8
	mov	#0,r9
	.align	2
6:
	fmov.s	@r7+,fr0
	fmov.s	@r6+,fr1
	fadd	fr0,fr0
	fcmp/gt	fr0,fr1
	bf	7f
	fmov.s	@r2+,fr3
	fcmp/eq	fr4,fr3
	bt	70f
	fmov.s	@r1+,fr2
	fmul	fr2,fr3
	fmov.s	@r5+,fr0
	fmov.s	@r5+,fr1
	fmul	fr3,fr0
	fmul	fr3,fr1
	fmov.s	fr0,@r4
	add	#4,r4
	fmov.s	fr1,@r4
	add	#4,r4
	or	r8,r9
	dt	r3
	bf.s	6b
	shll	r8
	bra	79f
	nop
7:
	add	#4,r2
70:
	add	#4,r1
	add	#8,r5
	add	#8,r4
	dt	r3
	bf.s	6b
	shll	r8
79:
	mov.l	r9,@(8,r10)
8:
	mov.l	@r10,r0
	mov.l	@(4,r10),r1
	mov.l	@(8,r10),r2
	or	r1,r0
	or	r2,r0
9:
	lds.l	@r15+,fpscr
	mov.l	@r15+,r12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8

/* void aec_k_copy_masked(float *dst, const float *src, const uint32_t mask[3], int n)
 * Copies only the 4-bin groups (32 bytes) and tail bins (8 bytes) whose mask bits are 1.
 * Both arrays 8-byte aligned; n <= 259. */
	FUNC	aec_k_copy_masked
	sts.l	fpscr,@-r15
	mov	#0x14,r0
	shll16	r0
	lds	r0,fpscr
	mov	r4,r0
	sub	r5,r0
	add	#-8,r0
	mov	r5,r3
	mov.l	@r6,r1
	tst	r1,r1
	bt	2f
	.align	2
1:
	shlr	r1
	bf	10f
	fmov	@r5+,dr0
	fmov	dr0,@(r0,r5)
	fmov	@r5+,dr2
	fmov	dr2,@(r0,r5)
	fmov	@r5+,dr4
	fmov	dr4,@(r0,r5)
	fmov	@r5+,dr6
	fmov	dr6,@(r0,r5)
	tst	r1,r1
	bf	1b
	bra	2f
	nop
10:
	bra	1b
	add	#32,r5
2:
	mov.l	@(4,r6),r1
	tst	r1,r1
	bt	4f
	mov	#4,r2
	shll8	r2
	mov	r3,r5
	add	r2,r5
	.align	2
3:
	shlr	r1
	bf	30f
	fmov	@r5+,dr0
	fmov	dr0,@(r0,r5)
	fmov	@r5+,dr2
	fmov	dr2,@(r0,r5)
	fmov	@r5+,dr4
	fmov	dr4,@(r0,r5)
	fmov	@r5+,dr6
	fmov	dr6,@(r0,r5)
	tst	r1,r1
	bf	3b
	bra	4f
	nop
30:
	bra	3b
	add	#32,r5
4:
	mov.l	@(8,r6),r1
	tst	r1,r1
	bt	9f
	mov	#-4,r2
	and	r7,r2
	shll2	r2
	shll	r2
	mov	r3,r5
	add	r2,r5
	.align	2
5:
	shlr	r1
	bf	50f
	fmov	@r5+,dr0
	fmov	dr0,@(r0,r5)
	tst	r1,r1
	bf	5b
	bra	9f
	nop
50:
	bra	5b
	add	#8,r5
9:
	rts
	lds.l	@r15+,fpscr

/* int aec_k_peak_bin_adapt(float *const *w, const float *const *xa, const float *g_bin, int off_bytes, int max_blocks)
 * Returns argmax_{k=0..max_blocks-1} (|w_new.re| + |w_new.im|) where w_new = w[k][bin] + g_bin * conj(xa[k][bin]),
 * using exact aec_k_mac_conj fmac rounding, without modifying w. Every array at 8 bytes. */
	FUNC	aec_k_peak_bin_adapt
	mov.l	@r15,r1
	sts.l	fpscr,@-r15
	mov	#0,r0
	cmp/pl	r1
	bf	9f
	mov	#0x14,r2
	shll16	r2
	lds	r2,fpscr
	fmov	@r6,dr2
	mov	r1,r6
	fldi0	fr6
	mov	#0,r3
	.align	2
1:
	mov.l	@r4+,r1
	mov.l	@r5+,r2
	add	r7,r1
	add	r7,r2
	fmov	@r1,dr4
	fmov	@r2,dr0
	fmov	dr2,dr8
	fmac	fr0,fr8,fr4
	fmac	fr0,fr9,fr5
	fmul	fr1,fr8
	fmul	fr1,fr9
	fsub	fr8,fr5
	fadd	fr9,fr4
	fabs	fr4
	fabs	fr5
	fadd	fr5,fr4
	fcmp/gt	fr6,fr4
	bf	2f
	fmov	fr4,fr6
	mov	r3,r0
2:
	add	#1,r3
	cmp/ge	r6,r3
	bf	1b
9:
	rts
	lds.l	@r15+,fpscr

/* int aec_k_peak_bin(float *const *w, int off_bytes, int max_blocks)
 * Returns argmax_{k=0..max_blocks-1} (|w[k][bin].re| + |w[k][bin].im|); works at 4-byte alignment. */
	FUNC	aec_k_peak_bin
	sts.l	fpscr,@-r15
	mov	#0,r0
	cmp/pl	r6
	bf	9f
	mov	#0x04,r1
	shll16	r1
	lds	r1,fpscr
	fldi0	fr6
	mov	#0,r3
	.align	2
1:
	mov.l	@r4+,r1
	add	r5,r1
	fmov.s	@r1+,fr0
	fmov.s	@r1,fr1
	fabs	fr0
	fabs	fr1
	fadd	fr1,fr0
	fcmp/gt	fr6,fr0
	bf	2f
	fmov	fr0,fr6
	mov	r3,r0
2:
	add	#1,r3
	cmp/ge	r6,r3
	bf	1b
9:
	rts
	lds.l	@r15+,fpscr
