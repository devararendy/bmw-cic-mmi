/*
 * SH-4A (SH7785, little-endian) kernels for hot libsse functions hooked by aec_sse_fast.c.
 * Leaf code, position independent, no relocations. Each kernel reproduces the library's
 * IEEE-754 single-precision operations in the exact same order (no fused fmac where the
 * library uses fmul + fadd). Host C equivalents live in aec_sse_lib.c (#ifndef __SH4__).
 */
	.text

	.macro	FUNC name
	.align	2
	.global	\name
	.type	\name,@function
\name:
	.endm

/* void aec_k_vmul(float *dst, const float *a, const float *b, int n) */
	FUNC	aec_k_vmul
	sts.l	fpscr,@-r15
	cmp/pl	r7
	bf	9f
	mov	r4,r0
	or	r5,r0
	or	r6,r0
	tst	#7,r0
	bf.s	5f
	mov	#0x04,r1
	mov	#0x14,r1
	shll16	r1
	lds	r1,fpscr
	mov	r4,r0
	sub	r5,r0
	add	#-8,r0
	mov	r7,r1
	shlr2	r1
	shlr	r1
	tst	r1,r1
	bt	2f
	.align	2
1:
	fmov	@r5+,dr0
	fmov	@r6+,dr2
	fmul	fr2,fr0
	fmul	fr3,fr1
	fmov	@r6+,dr6
	fmov	dr0,@(r0,r5)
	fmov	@r5+,dr4
	fmul	fr6,fr4
	fmul	fr7,fr5
	fmov	@r6+,dr10
	fmov	dr4,@(r0,r5)
	fmov	@r5+,dr8
	fmul	fr10,fr8
	fmul	fr11,fr9
	fmov	@r6+,dr2
	fmov	dr8,@(r0,r5)
	fmov	@r5+,dr0
	fmul	fr2,fr0
	fmul	fr3,fr1
	dt	r1
	bf.s	1b
	fmov	dr0,@(r0,r5)
2:
	mov	#7,r1
	and	r1,r7
	mov	r7,r1
	shlr	r1
	tst	r1,r1
	bt	4f
3:
	fmov	@r5+,dr0
	fmov	@r6+,dr2
	fmul	fr2,fr0
	fmul	fr3,fr1
	dt	r1
	bf.s	3b
	fmov	dr0,@(r0,r5)
4:
	mov	#1,r1
	tst	r1,r7
	bt	9f
	fschg
	add	#8,r0
	fmov.s	@r5,fr0
	fmov.s	@r6,fr1
	fmul	fr1,fr0
	bra	9f
	fmov.s	fr0,@(r0,r5)
5:
	shll16	r1
	lds	r1,fpscr
	mov	r4,r0
	sub	r5,r0
	add	#-4,r0
	mov	r7,r1
	shlr2	r1
	tst	r1,r1
	bt	7f
	.align	2
6:
	fmov.s	@r5+,fr0
	fmov.s	@r6+,fr1
	fmul	fr1,fr0
	fmov.s	@r6+,fr3
	fmov.s	fr0,@(r0,r5)
	fmov.s	@r5+,fr2
	fmul	fr3,fr2
	fmov.s	@r6+,fr5
	fmov.s	fr2,@(r0,r5)
	fmov.s	@r5+,fr4
	fmul	fr5,fr4
	fmov.s	@r6+,fr7
	fmov.s	fr4,@(r0,r5)
	fmov.s	@r5+,fr6
	fmul	fr7,fr6
	dt	r1
	bf.s	6b
	fmov.s	fr6,@(r0,r5)
7:
	mov	#3,r1
	and	r1,r7
	tst	r7,r7
	bt	9f
8:
	fmov.s	@r5+,fr0
	fmov.s	@r6+,fr1
	fmul	fr1,fr0
	dt	r7
	bf.s	8b
	fmov.s	fr0,@(r0,r5)
9:
	rts
	lds.l	@r15+,fpscr

/* void aec_k_vmac(float *dst, const float *a, const float *b, int n) */
	FUNC	aec_k_vmac
	sts.l	fpscr,@-r15
	cmp/pl	r7
	bf	9f
	mov	r4,r0
	or	r5,r0
	or	r6,r0
	tst	#7,r0
	bf.s	5f
	mov	#0x04,r1
	mov	#0x14,r1
	shll16	r1
	lds	r1,fpscr
	mov	#-8,r0
	mov	r7,r1
	shlr2	r1
	tst	r1,r1
	bt	2f
	.align	2
1:
	fmov	@r5+,dr0
	fmov	@r6+,dr2
	fmov	@r4+,dr4
	fmul	fr2,fr0
	fmul	fr3,fr1
	fmov	@r5+,dr6
	fmov	@r6+,dr8
	fmov	@r4+,dr10
	fadd	fr0,fr4
	fadd	fr1,fr5
	fmul	fr8,fr6
	fmul	fr9,fr7
	add	#-8,r4
	fmov	dr4,@(r0,r4)
	fadd	fr6,fr10
	fadd	fr7,fr11
	add	#8,r4
	dt	r1
	bf.s	1b
	fmov	dr10,@(r0,r4)
2:
	mov	#3,r1
	and	r1,r7
	mov	r7,r1
	shlr	r1
	tst	r1,r1
	bt	4f
3:
	fmov	@r5+,dr0
	fmov	@r6+,dr2
	fmov	@r4+,dr4
	fmul	fr2,fr0
	fmul	fr3,fr1
	fadd	fr0,fr4
	fadd	fr1,fr5
	dt	r1
	bf.s	3b
	fmov	dr4,@(r0,r4)
4:
	mov	#1,r1
	tst	r1,r7
	bt	9f
	fschg
	fmov.s	@r5,fr0
	fmov.s	@r6,fr1
	fmov.s	@r4,fr2
	fmul	fr1,fr0
	fadd	fr0,fr2
	bra	9f
	fmov.s	fr2,@r4
5:
	shll16	r1
	lds	r1,fpscr
	mov	#-4,r0
	mov	r7,r1
	shlr2	r1
	tst	r1,r1
	bt	7f
	.align	2
6:
	fmov.s	@r5+,fr0
	fmov.s	@r6+,fr1
	fmov.s	@r4+,fr2
	fmul	fr1,fr0
	fmov.s	@r5+,fr3
	fmov.s	@r6+,fr4
	fadd	fr0,fr2
	fmov.s	fr2,@(r0,r4)
	fmov.s	@r4+,fr5
	fmul	fr4,fr3
	fmov.s	@r5+,fr6
	fmov.s	@r6+,fr7
	fadd	fr3,fr5
	fmov.s	fr5,@(r0,r4)
	fmov.s	@r4+,fr8
	fmul	fr7,fr6
	fmov.s	@r5+,fr9
	fmov.s	@r6+,fr10
	fadd	fr6,fr8
	fmov.s	fr8,@(r0,r4)
	fmov.s	@r4+,fr11
	fmul	fr10,fr9
	dt	r1
	fadd	fr9,fr11
	bf.s	6b
	fmov.s	fr11,@(r0,r4)
7:
	mov	#3,r1
	and	r1,r7
	tst	r7,r7
	bt	9f
8:
	fmov.s	@r5+,fr0
	fmov.s	@r6+,fr1
	fmov.s	@r4+,fr2
	fmul	fr1,fr0
	dt	r7
	fadd	fr0,fr2
	bf.s	8b
	fmov.s	fr2,@(r0,r4)
9:
	rts
	lds.l	@r15+,fpscr

/* void aec_k_csub(float *dst, const float *a, const float *b, int n) */
	FUNC	aec_k_csub
	sts.l	fpscr,@-r15
	cmp/pl	r7
	bf	9f
	mov	r4,r0
	or	r5,r0
	or	r6,r0
	tst	#7,r0
	bf.s	5f
	mov	#0x04,r1
	mov	#0x14,r1
	shll16	r1
	lds	r1,fpscr
	mov	r4,r0
	sub	r5,r0
	add	#-8,r0
	mov	r7,r1
	shlr2	r1
	tst	r1,r1
	bt	2f
	.align	2
1:
	fmov	@r5+,dr0
	fmov	@r6+,dr2
	fsub	fr2,fr0
	fsub	fr3,fr1
	fmov	@r6+,dr6
	fmov	dr0,@(r0,r5)
	fmov	@r5+,dr4
	fsub	fr6,fr4
	fsub	fr7,fr5
	fmov	@r6+,dr10
	fmov	dr4,@(r0,r5)
	fmov	@r5+,dr8
	fsub	fr10,fr8
	fsub	fr11,fr9
	fmov	@r6+,dr2
	fmov	dr8,@(r0,r5)
	fmov	@r5+,dr0
	fsub	fr2,fr0
	fsub	fr3,fr1
	dt	r1
	bf.s	1b
	fmov	dr0,@(r0,r5)
2:
	mov	#3,r1
	and	r1,r7
	tst	r7,r7
	bt	9f
3:
	fmov	@r5+,dr0
	fmov	@r6+,dr2
	fsub	fr2,fr0
	fsub	fr3,fr1
	dt	r7
	bf.s	3b
	fmov	dr0,@(r0,r5)
	bra	9f
	nop
5:
	shll16	r1
	lds	r1,fpscr
	mov	r4,r0
	sub	r5,r0
	add	#-4,r0
	.align	2
6:
	fmov.s	@r5+,fr0
	fmov.s	@r6+,fr1
	fsub	fr1,fr0
	fmov.s	@r6+,fr3
	fmov.s	fr0,@(r0,r5)
	fmov.s	@r5+,fr2
	fsub	fr3,fr2
	dt	r7
	bf.s	6b
	fmov.s	fr2,@(r0,r5)
9:
	rts
	lds.l	@r15+,fpscr

/* void aec_k_cpow(float *dst, const float *x, int n) */
	FUNC	aec_k_cpow
	sts.l	fpscr,@-r15
	cmp/pl	r6
	bf	9f
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov	r6,r1
	shlr2	r1
	tst	r1,r1
	bt	2f
	.align	2
1:
	fmov.s	@r5+,fr0
	fmov.s	@r5+,fr1
	fmul	fr0,fr0
	fmul	fr1,fr1
	fmov.s	@r5+,fr2
	fmov.s	@r5+,fr3
	fadd	fr1,fr0
	fmul	fr2,fr2
	fmul	fr3,fr3
	fmov.s	fr0,@r4
	add	#4,r4
	fadd	fr3,fr2
	fmov.s	@r5+,fr4
	fmov.s	@r5+,fr5
	fmov.s	fr2,@r4
	add	#4,r4
	fmul	fr4,fr4
	fmul	fr5,fr5
	fmov.s	@r5+,fr6
	fmov.s	@r5+,fr7
	fadd	fr5,fr4
	fmul	fr6,fr6
	fmul	fr7,fr7
	fmov.s	fr4,@r4
	add	#4,r4
	fadd	fr7,fr6
	dt	r1
	fmov.s	fr6,@r4
	bf.s	1b
	add	#4,r4
2:
	mov	#3,r0
	and	r0,r6
	tst	r6,r6
	bt	9f
3:
	fmov.s	@r5+,fr0
	fmov.s	@r5+,fr1
	fmul	fr0,fr0
	fmul	fr1,fr1
	dt	r6
	fadd	fr1,fr0
	fmov.s	fr0,@r4
	bf.s	3b
	add	#4,r4
9:
	rts
	lds.l	@r15+,fpscr

/* void aec_k_cpow_add(float *dst, const float *x, int n) */
	FUNC	aec_k_cpow_add
	sts.l	fpscr,@-r15
	cmp/pl	r6
	bf	9f
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov	#-4,r0
	mov	r6,r1
	shlr	r1
	tst	r1,r1
	bt	2f
	.align	2
1:
	fmov.s	@r5+,fr0
	fmov.s	@r5+,fr1
	fmov.s	@r4+,fr4
	fmul	fr0,fr0
	fmul	fr1,fr1
	fmov.s	@r5+,fr2
	fmov.s	@r5+,fr3
	fadd	fr1,fr0
	fmul	fr2,fr2
	fmul	fr3,fr3
	fadd	fr0,fr4
	fmov.s	fr4,@(r0,r4)
	fmov.s	@r4+,fr5
	fadd	fr3,fr2
	dt	r1
	fadd	fr2,fr5
	bf.s	1b
	fmov.s	fr5,@(r0,r4)
2:
	mov	#1,r1
	tst	r1,r6
	bt	9f
	fmov.s	@r5+,fr0
	fmov.s	@r5+,fr1
	fmov.s	@r4,fr4
	fmul	fr0,fr0
	fmul	fr1,fr1
	fadd	fr1,fr0
	fadd	fr0,fr4
	fmov.s	fr4,@r4
9:
	rts
	lds.l	@r15+,fpscr

/* void aec_k_fastlog(const float *src, float *dst, int n) */
	FUNC	aec_k_fastlog
	sts.l	fpscr,@-r15
	cmp/pl	r6
	bf	9f
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mova	8f,r0
	fmov.s	@r0+,fr0
	fmov.s	@r0+,fr7
	fmov.s	@r0+,fr6
	fmov.s	@r0+,fr5
	fmov.s	@r0+,fr4
	fmov.s	@r0+,fr3
	mov.l	@r0+,r3
	mov.l	@r0,r7
	mov	#-23,r0
	.align	2
1:
	fmov.s	@r4+,fr1
	fcmp/gt	fr0,fr1
	bf.s	2f
	flds	fr1,fpul
	sts	fpul,r1
	mov	r1,r2
	shld	r0,r2
	and	r3,r1
	add	#-0x7e,r2
	or	r7,r1
	lds	r2,fpul
	float	fpul,fr2
	lds	r1,fpul
	fsts	fpul,fr8
	fmov	fr8,fr1
	fmul	fr5,fr1
	fmul	fr7,fr2
	fmov	fr4,fr9
	fsub	fr1,fr9
	fsub	fr6,fr2
	fmul	fr8,fr9
	dt	r6
	fadd	fr9,fr2
	fmov.s	fr2,@r5
	bf.s	1b
	add	#4,r5
	bra	9f
	nop
2:
	dt	r6
	fmov.s	fr3,@r5
	bf.s	1b
	add	#4,r5
9:
	rts
	lds.l	@r15+,fpscr
	.align	2
8:
	.long	0x3a83126f, 0x439683d7, 0x444a2248, 0x43d31bfb, 0x449999a2, 0xc53b8000
	.long	0x807fffff, 0x3f000000

/* void aec_k_fastexp(const float *src, float *dst, int n) */
	FUNC	aec_k_fastexp
	sts.l	fpscr,@-r15
	cmp/pl	r6
	bf	9f
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mova	8f,r0
	fmov.s	@r0+,fr6
	fmov.s	@r0+,fr5
	fmov.s	@r0+,fr4
	fmov.s	@r0+,fr3
	fmov.s	@r0+,fr2
	mov.l	@r0,r3
	mov	#23,r0
	.align	2
1:
	fmov.s	@r4+,fr1
	fmul	fr6,fr1
	ftrc	fr1,fpul
	sts	fpul,r1
	fcmp/gt	fr1,fr5
	bf.s	2f
	exts.w	r1,r2
	add	#-1,r2
	exts.w	r2,r2
2:
	lds	r2,fpul
	add	#0x7f,r2
	float	fpul,fr7
	shld	r0,r2
	fsub	fr7,fr1
	fmov	fr1,fr8
	fmul	fr4,fr8
	fadd	fr3,fr8
	fmul	fr1,fr8
	fadd	fr2,fr8
	flds	fr8,fpul
	sts	fpul,r1
	and	r3,r1
	or	r2,r1
	lds	r1,fpul
	fsts	fpul,fr8
	dt	r6
	fmov.s	fr8,@r5
	bf.s	1b
	add	#4,r5
9:
	rts
	lds.l	@r15+,fpscr
	.align	2
8:
	.long	0x3ad9b4b5, 0x00000000, 0x3eaf7778, 0x3f26eae5, 0x3f804e5d, 0x407fffff

/* void aec_k_band_ramp(int start, int end, const float *a, const float *b,
 *                      float *out, int flag, float f1, float f2, float f3, float f4, float f5, float step) */
	FUNC	aec_k_band_ramp
	mov.l	@r15,r3
	mov.l	@(4,r15),r1
	sts.l	fpscr,@-r15
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	sub	r4,r5
	cmp/pl	r5
	bf	9f
	shll2	r4
	add	r4,r6
	add	r4,r7
	add	r4,r3
	tst	r1,r1
	mov	r5,r2
	bf.s	0f
	fldi0	fr0
	add	#-1,r2
	mova	8f,r0
	fmov.s	@r0,fr0
0:
	lds	r2,fpul
	float	fpul,fr1
	fmul	fr8,fr1
	fadd	fr1,fr0
	fldi1	fr10
	.align	2
1:
	fcmp/gt	fr0,fr10
	bt.s	2f
	fmov	fr0,fr2
	fmov	fr10,fr2
2:
	fmov	fr10,fr1
	fsub	fr2,fr1
	fmul	fr5,fr2
	fmul	fr4,fr1
	fmov.s	@r6+,fr11
	fmov.s	@r7+,fr3
	fadd	fr1,fr2
	fcmp/gt	fr11,fr3
	bf.s	3f
	fsub	fr8,fr0
	fneg	fr2
3:
	fcmp/gt	fr3,fr7
	bf	4f
	fcmp/gt	fr2,fr6
	bf.s	4f
	fmov	fr6,fr1
	fsub	fr2,fr1
	fmul	fr9,fr1
	fadd	fr1,fr2
4:
	dt	r5
	fmov.s	fr2,@r3
	bf.s	1b
	add	#4,r3
9:
	rts
	lds.l	@r15+,fpscr
	.align	2
8:	.float	0.5

/* int aec_k_rms16(const int16_t *x, int n) */
	FUNC	aec_k_rms16
	cmp/pl	r5
	bf.s	0f
	mov	#0,r0
	mov.l	8f,r6
	mov	#0,r7
	mov	r5,r3
	.align	2
1:
	mov.w	@r4+,r1
	muls.w	r1,r1
	sts	macl,r1
	add	r1,r0
	cmp/gt	r6,r0
	bt	2f
	dt	r3
	bf	1b
	bra	4f
	nop
2:
	shar	r0
	add	#1,r7
	dt	r3
	bt	4f
	.align	2
3:
	mov.w	@r4+,r1
	neg	r7,r2
	muls.w	r1,r1
	sts	macl,r1
	shad	r2,r1
	add	r1,r0
	cmp/gt	r6,r0
	bf	31f
	shar	r0
	add	#1,r7
31:
	dt	r3
	bf	3b
4:
	mov	#127,r1
	add	#1,r1
	cmp/eq	r1,r5
	bf	5f
	mov	#-7,r1
	shad	r1,r0
	bra	6f
	nop
5:
	sts.l	fpscr,@-r15
	mov	#0x0c,r1
	shll16	r1
	lds	r1,fpscr
	lds	r0,fpul
	float	fpul,dr0
	lds	r5,fpul
	float	fpul,dr2
	fdiv	dr2,dr0
	ftrc	dr0,fpul
	sts	fpul,r0
	lds.l	@r15+,fpscr
6:
	mov	#1,r1
	tst	r1,r7
	bt	61f
	add	r0,r0
	add	#-1,r7
61:
	cmp/pl	r0
	bf.s	0f
	mov	#0,r1
	sts.l	fpscr,@-r15
	mov	#0x0c,r1
	shll16	r1
	lds	r1,fpscr
	lds	r0,fpul
	float	fpul,dr0
	fsqrt	dr0
	ftrc	dr0,fpul
	sts	fpul,r0
	lds.l	@r15+,fpscr
	mov.w	9f,r1
	cmp/hi	r1,r0
	bf	62f
	mov	r1,r0
62:
	exts.w	r0,r0
	shlr	r7
	shld	r7,r0
	cmp/gt	r1,r0
	bf	63f
	mov	r1,r0
63:
	rts
	exts.w	r0,r0
0:
	rts
	mov	#0,r0
	.align	2
8:	.long	0x3fffffff
9:	.word	0x7fff

/* void aec_k_clip_stats(const int16_t *x, int n, int16_t thresh, int16_t *out_clips, int32_t *stats) */
	FUNC	aec_k_clip_stats
	mov.l	@r15,r2
	mov.l	r8,@-r15
	mov.w	@r4,r0
	mov	r0,r8
	exts.w	r6,r6
	mov	#0,r3
	cmp/pl	r5
	bf	5f
	cmp/pz	r6
	bf	3f
	mov	r6,r1
	add	r1,r1
	mov.l	r9,@-r15
	mov	#0,r9
	.align	2
1:
	mov.w	@r4+,r2
	cmp/gt	r8,r2
	bt.s	11f
	mov	r2,r2
	cmp/ge	r0,r2
	bt	12f
	bra	12f
	mov	r2,r0
11:
	mov	r2,r8
12:
	add	r6,r2
	cmp/hi	r1,r2
	addc	r9,r3
	dt	r5
	bf	1b
	mov.l	@r15+,r9
	bra	4f
	nop
3:
	mov	r5,r3
31:
	mov.w	@r4+,r2
	cmp/gt	r8,r2
	bt.s	32f
	nop
	cmp/ge	r0,r2
	bt	33f
	bra	33f
	mov	r2,r0
32:
	mov	r2,r8
33:
	dt	r5
	bf	31b
4:
	mov.l	@(4,r15),r2
5:
	mov	r2,r1
	add	#8,r1
	mov.w	@r1,r6
	cmp/ge	r8,r6
	bt	51f
	mov.w	r8,@r1
51:
	add	#2,r1
	mov.w	@r1,r6
	cmp/gt	r0,r6
	bf	52f
	mov.w	r0,@r1
52:
	mov.w	r3,@r7
	mov.l	@(4,r2),r1
	add	r3,r1
	mov.l	r1,@(4,r2)
	mov.l	@r2,r1
	add	#1,r1
	mov.l	r1,@r2
	rts
	mov.l	@r15+,r8

/* void aec_k_ref_update(float *x_old, const float *x_new, float *power_sum, float *inv_power, int n, int do_inv) */
	FUNC	aec_k_ref_update
	mov.l	@r15,r2
	mov.l	@(4,r15),r3
	sts.l	fpscr,@-r15
	cmp/pl	r2
	bf	9f
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	tst	r3,r3
	bf	3f
	mov	#-4,r0
	.align	2
1:
	fmov.s	@r4,fr0
	add	#4,r4
	fmov.s	@r4,fr1
	fmov.s	@r5+,fr2
	fmov.s	@r5+,fr3
	fmul	fr0,fr0
	fmul	fr1,fr1
	fmov.s	fr2,@(r0,r4)
	fmov.s	fr3,@r4
	add	#4,r4
	fmov.s	@r6,fr4
	fadd	fr1,fr0
	fmul	fr2,fr2
	fmul	fr3,fr3
	fsub	fr0,fr4
	fadd	fr3,fr2
	dt	r2
	fadd	fr2,fr4
	fmov.s	fr4,@r6
	bf.s	1b
	add	#4,r6
	bra	9f
	nop
3:
	fldi1	fr8
	fldi0	fr9
	mov	#-4,r0
	.align	2
4:
	fmov.s	@r4,fr0
	add	#4,r4
	fmov.s	@r4,fr1
	fmov.s	@r5+,fr2
	fmov.s	@r5+,fr3
	fmul	fr0,fr0
	fmul	fr1,fr1
	fmov.s	fr2,@(r0,r4)
	fmov.s	fr3,@r4
	add	#4,r4
	fmov.s	@r6,fr4
	fadd	fr1,fr0
	fmul	fr2,fr2
	fmul	fr3,fr3
	fsub	fr0,fr4
	fadd	fr3,fr2
	fadd	fr2,fr4
	fmov.s	fr4,@r6
	add	#4,r6
	fcmp/gt	fr4,fr8
	bt.s	5f
	fmov	fr8,fr5
	fdiv	fr4,fr5
	dt	r2
	fmov.s	fr5,@r7
	bf.s	4b
	add	#4,r7
	bra	9f
	nop
5:
	dt	r2
	fmov.s	fr9,@r7
	bf.s	4b
	add	#4,r7
9:
	rts
	lds.l	@r15+,fpscr

/* void aec_k_sparse_filter(float *out, const float *const *xs, const float *const *ws,
 *                          const int *bins, int n, int blocks) */
	FUNC	aec_k_sparse_filter
	mov.l	@r15,r0
	mov.l	@(4,r15),r3
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	sts.l	fpscr,@-r15
	cmp/pl	r0
	bf	9f
	mov	#0x04,r1
	shll16	r1
	lds	r1,fpscr
	mov	#0,r10
	.align	2
1:
	mov.l	@r7+,r11
	fldi0	fr4
	shll2	r11
	fldi0	fr5
	add	r11,r11
	cmp/pl	r3
	bf	3f
	mov	r5,r1
	mov	r6,r2
	mov	r3,r8
	.align	2
2:
	mov.l	@r1+,r9
	add	r11,r9
	fmov.s	@r9+,fr0
	fmov.s	@r9,fr1
	mov.l	@r2+,r9
	add	r10,r9
	fmov.s	@r9+,fr2
	fmov.s	@r9,fr3
	fmov	fr0,fr6
	fmul	fr2,fr6
	fmov	fr1,fr7
	fmul	fr3,fr7
	fsub	fr7,fr6
	fadd	fr6,fr4
	fmul	fr2,fr1
	fmul	fr3,fr0
	dt	r8
	fadd	fr0,fr1
	bf.s	2b
	fadd	fr1,fr5
3:
	fmov.s	fr4,@r4
	add	#4,r4
	fmov.s	fr5,@r4
	add	#4,r4
	dt	r0
	bf.s	1b
	add	#8,r10
9:
	lds.l	@r15+,fpscr
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8

/* void aec_k_sparse_adapt_bin(const float *const *xs, float *const *ws, int idx8, int j8,
 *                             int blocks, float er, float ei) */
	FUNC	aec_k_sparse_adapt_bin
	mov.l	@r15,r3
	sts.l	fpscr,@-r15
	cmp/pl	r3
	bf	9f
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov	#-4,r0
	.align	2
1:
	mov.l	@r4+,r1
	mov.l	@r5+,r2
	add	r6,r1
	add	r7,r2
	fmov.s	@r1+,fr0
	fmov.s	@r1,fr1
	fmov.s	@r2+,fr6
	fmov	fr0,fr2
	fmul	fr5,fr2
	fmov	fr1,fr3
	fmul	fr4,fr3
	fadd	fr3,fr2
	fadd	fr2,fr6
	fmov.s	fr6,@(r0,r2)
	fmov.s	@r2,fr7
	fmul	fr4,fr0
	fmul	fr5,fr1
	fsub	fr1,fr0
	dt	r3
	fadd	fr0,fr7
	bf.s	1b
	fmov.s	fr7,@r2
9:
	rts
	lds.l	@r15+,fpscr

/* void aec_k_f2s16_zero(float *ring, int pos, int n1, int total, int16_t *out, float lim) */
	FUNC	aec_k_f2s16_zero
	mov.l	@r15,r3
	sts.l	fpscr,@-r15
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	sub	r6,r7
	fldi0	fr3
	fmov	fr5,fr2
	fneg	fr2
	ftrc	fr2,fpul
	sts	fpul,r1
	ftrc	fr5,fpul
	sts	fpul,r2
	cmp/pl	r6
	bf	3f
	shll2	r5
	add	r4,r5
	.align	2
1:
	fmov.s	@r5,fr0
	fmov.s	fr3,@r5
	add	#4,r5
	fcmp/gt	fr0,fr2
	bt.s	11f
	mov	r1,r0
	fcmp/gt	fr5,fr0
	bt.s	11f
	mov	r2,r0
	ftrc	fr0,fpul
	sts	fpul,r0
11:
	dt	r6
	mov.w	r0,@r3
	bf.s	1b
	add	#2,r3
3:
	cmp/pl	r7
	bf	9f
	.align	2
4:
	fmov.s	@r4,fr0
	fmov.s	fr3,@r4
	add	#4,r4
	fcmp/gt	fr0,fr2
	bt.s	41f
	mov	r1,r0
	fcmp/gt	fr5,fr0
	bt.s	41f
	mov	r2,r0
	ftrc	fr0,fpul
	sts	fpul,r0
41:
	dt	r7
	mov.w	r0,@r3
	bf.s	4b
	add	#2,r3
9:
	rts
	lds.l	@r15+,fpscr

/* void aec_k_spec_stats(const float *X, float *power, float *mag, float *log_power,
 *                       int n, int init_flag, float up, float down) */
	FUNC	aec_k_spec_stats
	mov.l	@r15,r0
	mov.l	@(4,r15),r1
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	fmov.s	fr12,@-r15
	fmov.s	fr13,@-r15
	fmov.s	fr14,@-r15
	fmov.s	fr15,@-r15
	sts.l	fpscr,@-r15
	cmp/pl	r0
	bf	9f
	mov	r0,r8
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	fmov	fr5,fr14
	fmov	fr4,fr15
	mova	8f,r0
	fmov.s	@r0+,fr10
	fmov.s	@r0+,fr11
	fmov.s	@r0+,fr12
	fmov.s	@r0+,fr13
	fmov.s	@r0+,fr4
	fmov.s	@r0+,fr5
	fmov.s	@r0+,fr6
	fmov.s	@r0+,fr7
	mov.l	@r0+,r9
	mov.l	@r0,r10
	mov	#-23,r0
	tst	r1,r1
	bt	5f
	.align	2
1:
	fmov.s	@r4+,fr0
	fmov.s	@r4+,fr1
	fmov	fr0,fr2
	fmov	fr1,fr3
	fmul	fr2,fr2
	fmul	fr3,fr3
	fabs	fr0
	fabs	fr1
	fadd	fr3,fr2
	fmov.s	fr2,@r5
	add	#4,r5
	fmov.s	@r6,fr3
	fadd	fr1,fr0
	fsub	fr3,fr0
	fcmp/gt	fr10,fr0
	bt	11f
	fcmp/gt	fr0,fr11
	bf	13f
	bra	12f
	fmul	fr15,fr0
11:
	fmul	fr14,fr0
12:
	fadd	fr0,fr3
	fmov.s	fr3,@r6
13:
	add	#4,r6
	fcmp/gt	fr12,fr2
	bf.s	14f
	flds	fr2,fpul
	sts	fpul,r1
	mov	r1,r2
	shld	r0,r2
	and	r9,r1
	add	#-0x7e,r2
	or	r10,r1
	lds	r2,fpul
	float	fpul,fr2
	lds	r1,fpul
	fsts	fpul,fr8
	fmov	fr8,fr1
	fmul	fr5,fr1
	fmul	fr13,fr2
	fmov	fr4,fr9
	fsub	fr1,fr9
	fsub	fr6,fr2
	fmul	fr8,fr9
	dt	r8
	fadd	fr9,fr2
	fmov.s	fr2,@r7
	bf.s	1b
	add	#4,r7
	bra	9f
	nop
14:
	dt	r8
	fmov.s	fr7,@r7
	bf.s	1b
	add	#4,r7
	bra	9f
	nop
5:
	.align	2
6:
	fmov.s	@r4+,fr0
	fmov.s	@r4+,fr1
	fmov	fr0,fr2
	fmov	fr1,fr3
	fmul	fr2,fr2
	fmul	fr3,fr3
	fabs	fr0
	fabs	fr1
	fadd	fr3,fr2
	fadd	fr1,fr0
	fmov.s	fr2,@r5
	add	#4,r5
	fmov.s	fr0,@r6
	add	#4,r6
	fcmp/gt	fr12,fr2
	bf.s	61f
	flds	fr2,fpul
	sts	fpul,r1
	mov	r1,r2
	shld	r0,r2
	and	r9,r1
	add	#-0x7e,r2
	or	r10,r1
	lds	r2,fpul
	float	fpul,fr2
	lds	r1,fpul
	fsts	fpul,fr8
	fmov	fr8,fr1
	fmul	fr5,fr1
	fmul	fr13,fr2
	fmov	fr4,fr9
	fsub	fr1,fr9
	fsub	fr6,fr2
	fmul	fr8,fr9
	dt	r8
	fadd	fr9,fr2
	fmov.s	fr2,@r7
	bf.s	6b
	add	#4,r7
	bra	9f
	nop
61:
	dt	r8
	fmov.s	fr7,@r7
	bf.s	6b
	add	#4,r7
9:
	lds.l	@r15+,fpscr
	fmov.s	@r15+,fr15
	fmov.s	@r15+,fr14
	fmov.s	@r15+,fr13
	fmov.s	@r15+,fr12
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8
	.align	2
8:
	.long	0x26901d7d, 0xa6901d7d, 0x3a83126f, 0x439683d7
	.long	0x449999a2, 0x43d31bfb, 0x444a2248, 0xc53b8000
	.long	0x807fffff, 0x3f000000

/* void aec_k_nr_gain(const struct nr_gain_args *a) */
	FUNC	aec_k_nr_gain
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	mov.l	r13,@-r15
	fmov.s	fr12,@-r15
	fmov.s	fr13,@-r15
	fmov.s	fr14,@-r15
	fmov.s	fr15,@-r15
	sts.l	fpscr,@-r15
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov.l	@r4+,r5
	mov.l	@r4+,r13
	mov.l	@r4+,r6
	mov.l	@r4+,r7
	mov.l	@r4+,r8
	mov.l	@r4+,r9
	mov.l	@r4+,r10
	mov.l	@r4+,r11
	mov.l	@r4+,r3
	fmov.s	@r4+,fr12
	fmov.s	@r4+,fr11
	fmov.s	@r4+,fr14
	fmov.s	@r4,fr13
	mova	8f,r0
	fmov.s	@r0,fr15
	fldi1	fr10
	mov	r10,r1
	add	#1,r1
	sub	r1,r11
	mov	#0,r2
	.align	2
1:
	fmov.s	@r5+,fr1
	tst	r13,r13
	bt	11f
	tst	r2,r2
	bt.s	11f
	add	#8,r13
	mov	r13,r0
	add	#-8,r0
	fmov.s	@r0+,fr4
	fmov.s	@r0,fr5
	fmul	fr4,fr4
	fmul	fr5,fr5
	fadd	fr5,fr4
	fcmp/gt	fr1,fr4
	bf	11f
	fmov	fr4,fr1
11:
	fmov.s	@r7+,fr6
	fadd	fr15,fr1
	fcmp/gt	fr12,fr6
	bt.s	12f
	fmov	fr6,fr2
	fmov	fr12,fr2
12:
	fmov.s	@r6+,fr0
	fmul	fr2,fr1
	fdiv	fr1,fr0
	fmov	fr10,fr3
	fsub	fr0,fr3
	fcmp/gt	fr14,fr3
	bt.s	14f
	fmov	fr10,fr2
	tst	r3,r3
	bt.s	14f
	fmov	fr13,fr2
	fcmp/gt	fr3,fr13
	bt	14f
	fmov	fr3,fr2
14:
	fmov.s	fr2,@r8
	add	#4,r8
	fcmp/gt	fr2,fr6
	bt.s	15f
	fmov	fr2,fr0
	fmov	fr6,fr0
15:
	add	#1,r2
	dt	r1
	fmov.s	fr0,@r9
	bf.s	1b
	add	#4,r9
	cmp/pl	r11
	bf	9f
	.align	2
2:
	fadd	fr11,fr12
	fmov.s	@r5+,fr1
	tst	r13,r13
	bt	21f
	fmov.s	@r13+,fr4
	fmov.s	@r13+,fr5
	fmul	fr4,fr4
	fmul	fr5,fr5
	fadd	fr5,fr4
	fcmp/gt	fr1,fr4
	bf	21f
	fmov	fr4,fr1
21:
	fmov.s	@r7+,fr6
	fadd	fr15,fr1
	fcmp/gt	fr12,fr6
	bt.s	22f
	fmov	fr6,fr2
	fmov	fr12,fr2
22:
	fmov.s	@r6+,fr0
	fmul	fr2,fr1
	fdiv	fr1,fr0
	fmov	fr10,fr3
	fsub	fr0,fr3
	fcmp/gt	fr14,fr3
	bt.s	24f
	fmov	fr10,fr2
	tst	r3,r3
	bt.s	24f
	fmov	fr13,fr2
	fcmp/gt	fr3,fr13
	bt	24f
	fmov	fr3,fr2
24:
	fmov.s	fr2,@r8
	add	#4,r8
	fcmp/gt	fr2,fr6
	bt.s	25f
	fmov	fr2,fr0
	fmov	fr6,fr0
25:
	dt	r11
	fmov.s	fr0,@r9
	bf.s	2b
	add	#4,r9
9:
	lds.l	@r15+,fpscr
	fmov.s	@r15+,fr15
	fmov.s	@r15+,fr14
	fmov.s	@r15+,fr13
	fmov.s	@r15+,fr12
	mov.l	@r15+,r13
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8
	.align	2
8:	.long	0x2edbe6ff

/* void aec_k_rae_gain(const struct rae_gain_args *a)
 * Fuses RAE max(0.25), gain division/clamp, and 3-tap smoothing into one pass (n_bins >= 3). */
	FUNC	aec_k_rae_gain
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	fmov.s	fr12,@-r15
	fmov.s	fr13,@-r15
	fmov.s	fr14,@-r15
	fmov.s	fr15,@-r15
	sts.l	fpscr,@-r15
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov.l	@r4+,r5
	mov.l	@r4+,r6
	mov.l	@r4+,r7
	mov.l	@r4+,r8
	mov.l	@r4+,r9
	mov.l	@r4+,r10
	mov.l	@r4+,r11
	fmov.s	@r4+,fr15
	fmov.s	@r4+,fr14
	fmov.s	@r4+,fr10
	fmov.s	@r4+,fr11
	fmov.s	@r4+,fr12
	fmov.s	@r4,fr13
	mova	8f,r0
	fmov.s	@r0+,fr6
	fmov.s	@r0+,fr5
	mov	r0,r4
	mov	r0,r3
	add	#4,r3
	mov	r8,r2
	mov	r9,r1
	add	#4,r9
	/* Bin 0 -> fr8 = g_0 */

	fmov.s	@r5+,fr3
	tst	r11,r11
	bt	11f
	fmov.s	@r6+,fr1
	fcmp/gt	fr1,fr3
	bf	11f
	fmov	fr15,fr3
11:
	fmov.s	@r2+,fr4
	fcmp/gt	fr6,fr4
	bt	12f
	fmov	fr6,fr4
12:
	fmov.s	@r7+,fr1
	fmul	fr3,fr3
	fmul	fr4,fr1
	fadd	fr5,fr1
	fdiv	fr1,fr3
	fldi1	fr8
	fmul	fr14,fr3
	fsub	fr3,fr8
	fmov.s	@r4,fr1
	fcmp/gt	fr8,fr1
	bt.s	13f
	fmov	fr1,fr0
	fmov.s	@r3,fr1
	fcmp/gt	fr1,fr8
	bf	14f
	fldi1	fr8
	bra	14f
	nop
13:
	fmov	fr0,fr8
14:
	fmov.s	fr8,@r8
	add	#4,r8
	/* Bin 1 -> fr7 = rb_1, fr9 = g_1 */

	fmov.s	@r5+,fr3
	tst	r11,r11
	bt	21f
	fmov.s	@r6+,fr1
	fcmp/gt	fr1,fr3
	bf	21f
	fmov	fr15,fr3
21:
	fmov.s	@r2+,fr7
	fcmp/gt	fr6,fr7
	bt	22f
	fmov	fr6,fr7
22:
	fmov.s	@r7+,fr1
	fmul	fr3,fr3
	fmul	fr7,fr1
	fadd	fr5,fr1
	fdiv	fr1,fr3
	fldi1	fr9
	fmul	fr14,fr3
	fsub	fr3,fr9
	fmov.s	@r4,fr1
	fcmp/gt	fr9,fr1
	bt.s	23f
	fmov	fr1,fr0
	fmov.s	@r3,fr1
	fcmp/gt	fr1,fr9
	bf	24f
	fldi1	fr9
	bra	24f
	nop
23:
	fmov	fr0,fr9
24:
	add	#-2,r10
	.align	2
3:
	/* Bin i+1 -> fr4 = rb_(i+1), fr2 = g_(i+1) */

	fmov.s	@r5+,fr3
	tst	r11,r11
	bt	41f
	fmov.s	@r6+,fr1
	fcmp/gt	fr1,fr3
	bf	41f
	fmov	fr15,fr3
41:
	fmov.s	@r2+,fr4
	fcmp/gt	fr6,fr4
	bt	42f
	fmov	fr6,fr4
42:
	fmov.s	@r7+,fr1
	fmul	fr3,fr3
	fmul	fr4,fr1
	fadd	fr5,fr1
	fdiv	fr1,fr3
	fldi1	fr2
	fmul	fr14,fr3
	fsub	fr3,fr2
	fmov.s	@r4,fr1
	fcmp/gt	fr2,fr1
	bt.s	43f
	fmov	fr1,fr0
	fmov.s	@r3,fr1
	fcmp/gt	fr1,fr2
	bf	44f
	fldi1	fr2
	bra	44f
	nop
43:
	fmov	fr0,fr2
44:
	/* Smooth bin i with (g_prev=fr8, g_cur=fr9, g_next=fr2) and rb_cur=fr7 */
	fmov	fr9,fr0
	fmul	fr11,fr0
	fcmp/gt	fr8,fr2
	bt.s	5f
	fmov	fr8,fr1
	fmov	fr2,fr1
5:
	fmul	fr10,fr1
	fadd	fr0,fr1
	fmov.s	fr1,@r8
	add	#4,r8
	fmov	fr1,fr3
	fmul	fr13,fr3
	fcmp/gt	fr1,fr7
	bt.s	6f
	fmov	fr1,fr0
	fmov	fr7,fr0
6:
	fmul	fr12,fr0
	fadd	fr3,fr0
	fmov.s	fr0,@r9
	add	#4,r9
	fmov	fr9,fr8
	fmov	fr2,fr9
	dt	r10
	bf.s	3b
	fmov	fr4,fr7
	/* Endpoints */
	fmov.s	fr9,@r8
	fmov.s	fr0,@r9
	add	#4,r1
	fmov.s	@r1,fr0
	add	#-4,r1
	fmov.s	fr0,@r1
	lds.l	@r15+,fpscr
	fmov.s	@r15+,fr15
	fmov.s	@r15+,fr14
	fmov.s	@r15+,fr13
	fmov.s	@r15+,fr12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8
	.align	2
8:	.long	0x3e800000, 0x2edbe6ff, 0x3a83126f, 0x3f333333

/* void aec_k_cng_bin(uint32_t *seed_ptr, float *out_pair, float amp)
 * Comfort-noise LCG bin generator matching libsse 0x33270..0x3334c bit for bit. */
	FUNC	aec_k_cng_bin
	sts.l	fpscr,@-r15
	mov.l	@r4,r2
	mova	8f,r0
	mov.l	@r0+,r6
	mov.l	@r0+,r7
	/* 4 LCG steps into r1, r2, r3, r0 */
	mul.l	r6,r2
	sts	macl,r1
	add	r7,r1
	mul.l	r6,r1
	sts	macl,r2
	add	r7,r2
	mul.l	r6,r2
	sts	macl,r3
	add	r7,r3
	mul.l	r6,r3
	sts	macl,r6
	add	r7,r6
	mov.l	r6,@r4
	/* Load 2^32 double (dr8) and switch ONCE to PR=1 for exact uint32->double->float */
	mov	#0x04,r7
	shll16	r7
	lds	r7,fpscr
	fmov.s	@r0+,fr9
	fmov.s	@r0+,fr8
	fmov.s	@r0+,fr6
	fmov.s	@r0,fr7
	mov	#0x0c,r0
	shll16	r0
	lds	r0,fpscr
	/* s0 (r1) -> fr0 */
	lds	r1,fpul
	cmp/pz	r1
	bt.s	1f
	float	fpul,dr2
	fadd	dr8,dr2
1:
	fcnvds	dr2,fpul
	fsts	fpul,fr0
	/* s1 (r2) -> fr1 */
	lds	r2,fpul
	cmp/pz	r2
	bt.s	2f
	float	fpul,dr2
	fadd	dr8,dr2
2:
	fcnvds	dr2,fpul
	fsts	fpul,fr1
	/* s2 (r3) -> fr10 */
	lds	r3,fpul
	cmp/pz	r3
	bt.s	3f
	float	fpul,dr2
	fadd	dr8,dr2
3:
	fcnvds	dr2,fpul
	fsts	fpul,fr10
	/* s3 (r6) -> fr11 */
	lds	r6,fpul
	cmp/pz	r6
	bt.s	4f
	float	fpul,dr2
	fadd	dr8,dr2
4:
	fcnvds	dr2,fpul
	fsts	fpul,fr11
	/* Switch back to PR=0 for single-precision scale/sub/add/mul */
	lds	r7,fpscr
	fmul	fr6,fr0
	fmul	fr6,fr1
	fmul	fr6,fr10
	fmul	fr6,fr11
	fsub	fr7,fr0
	fsub	fr7,fr1
	fsub	fr7,fr10
	fsub	fr7,fr11
	fadd	fr1,fr0
	fadd	fr11,fr10
	fmul	fr5,fr0
	fmul	fr5,fr10
	fmov.s	fr0,@r5
	add	#4,r5
	fmov.s	fr10,@r5
	rts
	lds.l	@r15+,fpscr
	.align	2
8:
	.long	0x7ff8a3ed, 0x2aa01d31
	.long	0x00000000, 0x41f00000
	.long	0x30000000, 0x3f800000

/* void aec_k_nr_post_smooth(const float *in_04, float *work, int n_bins,
 *                           float a_fwd, float b_fwd, float a_bwd, float b_bwd)
 * Bidirectional 1-pole smoothing for NR post-gain estimation (0x32848 Section 5). */
	FUNC	aec_k_nr_post_smooth
	sts.l	fpscr,@-r15
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov	r5,r2
	mova	8f,r0
	fmov.s	@r0,fr3
	fmov.s	@r4+,fr0
	fmov.s	@r4+,fr1
	fmul	fr3,fr0
	fmul	fr3,fr1
	mov	#4,r0
	fmov.s	fr0,@r2
	fmov.s	fr1,@(r0,r2)
	add	#8,r2
	mov	r6,r3
	add	#-2,r3
	cmp/pl	r3
	bf	6f
	mov	r3,r1
	shlr	r1
	tst	r1,r1
	bt	2f
	.align	2
1:
	fmov.s	@r4+,fr0
	fmul	fr4,fr1
	fmul	fr5,fr0
	fadd	fr0,fr1
	fmov.s	fr1,@r2
	fmov.s	@r4+,fr2
	fmul	fr4,fr1
	fmul	fr5,fr2
	fadd	fr2,fr1
	fmov.s	fr1,@(r0,r2)
	dt	r1
	bf.s	1b
	add	#8,r2
2:
	mov	#1,r1
	tst	r1,r3
	bt	3f
	fmov.s	@r4+,fr0
	fmul	fr4,fr1
	fmul	fr5,fr0
	fadd	fr0,fr1
	fmov.s	fr1,@r2
	add	#4,r2
3:
	add	#-8,r2
	mov	#-4,r0
	mov	r3,r1
	shlr	r1
	tst	r1,r1
	bt	5f
	.align	2
4:
	fmov.s	@r2,fr0
	fmul	fr6,fr1
	fmul	fr7,fr0
	fadd	fr0,fr1
	fmov.s	fr1,@r2
	fmov.s	@(r0,r2),fr2
	fmul	fr6,fr1
	fmul	fr7,fr2
	fadd	fr2,fr1
	fmov.s	fr1,@(r0,r2)
	dt	r1
	bf.s	4b
	add	#-8,r2
5:
	mov	#1,r1
	tst	r1,r3
	bt	6f
	fmov.s	@r2,fr0
	fmul	fr6,fr1
	fmul	fr7,fr0
	fadd	fr0,fr1
	fmov.s	fr1,@r2
6:
	rts
	lds.l	@r15+,fpscr
	.align	2
8:	.long	0x3f000000

/* void aec_k_nr_apply_fast(const struct nr_apply_args *a)
 * Fused NR/RAE gain combine, spectral gain apply, inline comfort-noise LCG, and out-of-band zeroing. */
	FUNC	aec_k_nr_apply_fast
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	mov.l	r12,@-r15
	mov.l	r13,@-r15
	mov.l	r14,@-r15
	fmov.s	fr12,@-r15
	fmov.s	fr13,@-r15
	fmov.s	fr14,@-r15
	fmov.s	fr15,@-r15
	sts.l	fpscr,@-r15
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	/* Unpack struct nr_apply_args (r4) */
	mov.l	@(0x20,r4),r1	/* start_bin */
	mov.l	@(0x24,r4),r2	/* end_bin */
	mov.l	@(0x28,r4),r3	/* total_bins */
	mov.l	@(0x2c,r4),r14	/* flags: bit0=has_post, bit1=do_rae_cng */
	mov.l	@(0x04,r4),r5	/* out_spec */
	mov	r2,r11
	sub	r1,r11		/* n_main = end_bin - start_bin */
	sub	r2,r3
	shll	r3		/* trailing_floats = 2 * (total_bins - end_bin) */
	mov.l	r3,@-r15	/* save trailing_floats on stack */
	/* Zero leading 2 * start_bin floats */
	mov	r1,r3
	shll	r3
	cmp/pl	r3
	bf	10f
	mov	#0,r0
11:
	mov.l	r0,@r5
	dt	r3
	bf.s	11b
	add	#4,r5
10:
	/* Advance array pointers by start_bin */
	mov	r1,r0
	shll2	r0		/* start_bin * 4 */
	mov	r0,r3
	shll	r3		/* start_bin * 8 */
	mov.l	@(0x08,r4),r6
	tst	r6,r6
	bt	101f
	add	r0,r6		/* rae_buf2 + start_bin */
101:
	mov.l	@(0x0c,r4),r7
	add	r0,r7		/* nr_src + start_bin */
	mov.l	@(0x10,r4),r8
	add	r0,r8		/* post_gain + start_bin */
	mov.l	@(0x14,r4),r9
	add	r0,r9		/* in_04 + start_bin */
	mov.l	@(0x18,r4),r10
	add	r0,r10		/* in_10 + start_bin */
	mov.l	@(0x1c,r4),r12	/* seed_ptr */
	mov.l	@r12,r13	/* seed */
	mov	r4,r2
	add	#0x30,r2
	fmov.s	@r2+,fr15	/* min_comb (-inf if flag_1c) */
	fmov.s	@r2+,fr14	/* cng_f0 */
	fmov.s	@r2+,fr13	/* cng_f11 */
	fmov.s	@r2+,fr12	/* cng_f10 (-inf if !(do_cng&&both_on)) */
	mov.l	@r4,r4
	add	r3,r4		/* in_spec + 2*start_bin */
	/* Load float constants */
	mova	8f,r0
	fmov.s	@r0+,fr11	/* 0.01f */
	fmov.s	@r0+,fr10	/* 0.1f */
	fmov.s	@r0+,fr9	/* 0x00000000 (dr8 lo) */
	fmov.s	@r0+,fr8	/* 0x41f00000 (dr8 hi = 2^32) */
	fmov.s	@r0+,fr6	/* 2^-31 */
	fmov.s	@r0+,fr7	/* 1.0f */
	mov	#2,r1
	tst	r1,r14
	bf	13f
	/* !do_rae_cng: load -inf into fr11 and fr10 */
	fmov.s	@r0,fr11
	fmov	fr11,fr10
13:
	mov	#1,r1
	and	r1,r14		/* r14 = has_post (0 or 1) */
	cmp/pl	r11
	bf	7f
	fldi1	fr0
	mov	#0,r0
	.align	2
1:
	tst	r6,r6
	bt.s	102f
	fmov.s	@r7+,fr1	/* nr = nr_src[i] */
	fmov.s	@r6+,fr0	/* r2 = rae_buf2[i] */
	fmul	fr0,fr1		/* g = r2 * nr */
102:
	fcmp/gt	fr15,fr1
	bt	2f
	fmov	fr15,fr1
2:
	tst	r14,r14
	bt	21f
	fmov.s	@(r0,r8),fr2	/* pg = post_gain[i] */
	fmul	fr2,fr1		/* g *= pg */
21:
	fcmp/gt	fr0,fr11	/* 0.01f > r2? */
	bt	5f
	fcmp/gt	fr0,fr10	/* 0.1f > r2? */
	bf	3f
	fmov.s	@(r0,r9),fr3
	fmov.s	@(r0,r10),fr4
	fmul	fr13,fr3
	fmul	fr0,fr4
	fcmp/gt	fr4,fr3
	bt	5f
3:
	fcmp/gt	fr1,fr12	/* cng_f10 > g? */
	bf	4f
	fmov.s	@(r0,r9),fr3
	fmov.s	@(r0,r10),fr4
	fmul	fr12,fr3
	fmul	fr1,fr4
	fcmp/gt	fr4,fr3
	bt	5f
4:
	fmov.s	@r4+,fr3
	fmov.s	@r4+,fr4
	fmul	fr1,fr3
	fmul	fr1,fr4
	fmov.s	fr3,@r5
	add	#4,r5
	fmov.s	fr4,@r5
	add	#4,r5
	dt	r11
	bf.s	1b
	add	#4,r0
	bra	7f
	nop
5:
	/* Inline comfort-noise bin generator */
	fmov.s	@(r0,r9),fr5	/* in_04[i] */
	tst	r14,r14
	bt	51f
	fmov.s	@(r0,r8),fr2	/* post_gain[i] */
	fmul	fr2,fr5		/* in_04[i] * pg */
51:
	fmul	fr14,fr5	/* amp = (in_04[i] * pg) * cng_f0 */
	mov.l	r0,@-r15
	mov.l	9f,r0		/* LCG_A */
	mov.l	12f,r1		/* LCG_C */
	mul.l	r0,r13
	sts	macl,r2
	add	r1,r2		/* s0 */
	mul.l	r0,r2
	sts	macl,r3
	add	r1,r3		/* s1 */
	mul.l	r0,r3
	sts	macl,r13
	add	r1,r13		/* s2 */
	mul.l	r0,r13
	sts	macl,r0
	add	r1,r0		/* s3 */
	mov	#0x0c,r1
	shll16	r1
	lds	r1,fpscr	/* PR=1 */
	lds	r2,fpul
	cmp/pz	r2
	bt.s	61f
	float	fpul,dr2
	fadd	dr8,dr2
61:
	fcnvds	dr2,fpul
	fsts	fpul,fr0
	lds	r3,fpul
	cmp/pz	r3
	bt.s	62f
	float	fpul,dr2
	fadd	dr8,dr2
62:
	fcnvds	dr2,fpul
	fsts	fpul,fr1
	lds	r13,fpul
	cmp/pz	r13
	bt.s	63f
	float	fpul,dr2
	fadd	dr8,dr2
63:
	fcnvds	dr2,fpul
	fsts	fpul,fr4
	lds	r0,fpul
	cmp/pz	r0
	bt.s	64f
	float	fpul,dr2
	fadd	dr8,dr2
64:
	fcnvds	dr2,fpul
	fsts	fpul,fr2
	mov	r0,r13		/* seed = s3 */
	mov	#0x04,r1
	shll16	r1
	lds	r1,fpscr	/* PR=0 */
	fmul	fr6,fr0
	fmul	fr6,fr1
	fmul	fr6,fr4
	fmul	fr6,fr2
	fsub	fr7,fr0
	fsub	fr7,fr1
	fsub	fr7,fr4
	fsub	fr7,fr2
	fadd	fr1,fr0
	fadd	fr2,fr4
	fmul	fr5,fr0
	fmul	fr5,fr4
	fmov.s	fr0,@r5
	add	#4,r5
	fmov.s	fr4,@r5
	add	#4,r5
	add	#8,r4
	mov.l	@r15+,r0
	dt	r11
	bt	7f
	bra	1b
	add	#4,r0
7:
	mov.l	r13,@r12
	mov.l	@r15+,r3	/* trailing_floats */
	cmp/pl	r3
	bf	72f
	mov	#0,r0
71:
	mov.l	r0,@r5
	dt	r3
	bf.s	71b
	add	#4,r5
72:
	lds.l	@r15+,fpscr
	fmov.s	@r15+,fr15
	fmov.s	@r15+,fr14
	fmov.s	@r15+,fr13
	fmov.s	@r15+,fr12
	mov.l	@r15+,r14
	mov.l	@r15+,r13
	mov.l	@r15+,r12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8
	.align	2
8:
	.long	0x3c23d70a, 0x3dcccccd
	.long	0x00000000, 0x41f00000
	.long	0x30000000, 0x3f800000
	.long	0xff800000
9:	.long	0x7ff8a3ed
12:	.long	0x2aa01d31

/* int aec_k_ana_ingest(const struct ana_ingest_args *a)
 * Single-pass int16 RMS (0x36900), clip/min/max stats (0x360d8), and float ring write (0x23758). */
	FUNC	aec_k_ana_ingest
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	mov.l	r12,@-r15
	mov.l	r13,@-r15
	mov.l	r14,@-r15
	sts.l	fpscr,@-r15
	mov.l	r4,@-r15	/* save args pointer on stack */
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov.l	@(0x00,r4),r2	/* in_pcm */
	mov.l	@(0x04,r4),r5	/* ring_p1 */
	mov.l	@(0x0c,r4),r14	/* n1 */
	mov.l	@(0x10,r4),r1	/* n2 */
	mov.l	@(0x14,r4),r6	/* thresh */
	mov	r2,r4		/* r4 = in_pcm */
	mov.w	@r4,r8		/* max_s = in_pcm[0] */
	mov	r8,r9		/* min_s = in_pcm[0] */
	mov	r6,r7
	add	r7,r7		/* 2 * thresh */
	mov	#0,r10		/* clips */
	mov	#0,r11		/* sum */
	mov.l	8f,r12		/* 0x3fffffff */
	mov	#0,r13		/* shift */
	mov	#0,r3		/* const 0 for addc */
	mov.l	r1,@-r15	/* save n2_remaining on stack */
	cmp/pl	r14
	bf	4f
	.align	2
1:
	mov.w	@r4+,r2
	muls.w	r2,r2
	lds	r2,fpul
	float	fpul,fr0
	fmov.s	fr0,@r5
	add	#4,r5
	cmp/gt	r8,r2
	bt.s	11f
	sts	macl,r0
	cmp/ge	r9,r2
	bt	12f
	bra	12f
	mov	r2,r9
11:
	mov	r2,r8
12:
	add	r6,r2
	cmp/hi	r7,r2
	addc	r3,r10
	add	r0,r11
	cmp/gt	r12,r11
	bt	2f
	dt	r14
	bf	1b
	bra	4f
	nop
2:
	shar	r11
	add	#1,r13
	dt	r14
	bt	4f
	.align	2
3:
	mov.w	@r4+,r2
	muls.w	r2,r2
	lds	r2,fpul
	float	fpul,fr0
	fmov.s	fr0,@r5
	add	#4,r5
	cmp/gt	r8,r2
	bt.s	31f
	sts	macl,r0
	cmp/ge	r9,r2
	bt	32f
	bra	32f
	mov	r2,r9
31:
	mov	r2,r8
32:
	add	r6,r2
	cmp/hi	r7,r2
	addc	r3,r10
	neg	r13,r1
	shad	r1,r0
	add	r0,r11
	cmp/gt	r12,r11
	bf	33f
	shar	r11
	add	#1,r13
33:
	dt	r14
	bf	3b
4:
	/* Check if chunk 2 (n2 > 0) remains */
	mov.l	@r15,r14
	cmp/pl	r14
	bf	5f
	mov.l	r3,@r15		/* n2_remaining = 0 */
	mov.l	@(4,r15),r1	/* args ptr */
	mov.l	@(0x08,r1),r5	/* ring_p2 */
	tst	r13,r13
	bt	1b
	bra	3b
	nop
5:
	add	#4,r15		/* pop n2_remaining */
	mov.l	@r15+,r4	/* pop args ptr */
	/* Update clip stats (matches 0x360d8) */
	mov.l	@(0x18,r4),r7	/* out_clips */
	mov.l	@(0x1c,r4),r2	/* stats */
	mov	r2,r1
	add	#8,r1
	mov.w	@r1,r6
	cmp/ge	r8,r6
	bt	51f
	mov.w	r8,@r1
51:
	add	#2,r1
	mov.w	@r1,r6
	cmp/gt	r9,r6
	bf	52f
	mov.w	r9,@r1
52:
	mov.w	r10,@r7
	mov.l	@(4,r2),r1
	add	r10,r1
	mov.l	r1,@(4,r2)
	mov.l	@r2,r1
	add	#1,r1
	mov.l	r1,@r2
	/* Compute RMS (matches 0x36900) */
	mov.l	@(0x0c,r4),r5
	mov.l	@(0x10,r4),r1
	add	r1,r5		/* hop = n1 + n2 */
	mov	r11,r0		/* sum */
	mov	#127,r1
	add	#1,r1
	cmp/eq	r1,r5
	bf	6f
	mov	#-7,r1
	shad	r1,r0
	bra	7f
	nop
6:
	mov	#0x0c,r1
	shll16	r1
	lds	r1,fpscr
	lds	r0,fpul
	float	fpul,dr0
	lds	r5,fpul
	float	fpul,dr2
	fdiv	dr2,dr0
	ftrc	dr0,fpul
	sts	fpul,r0
7:
	mov	#1,r1
	tst	r1,r13
	bt	71f
	add	r0,r0
	add	#-1,r13
71:
	cmp/pl	r0
	bf.s	74f
	mov	#0,r1
	mov	#0x0c,r1
	shll16	r1
	lds	r1,fpscr
	lds	r0,fpul
	float	fpul,dr0
	fsqrt	dr0
	ftrc	dr0,fpul
	sts	fpul,r0
	mov.w	9f,r1
	cmp/hi	r1,r0
	bf	72f
	mov	r1,r0
72:
	exts.w	r0,r0
	shlr	r13
	shld	r13,r0
	cmp/gt	r1,r0
	bf	73f
	mov	r1,r0
73:
	bra	75f
	exts.w	r0,r0
74:
	mov	#0,r0
75:
	lds.l	@r15+,fpscr
	mov.l	@r15+,r14
	mov.l	@r15+,r13
	mov.l	@r15+,r12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8
	.align	2
8:	.long	0x3fffffff
9:	.word	0x7fff

/* int aec_k_ana_dc_check(float *spec, int n_bins, float dc_thresh) */
	FUNC	aec_k_ana_dc_check
	sts.l	fpscr,@-r15
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov	r4,r6
	mov	r4,r1
	fmov.s	@r1+,fr2
	fmov.s	@r1+,fr1
	fabs	fr2
	fabs	fr1
	fadd	fr1,fr2
	fldi0	fr3
	fcmp/gt	fr3,fr2
	bf	10f
	mova	8f,r0
	fmov.s	@r0,fr1
	fmov	fr5,fr3
	fmul	fr2,fr3
	fmul	fr1,fr3
10:
	fldi0	fr4
	cmp/pl	r5
	bf	3f
	mov	r5,r1
	shlr	r1
	tst	r1,r1
	bt	2f
	.align	2
1:
	fmov.s	@r4+,fr0
	fmov.s	@r4+,fr1
	fabs	fr0
	fabs	fr1
	fadd	fr1,fr0
	fadd	fr0,fr4
	fmov.s	@r4+,fr0
	fmov.s	@r4+,fr1
	fabs	fr0
	fabs	fr1
	fadd	fr1,fr0
	dt	r1
	bf.s	1b
	fadd	fr0,fr4
2:
	mov	#1,r1
	tst	r1,r5
	bt	3f
	fmov.s	@r4+,fr0
	fmov.s	@r4+,fr1
	fabs	fr0
	fabs	fr1
	fadd	fr1,fr0
	fadd	fr0,fr4
3:
	mov	#0,r0
	mov.l	r0,@r6
	mov.l	r0,@(4,r6)
	fcmp/gt	fr3,fr4
	movt	r0
	xor	#1,r0
	rts
	lds.l	@r15+,fpscr
	.align	2
8:	.long	0x3f820000

/* int aec_k_syn_out(float *ring_p1, int n1, float *ring_p2, int n2, int16_t *out_pcm, float scale, float lim) */
	FUNC	aec_k_syn_out
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	mov.l	r12,@-r15
	mov.l	r13,@-r15
	mov.l	r14,@-r15
	sts.l	fpscr,@-r15
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov.l	@(32,r15),r8	/* out_pcm */
	mov	r6,r12		/* ring_p2 */
	mov	r7,r13		/* n2 */
	mov	r5,r14
	add	r7,r14		/* hop = n1 + n2 */
	mov	#0,r9		/* sum */
	mov.l	8f,r10		/* 0x3fffffff */
	mov	#0,r11		/* shift */
	fldi0	fr3
	fmov	fr4,fr2
	fneg	fr2		/* -lim */
	ftrc	fr2,fpul
	sts	fpul,r6		/* (int)(-lim) */
	ftrc	fr4,fpul
	sts	fpul,r7		/* (int)(+lim) */
	cmp/pl	r5
	bf	4f
	.align	2
1:
	fmov.s	@r4,fr0
	fmov.s	fr3,@r4
	fmul	fr5,fr0
	add	#4,r4
	fcmp/gt	fr0,fr2
	bt.s	11f
	mov	r6,r0
	fcmp/gt	fr4,fr0
	bt.s	11f
	mov	r7,r0
	ftrc	fr0,fpul
	sts	fpul,r0
11:
	exts.w	r0,r0
	mov.w	r0,@r8
	muls.w	r0,r0
	add	#2,r8
	sts	macl,r1
	add	r1,r9
	cmp/gt	r10,r9
	bt	2f
	dt	r5
	bf	1b
	bra	4f
	nop
2:
	shar	r9
	add	#1,r11
	dt	r5
	bt	4f
	.align	2
3:
	fmov.s	@r4,fr0
	fmov.s	fr3,@r4
	fmul	fr5,fr0
	add	#4,r4
	fcmp/gt	fr0,fr2
	bt.s	31f
	mov	r6,r0
	fcmp/gt	fr4,fr0
	bt.s	31f
	mov	r7,r0
	ftrc	fr0,fpul
	sts	fpul,r0
31:
	exts.w	r0,r0
	mov.w	r0,@r8
	muls.w	r0,r0
	add	#2,r8
	neg	r11,r2
	sts	macl,r1
	shad	r2,r1
	add	r1,r9
	cmp/gt	r10,r9
	bf	32f
	shar	r9
	add	#1,r11
32:
	dt	r5
	bf	3b
4:
	cmp/pl	r13
	bf	5f
	mov	r12,r4
	mov	r13,r5
	mov	#0,r13
	tst	r11,r11
	bt	1b
	bra	3b
	nop
5:
	/* RMS tail matching 0x36900 */
	mov	r9,r0
	mov	#127,r1
	add	#1,r1
	cmp/eq	r1,r14
	bf	6f
	mov	#-7,r1
	shad	r1,r0
	bra	7f
	nop
6:
	mov	#0x0c,r1
	shll16	r1
	lds	r1,fpscr
	lds	r0,fpul
	float	fpul,dr0
	lds	r14,fpul
	float	fpul,dr2
	fdiv	dr2,dr0
	ftrc	dr0,fpul
	sts	fpul,r0
7:
	mov	#1,r1
	tst	r1,r11
	bt	71f
	add	r0,r0
	add	#-1,r11
71:
	cmp/pl	r0
	bf.s	74f
	mov	#0,r1
	mov	#0x0c,r1
	shll16	r1
	lds	r1,fpscr
	lds	r0,fpul
	float	fpul,dr0
	fsqrt	dr0
	ftrc	dr0,fpul
	sts	fpul,r0
	mov.w	9f,r1
	cmp/hi	r1,r0
	bf	72f
	mov	r1,r0
72:
	exts.w	r0,r0
	shlr	r11
	shld	r11,r0
	cmp/gt	r1,r0
	bf	73f
	mov	r1,r0
73:
	bra	75f
	exts.w	r0,r0
74:
	mov	#0,r0
75:
	lds.l	@r15+,fpscr
	mov.l	@r15+,r14
	mov.l	@r15+,r13
	mov.l	@r15+,r12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8
	.align	2
8:	.long	0x3fffffff
9:	.word	0x7fff

/* void aec_k_step_size(const float *a, const float *b, const float *c, float *out, int n, int extra)
 * Hook 0x11484: fused NLMS step-size computation. */
	FUNC	aec_k_step_size
	mov.l	@r15,r2	/* n */
	mov.l	@(4,r15),r3	/* extra */
	sts.l	fpscr,@-r15
	cmp/pl	r2
	bf	9f
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mova	8f,r0
	fmov.s	@r0+,fr5	/* 1e-10f */
	fmov.s	@r0,fr4		/* 0.1f */
	fldi1	fr6
	fldi0	fr7
	cmp/pl	r3
	bt	5f
	.align	2
1:
	fmov.s	@r4+,fr2
	fmov.s	@r6+,fr1
	fmov.s	@r5+,fr3
	fmul	fr1,fr2
	fadd	fr5,fr3
	fcmp/gt	fr3,fr2
	bt.s	3f
	fmov	fr6,fr0
	fmov	fr3,fr1
	fmul	fr4,fr1
	fcmp/gt	fr2,fr1
	bt.s	3f
	fmov	fr7,fr0
	fdiv	fr3,fr2
	fmul	fr2,fr2
	fmov	fr2,fr0
3:
	fmov.s	fr0,@r7
	dt	r2
	bf.s	1b
	add	#4,r7
	bra	9f
	nop
	.align	2
5:
	fmov.s	@r4+,fr2
	fmov.s	@r6+,fr1
	fmov.s	@r5+,fr3
	fmul	fr1,fr2
	fadd	fr5,fr3
	fcmp/gt	fr3,fr2
	bt.s	6f
	fmov	fr6,fr0
	fmov	fr3,fr1
	fmul	fr4,fr1
	fcmp/gt	fr2,fr1
	bt.s	6f
	fmov	fr7,fr0
	fdiv	fr3,fr2
	fmul	fr2,fr2
	fmov	fr2,fr0
6:
	fmov	fr0,fr1
	fmul	fr4,fr1
	fmul	fr1,fr0
	fmov.s	fr0,@r7
	dt	r2
	bf.s	5b
	add	#4,r7
9:
	rts
	lds.l	@r15+,fpscr
	.align	2
8:	.long	0x2edbe6ff, 0x3dcccccd

/* void aec_k_far_vad_mag(const struct far_vad_mag_args *a) */
	FUNC	aec_k_far_vad_mag
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	fmov.s	fr12,@-r15
	fmov.s	fr13,@-r15
	fmov.s	fr14,@-r15
	fmov.s	fr15,@-r15
	sts.l	fpscr,@-r15
	mov.l	@(0x10,r4),r2	/* n_bins */
	cmp/pl	r2
	bt	0f
	bra	9f
	nop
0:
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov	r2,r11		/* save n_bins */
	mov.l	@(0x00,r4),r5	/* ref_spec */
	mov.l	@(0x04,r4),r6	/* mag1 */
	mov	r6,r8		/* mag1 base */
	mov.l	@(0x08,r4),r7	/* inv_mag */
	mov	r7,r9		/* inv_mag base */
	mov.l	@(0x0c,r4),r10	/* mag2 */
	mov.l	@(0x14,r4),r3	/* do_inv */
	mov	r4,r0
	add	#0x18,r0
	fmov.s	@r0+,fr8	/* u1 */
	fmov.s	@r0+,fr9	/* d1 */
	fmov.s	@r0+,fr10	/* u2 */
	fmov.s	@r0,fr11	/* d2 */
	mova	8f,r0
	fmov.s	@r0+,fr12	/* +eps (0x26901d7d) */
	fmov.s	@r0+,fr13	/* -eps (0xa6901d7d) */
	fmov.s	@r0,fr14	/* 1e-10f (0x2edbe6ff) */
	fldi1	fr15		/* 1.0f */
	tst	r3,r3
	bt	50f
	.align	2
1:
	fmov.s	@r5+,fr0	/* re */
	fmov.s	@r5+,fr1	/* im */
	fabs	fr0
	fabs	fr1
	fmov.s	@r6,fr2		/* cur1 */
	fadd	fr1,fr0		/* m = |re| + |im| */
	fmov	fr0,fr3
	fsub	fr2,fr3		/* diff1 = m - cur1 */
	fcmp/gt	fr12,fr3
	bt	2f
	fcmp/gt	fr3,fr13
	bf	4f
	bra	3f
	fmul	fr9,fr3
2:
	fmul	fr8,fr3
3:
	fadd	fr3,fr2
	fmov.s	fr2,@r6
4:
	/* Start inv = (cur1 > 1e-10f) ? 1.0f/cur1 : 1.0f in fr4 under mag2 update */
	fcmp/gt	fr14,fr2
	bf.s	5f
	fmov	fr15,fr4
	fdiv	fr2,fr4
5:
	fmov.s	@r10,fr5	/* cur2 */
	fsub	fr5,fr0		/* diff2 = m - cur2 */
	fcmp/gt	fr12,fr0
	bt	6f
	fcmp/gt	fr0,fr13
	bf	7f
	bra	61f
	fmul	fr11,fr0
6:
	fmul	fr10,fr0
61:
	fadd	fr0,fr5
	fmov.s	fr5,@r10
7:
	fmov.s	fr4,@r7
	add	#4,r6
	add	#4,r7
	dt	r2
	bf.s	1b
	add	#4,r10
	mov	#1,r0
	cmp/gt	r0,r11
	bf	9f
	mov	#4,r0
	fmov.s	@(r0,r8),fr0
	fmov.s	@(r0,r9),fr1
	fmov.s	fr0,@r8
	bra	9f
	fmov.s	fr1,@r9
	.align	2
50:
	fldi0	fr4
51:
	fmov.s	@r5+,fr0
	fmov.s	@r5+,fr1
	fabs	fr0
	fabs	fr1
	fmov.s	@r6,fr2
	fadd	fr1,fr0
	fmov	fr0,fr3
	fsub	fr2,fr3
	fcmp/gt	fr12,fr3
	bt	52f
	fcmp/gt	fr3,fr13
	bf	54f
	bra	53f
	fmul	fr9,fr3
52:
	fmul	fr8,fr3
53:
	fadd	fr3,fr2
	fmov.s	fr2,@r6
54:
	fmov.s	@r10,fr5
	fsub	fr5,fr0
	fcmp/gt	fr12,fr0
	bt	56f
	fcmp/gt	fr0,fr13
	bf	57f
	bra	561f
	fmul	fr11,fr0
56:
	fmul	fr10,fr0
561:
	fadd	fr0,fr5
	fmov.s	fr5,@r10
57:
	fmov.s	fr4,@r7
	add	#4,r6
	add	#4,r7
	dt	r2
	bf.s	51b
	add	#4,r10
	mov	#1,r0
	cmp/gt	r0,r11
	bf	9f
	mov	#4,r0
	fmov.s	@(r0,r8),fr0
	fmov.s	fr0,@r8
9:
	lds.l	@r15+,fpscr
	fmov.s	@r15+,fr15
	fmov.s	@r15+,fr14
	fmov.s	@r15+,fr13
	fmov.s	@r15+,fr12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8
	.align	2
8:	.long	0x26901d7d, 0xa6901d7d, 0x2edbe6ff

/* void aec_k_far_vad_bwd_sum(const float *mag1, float *work, const float *nf, int n,
 *                            int b0, int b1, float *sums, float alpha) */
	FUNC	aec_k_far_vad_bwd_sum
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	sts.l	fpscr,@-r15
	mov.l	@(12,r15),r8	/* b0 */
	mov.l	@(16,r15),r9	/* b1 */
	mov.l	@(20,r15),r3	/* sums */
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	fldi1	fr4
	fsub	fr5,fr4		/* om_alpha = 1.0f - alpha */
	mova	8f,r0
	fmov.s	@r0,fr3		/* 0.5f */
	add	#4,r4		/* r4 = &mag1[1] */
	mov	r4,r1
	fmov.s	@r1+,fr1	/* mag1[1] */
	fmov.s	@r1,fr2		/* mag1[2] */
	fadd	fr2,fr1
	fmul	fr3,fr1		/* work[0] = (mag1[1] + mag1[2]) * 0.5f */
	fmov.s	fr1,@r5
	/* Forward pass: i = 1 .. n-1 */
	mov	r7,r0
	add	#-1,r0
	cmp/pl	r0
	bf	2f
	mov	r5,r2
	add	#4,r2		/* &work[1] */
	.align	2
1:
	fmov.s	@r4+,fr2
	fmul	fr4,fr1
	fmul	fr5,fr2
	fadd	fr2,fr1
	fmov.s	fr1,@r2
	dt	r0
	bf.s	1b
	add	#4,r2
	/* Backward pass: i = n-2 .. 0 (r2 is &work[n], fr1 is work[n-1]) */
	mov	r7,r0
	add	#-1,r0
	cmp/pl	r0
	bf	2f
	add	#-8,r2		/* &work[n-2] */
	.align	2
11:
	fmov.s	@r2,fr2
	fsub	fr2,fr1
	fmul	fr4,fr1
	fadd	fr2,fr1
	fmov.s	fr1,@r2
	dt	r0
	bf.s	11b
	add	#-4,r2
2:
	/* Band sum: i = b0 .. b1-1 */
	fldi0	fr6
	fldi0	fr7
	mov	r9,r0
	sub	r8,r0
	cmp/pl	r0
	bf	4f
	shll2	r8
	add	r8,r5
	add	r8,r6
	.align	2
3:
	fmov.s	@r5+,fr0
	fmov.s	@r6+,fr1
	fadd	fr0,fr6
	dt	r0
	bf.s	3b
	fadd	fr1,fr7
4:
	fmov.s	fr6,@r3
	add	#4,r3
	fmov.s	fr7,@r3
	lds.l	@r15+,fpscr
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8
	.align	2
8:	.long	0x3f000000

/* void aec_k_far_vad_nf(const float *work, float *nf, int n, float up_mult, float dn_alpha) */
	FUNC	aec_k_far_vad_nf
	sts.l	fpscr,@-r15
	cmp/pl	r6
	bf	9f
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	fldi0	fr6
	fldi1	fr7
	.align	2
1:
	fmov.s	@r4+,fr1
	fmov.s	@r5,fr2
	fsub	fr2,fr1
	fcmp/gt	fr6,fr1
	bt.s	2f
	fmov	fr2,fr0
	fmul	fr4,fr1
	fadd	fr1,fr0
	fcmp/gt	fr7,fr0
	bt	3f
	bra	3f
	fmov	fr7,fr0
2:
	fmul	fr5,fr0
3:
	fmov.s	fr0,@r5
	dt	r6
	bf.s	1b
	add	#4,r5
9:
	rts
	lds.l	@r15+,fpscr

/* int aec_k_dtd_pass1(const struct dtd_p1_args *a)
 * Forward stride-2 complex L1 norms + 1-pole smooth + backward 1-pole smooth for 0x20eac. */
	FUNC	aec_k_dtd_pass1
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	mov.l	r12,@-r15
	mov.l	r13,@-r15
	fmov.s	fr12,@-r15
	fmov.s	fr13,@-r15
	fmov.s	fr14,@-r15
	fmov.s	fr15,@-r15
	sts.l	fpscr,@-r15
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov.l	@(0x1c,r4),r1	/* start_bin */
	mov.l	@(0x20,r4),r2	/* end_bin */
	mov.l	@(0x18,r4),r13	/* out_last_j */
	mov	r2,r10
	sub	r1,r10
	add	#-1,r10
	shar	r10		/* n_iters = (end_bin - start_bin - 1) >> 1 */
	mov	r1,r0
	add	r10,r0
	mov.l	r0,@r13		/* *out_last_j = start_bin + n_iters */
	mov	r10,r11
	add	#1,r11		/* total_j = n_iters + 1 */
	mov	r1,r0
	shll2	r0		/* start_bin * 4 */
	mov	r0,r3
	shll	r3		/* start_bin * 8 */
	mov.l	@(0x00,r4),r5
	add	r3,r5		/* spec_a + 2*start_bin */
	mov.l	@(0x04,r4),r6
	add	r3,r6		/* spec_b + 2*start_bin */
	mov.l	@(0x0c,r4),r7
	add	r0,r7		/* noise_floor + start_bin */
	mov.l	@(0x10,r4),r8
	add	r0,r8		/* cur_a + start_bin */
	mov.l	@(0x14,r4),r9
	add	r0,r9		/* cur_b + start_bin */
	mov	r4,r2
	add	#0x24,r2
	fmov.s	@r2+,fr11	/* nf_scale */
	fmov.s	@r2+,fr10	/* nf_min */
	fmov.s	@r2+,fr9	/* th_b */
	fmov.s	@r2,fr13	/* smooth_a */
	fldi1	fr12
	fsub	fr13,fr12	/* om_a = 1.0f - smooth_a */
	mov.l	@(0x08,r4),r4
	add	r3,r4		/* spec_c + 2*start_bin */
	mov	#0,r12		/* c5 = 0 */
	/* First bin (j = start_bin): no forward smooth */
	fmov.s	@r7,fr4
	add	#8,r7
	fmul	fr11,fr4
	fcmp/gt	fr10,fr4
	bt	10f
	fmov	fr10,fr4
10:
	/* mc = max(|spec_c|, fl) -> fr14 */
	fmov.s	@r4+,fr0
	fmov.s	@r4+,fr1
	add	#8,r4
	fabs	fr0
	fabs	fr1
	fadd	fr1,fr0
	fcmp/gt	fr4,fr0
	bt.s	11f
	fmov	fr0,fr14
	fmov	fr4,fr14
11:
	/* ma = max(|spec_a|, fl) -> fr15 */
	fmov.s	@r5+,fr0
	fmov.s	@r5+,fr1
	add	#8,r5
	fabs	fr0
	fabs	fr1
	fadd	fr1,fr0
	fcmp/gt	fr4,fr0
	bt.s	12f
	fmov	fr0,fr15
	fmov	fr4,fr15
12:
	/* mb = |spec_b| -> fr2 */
	fmov.s	@r6+,fr2
	fmov.s	@r6+,fr1
	add	#8,r6
	fabs	fr2
	fabs	fr1
	fadd	fr1,fr2
	fcmp/gt	fr4,fr2
	bf	13f
	fmov	fr9,fr1
	fmul	fr15,fr1
	fcmp/gt	fr2,fr1
	movt	r0
	add	r0,r12
13:
	fmov.s	fr14,@r8
	add	#4,r8
	fmov.s	fr15,@r9
	add	#4,r9
	cmp/pl	r10
	bf	3f
	.align	2
2:
	fmov.s	@r7,fr4
	add	#8,r7
	fmul	fr11,fr4
	fcmp/gt	fr10,fr4
	bt	20f
	fmov	fr10,fr4
20:
	fmov.s	@r4+,fr6
	fmov.s	@r4+,fr1
	add	#8,r4
	fabs	fr6
	fabs	fr1
	fadd	fr1,fr6
	fcmp/gt	fr4,fr6
	bt	21f
	fmov	fr4,fr6
21:
	fmov.s	@r5+,fr3
	fmov.s	@r5+,fr1
	add	#8,r5
	fabs	fr3
	fabs	fr1
	fadd	fr1,fr3
	fcmp/gt	fr4,fr3
	bt	22f
	fmov	fr4,fr3
22:
	fmov.s	@r6+,fr2
	fmov.s	@r6+,fr1
	add	#8,r6
	fabs	fr2
	fabs	fr1
	fadd	fr1,fr2
	fcmp/gt	fr4,fr2
	bf	23f
	fmov	fr9,fr1
	fmul	fr3,fr1
	fcmp/gt	fr2,fr1
	movt	r0
	add	r0,r12
23:
	fmul	fr13,fr6
	fmul	fr12,fr14
	fadd	fr6,fr14
	fmov.s	fr14,@r8
	add	#4,r8
	fmul	fr13,fr3
	fmul	fr12,fr15
	fadd	fr3,fr15
	fmov.s	fr15,@r9
	dt	r10
	bf.s	2b
	add	#4,r9
3:
	/* Backward smooth: j = last_j down to start_bin (total_j = r11 iterations) */
	/* r8 currently points to cur_a[last_j + 1], r9 to cur_b[last_j + 1] */
	fmov.s	@r8,fr14
	fmov.s	@r9,fr15
	add	#-4,r8
	add	#-4,r9
	.align	2
4:
	fmov.s	@r8,fr0
	fmov.s	@r9,fr1
	fmul	fr12,fr14
	fmul	fr13,fr0
	fadd	fr0,fr14
	fmov.s	fr14,@r8
	fmul	fr12,fr15
	fmul	fr13,fr1
	fadd	fr1,fr15
	fmov.s	fr15,@r9
	add	#-4,r8
	dt	r11
	bf.s	4b
	add	#-4,r9
	mov	r12,r0
	lds.l	@r15+,fpscr
	fmov.s	@r15+,fr15
	fmov.s	@r15+,fr14
	fmov.s	@r15+,fr13
	fmov.s	@r15+,fr12
	mov.l	@r15+,r13
	mov.l	@r15+,r12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8

/* void aec_k_dtd_pass2(const struct dtd_p2_args *a, int counts[5]) */
	FUNC	aec_k_dtd_pass2
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	mov.l	r12,@-r15
	mov.l	r13,@-r15
	mov.l	r14,@-r15
	fmov.s	fr12,@-r15
	fmov.s	fr13,@-r15
	fmov.s	fr14,@-r15
	fmov.s	fr15,@-r15
	sts.l	fpscr,@-r15
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov	r5,r3		/* r3 = counts[5] */
	mov.l	@(0x04,r4),r5	/* cur_b */
	mov.l	@(0x08,r4),r6	/* prev_a */
	mov.l	@(0x0c,r4),r7	/* prev_b */
	mov.l	@(0x10,r4),r8	/* peak_arr */
	mov.l	@(0x14,r4),r14	/* count */
	mov	r4,r2
	add	#0x18,r2
	fmov.s	@r2+,fr15	/* ratio_hi */
	fmov.s	@r2+,fr14	/* ratio_lo */
	fmov.s	@r2+,fr13	/* peak_decay */
	fmov.s	@r2+,fr11	/* th0 */
	fmov.s	@r2+,fr10	/* th1 */
	fmov.s	@r2+,fr9	/* th2 */
	fmov.s	@r2,fr8		/* th3 */
	mov.l	@r4,r4		/* cur_a */
	mova	8f,r0
	fmov.s	@r0,fr12	/* 0x3d01871e */
	mov	#0,r9		/* c0 */
	mov	#0,r10		/* c1 */
	mov	#0,r11		/* c2 */
	mov	#0,r12		/* c3 */
	mov	#0,r13		/* c4 */
	cmp/pl	r14
	bf	9f
	.align	2
1:
	fmov.s	@r4+,fr0	/* ca = cur_a[j] */
	fmov.s	@r5+,fr1	/* cb = cur_b[j] */
	/* Loop 4: update peak_arr[j] */
	fmov	fr1,fr4
	fmul	fr12,fr4	/* cb * 0x3d01871e */
	fmov.s	@r8,fr5		/* old peak */
	fcmp/gt	fr5,fr4
	bt	2f
	fmul	fr13,fr5
	fmov	fr5,fr4
2:
	fmov.s	fr4,@r8
	add	#4,r8
	/* Loop 5 early exit: ca > peak? */
	fcmp/gt	fr4,fr0
	bf.s	7f
	fmov.s	@r6+,fr2	/* pa = prev_a[j] */
	fmov.s	@r7+,fr3	/* pb = prev_b[j] */
	/* Loop 3: check transition flag (if any true -> skip Loop 5) */
	fmov	fr2,fr6
	fmul	fr15,fr6
	fcmp/gt	fr6,fr0		/* ca > pa * ratio_hi? */
	bt	6f
	fmov	fr3,fr7
	fmul	fr15,fr7
	fcmp/gt	fr7,fr1		/* cb > pb * ratio_hi? */
	bt	6f
	fmov	fr2,fr6
	fmul	fr14,fr6
	fcmp/gt	fr0,fr6		/* pa * ratio_lo > ca? */
	bt	6f
	fmov	fr3,fr7
	fmul	fr14,fr7
	fcmp/gt	fr1,fr7		/* pb * ratio_lo > cb? */
	bt	6f
	/* Loop 5: counts c0..c4 */
	fmov	fr11,fr6
	fmul	fr1,fr6		/* th0 * cb */
	fcmp/gt	fr6,fr0		/* ca > th0 * cb? */
	bf	4f
	add	#1,r10		/* c1++ */
	fmov	fr10,fr6
	fmul	fr1,fr6		/* th1 * cb */
	fcmp/gt	fr6,fr0		/* ca > th1 * cb? */
	bf	4f
	add	#1,r11		/* c2++ */
	add	#1,r9		/* c0++ */
4:
	fmov	fr9,fr6
	fmul	fr0,fr6		/* th2 * ca */
	fcmp/gt	fr6,fr1		/* cb > th2 * ca? */
	bf	6f
	add	#1,r12		/* c3++ */
	fmov	fr8,fr6
	fmul	fr0,fr6		/* th3 * ca */
	fcmp/gt	fr6,fr1		/* cb > th3 * ca? */
	movt	r0
	add	r0,r13		/* c4 += (cb > th3 * ca) */
6:
	dt	r14
	bf	1b
	bra	9f
	nop
7:
	dt	r14
	bf.s	1b
	add	#4,r7		/* advance prev_b (prev_a already advanced in bf.s delay slot) */
9:
	mov.l	r9,@r3
	mov.l	r10,@(4,r3)
	mov.l	r11,@(8,r3)
	mov.l	r12,@(12,r3)
	mov.l	r13,@(16,r3)
	lds.l	@r15+,fpscr
	fmov.s	@r15+,fr15
	fmov.s	@r15+,fr14
	fmov.s	@r15+,fr13
	fmov.s	@r15+,fr12
	mov.l	@r15+,r14
	mov.l	@r15+,r13
	mov.l	@r15+,r12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8
	.align	2
8:	.long	0x3d01871e

/* void aec_k_mic_nf(const float *a, const float *b, float *nf, int frame_cnt, int n, float up_mult, float dn_alpha)
 * Hook 0x10acc: mic/error noise-floor follower. */
	FUNC	aec_k_mic_nf
	mov.l	@r15,r2	/* n */
	sts.l	fpscr,@-r15
	cmp/pl	r2
	bf	9f
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov	#9,r1
	cmp/gt	r1,r7
	bt	3f
	.align	2
1:
	fmov.s	@r5+,fr1
	fmov.s	@r4+,fr3
	fcmp/gt	fr1,fr3
	bt.s	2f
	fmov	fr1,fr2
	fmov	fr3,fr2
2:
	fmov.s	@r6,fr1
	fsub	fr1,fr2
	fmul	fr4,fr2
	fadd	fr2,fr1
	fmov.s	fr1,@r6
	dt	r2
	bf.s	1b
	add	#4,r6
	bra	9f
	nop
3:
	fldi0	fr6
	.align	2
4:
	fmov.s	@r5+,fr1
	fmov.s	@r4+,fr3
	fcmp/gt	fr1,fr3
	bt.s	5f
	fmov	fr1,fr2
	fmov	fr3,fr2
5:
	fmov.s	@r6,fr1
	fsub	fr1,fr2
	fcmp/gt	fr6,fr2
	bt.s	6f
	fmul	fr4,fr2
	fadd	fr2,fr1
	bra	7f
	nop
6:
	fmul	fr5,fr1
7:
	fmov.s	fr1,@r6
	dt	r2
	bf.s	4b
	add	#4,r6
9:
	rts
	lds.l	@r15+,fpscr

/* void aec_k_aec_gain(...) - Hook 0x10400 */
	FUNC	aec_k_aec_gain
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	mov.l	r12,@-r15
	mov.l	r13,@-r15
	mov.l	r14,@-r15
	fmov.s	fr12,@-r15
	fmov.s	fr13,@-r15
	fmov.s	fr14,@-r15
	fmov.s	fr15,@-r15
	sts.l	fpscr,@-r15
	/* 12 saved regs = 48 bytes (0x30) */
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov	r15,r3
	add	#0x30,r3	/* r3 = caller sp */
	mov.l	@(0x14,r3),r1	/* cnt_ptr */
	mov.l	@(0x18,r3),r14	/* n */
	mov.l	@(0x1c,r3),r2	/* cfg */
	mov.l	@r1,r0
	mov	r2,r1
	add	#0x54,r1
	mov.l	@r1+,r1		/* *(cfg+0x54) = min_cnt */
	cmp/gt	r1,r0
	bf	10f
	mova	8f,r0
	fmov.s	@r0,fr1		/* 0.9f */
	fcmp/gt	fr1,fr7
	bf	9f
10:
	cmp/pl	r14
	bf	9f
	/* Load cfg+0x58..0x68 into fr10, fr9, fr8, fr14, fr15 */
	mov	r2,r1
	add	#0x58,r1
	fmov.s	@r1+,fr10	/* c0 */
	fmov.s	@r1+,fr9	/* c1 */
	fmov.s	@r1+,fr8	/* c2 */
	fmov.s	@r1+,fr14	/* c3 */
	fmov.s	@r1,fr15	/* c4 */
	/* Unpack array pointers: r4=ref_mag, r5=echo_mag, r6=ref_scaled, r7=inv_ref_mag,
	 * r8=err_mag, r9=mic_nf, r10=ref_nf, r11=echo_gain, r12=erle_arr */
	mov.l	@(0x00,r3),r8
	mov.l	@(0x04,r3),r9
	mov.l	@(0x08,r3),r10
	mov.l	@(0x0c,r3),r11
	mov.l	@(0x10,r3),r12
	mova	8f,r0
	add	#4,r0
	fmov.s	@r0+,fr13	/* 1e-20f */
	fmov.s	@r0,fr12	/* -1e-15f */
	fldi0	fr11		/* 0.0f */
	fldi1	fr7		/* 1.0f */
	mov	#0,r0
	.align	2
1:
	fmov.s	@(r0,r9),fr2	/* mic_nf[i] */
	fmov.s	@(r0,r6),fr3	/* ref_scaled[i] */
	fmov	fr10,fr1
	fmul	fr2,fr1
	fcmp/gt	fr1,fr3
	bt	2f
	fmul	fr8,fr2
	fcmp/gt	fr2,fr3
	bf	7f
	fmov.s	@(r0,r4),fr6	/* ref_mag[i] */
	fmov.s	@(r0,r10),fr1	/* ref_nf[i] */
	fmul	fr9,fr1
	fcmp/gt	fr1,fr6
	bf	7f
2:
	fmov.s	@(r0,r7),fr3	/* inv_ref_mag[i] */
	fmov.s	@(r0,r8),fr2	/* err_mag[i] */
	fmov.s	@(r0,r11),fr6	/* echo_gain[i] */
	fmov.s	@(r0,r5),fr1	/* echo_mag[i] */
	fmul	fr2,fr3
	fadd	fr13,fr1
	fsub	fr6,fr3
	fdiv	fr1,fr2		/* ratio = err_mag / (echo_mag + 1e-20f) */
	fcmp/gt	fr3,fr12	/* -1e-15f > d? */
	bf	3f
	fmul	fr4,fr3
	fadd	fr3,fr6
	fmov.s	fr6,@(r0,r11)
	bra	4f
	nop
3:
	fcmp/gt	fr11,fr3	/* d > 0.0f? */
	bf	4f
	fmul	fr5,fr6
	fmov.s	fr6,@(r0,r11)
4:
	fcmp/gt	fr7,fr2		/* ratio > 1.0f? */
	bt.s	5f
	fmov	fr7,fr1
	fmov	fr2,fr1
5:
	fmov.s	@(r0,r12),fr2	/* erle_arr[i] */
	fcmp/gt	fr1,fr2
	bt	6f
	fmul	fr14,fr2
	bra	61f
	nop
6:
	fmul	fr15,fr2
61:
	fmov.s	fr2,@(r0,r12)
7:
	dt	r14
	bf.s	1b
	add	#4,r0
9:
	lds.l	@r15+,fpscr
	fmov.s	@r15+,fr15
	fmov.s	@r15+,fr14
	fmov.s	@r15+,fr13
	fmov.s	@r15+,fr12
	mov.l	@r15+,r14
	mov.l	@r15+,r13
	mov.l	@r15+,r12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8
	.align	2
8:	.long	0x3f666666, 0x1e3ce508, 0xa6901d7d

/* void aec_k_subband_stats(...) - Hook 0x28f94: subband log-power & variance stats. */
	FUNC	aec_k_subband_stats
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	mov.l	r12,@-r15
	mov.l	r13,@-r15
	mov.l	r14,@-r15
	fmov.s	fr12,@-r15
	fmov.s	fr13,@-r15
	fmov.s	fr14,@-r15
	fmov.s	fr15,@-r15
	sts.l	fpscr,@-r15
	/* 12 saved regs = 48 (0x30) bytes; caller stack args at r15 + 0x30:
	 * +0x30: in_10, +0x34: st_0, +0x38: st_8 */
	mov.l	@r5,r14		/* n_bands */
	cmp/pl	r14
	bt	0f
	bra	9f
	nop
0:
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov	r4,r8		/* st */
	mov.l	@(4,r5),r9	/* b = bands */
	mov	r6,r10		/* frame_idx */
	mov	r7,r11		/* in_14 */
	mov.l	@(0x10,r8),r12	/* st_10 */
	mova	8f,r0
	fmov.s	@r0+,fr11	/* 0.001f (0x3a83126f) */
	fmov.s	@r0+,fr12	/* 301.03f (0x439683d7) */
	fmov.s	@r0+,fr13	/* 808.536f (0x444a2248) */
	fmov.s	@r0+,fr14	/* 422.219f (0x43d31bfb) */
	fmov.s	@r0+,fr15	/* 1228.801f (0x449999a2) */
	fmov.s	@r0+,fr10	/* -3000.0f (0xc53b8000) */
	fmov.s	@r0,fr9		/* 100000.0f (0x47c35000) */
	mov.l	81f,r13		/* 0x807fffff */
	.align	2
1:
	mov.l	@(0x30,r9),r1	/* start_bin */
	mov.l	@(0x38,r9),r7	/* len */
	mov	r9,r0
	add	#0x3c,r0
	fmov.s	@r0,fr5		/* inv_len */
	shll2	r1		/* byte_off = start_bin * 4 */
	mov.l	@(0x30,r15),r4	/* in_10 */
	mov.l	@(0x38,r15),r5	/* st_8 */
	add	r1,r4
	add	r1,r5
	fldi0	fr2		/* sum_in10 */
	fldi0	fr3		/* sum_st8 */
	mov	r7,r2
	cmp/pl	r2
	bf	2f
	.align	2
11:
	fmov.s	@r4+,fr0
	fmov.s	@r5+,fr1
	fadd	fr0,fr2
	dt	r2
	bf.s	11b
	fadd	fr1,fr3
2:
	/* cur_log = fastlog(sum_in10 * inv_len) -> fr6 */
	fmul	fr5,fr2
	fcmp/gt	fr11,fr2
	bf.s	21f
	fmov	fr10,fr6
	flds	fr2,fpul
	sts	fpul,r2
	mov	r2,r3
	mov	#-23,r0
	shld	r0,r3
	and	r13,r2
	add	#-0x7e,r3
	mov.l	82f,r0		/* 0x3f000000 */
	or	r0,r2
	lds	r3,fpul
	float	fpul,fr6
	lds	r2,fpul
	fsts	fpul,fr8
	fmov	fr8,fr0
	fmul	fr14,fr0
	fmul	fr12,fr6
	fmov	fr15,fr2
	fsub	fr0,fr2
	fsub	fr13,fr6
	fmul	fr8,fr2
	fadd	fr2,fr6
21:
	fmov.s	fr6,@r9		/* b->cur_log */
	/* ref_log = fastlog(sum_st8 * inv_len) -> fr7 */
	fmul	fr5,fr3
	fcmp/gt	fr11,fr3
	bf.s	22f
	fmov	fr10,fr7
	flds	fr3,fpul
	sts	fpul,r2
	mov	r2,r3
	mov	#-23,r0
	shld	r0,r3
	and	r13,r2
	add	#-0x7e,r3
	mov.l	82f,r0
	or	r0,r2
	lds	r3,fpul
	float	fpul,fr7
	lds	r2,fpul
	fsts	fpul,fr8
	fmov	fr8,fr0
	fmul	fr14,fr0
	fmul	fr12,fr7
	fmov	fr15,fr2
	fsub	fr0,fr2
	fsub	fr13,fr7
	fmul	fr8,fr2
	fadd	fr2,fr7
22:
	mov	#8,r0
	fmov.s	fr7,@(r0,r9)	/* b->ref_log */
	fmov	fr6,fr2
	fsub	fr7,fr2		/* diff_log = cur_log - ref_log */
	mov	#12,r0
	fmov.s	fr2,@(r0,r9)	/* b->diff_log */
	mov	#16,r0
	fmov.s	fr9,@(r0,r9)	/* b->var = 100000.0f */
	fldi0	fr0
	fcmp/gt	fr0,fr2		/* diff_log > 0.0f? */
	bf	4f
	/* Variance loop over in_14, st_10, st_0 */
	mov	r11,r4
	add	r1,r4		/* in_14 + start_bin */
	mov	r12,r5
	add	r1,r5		/* st_10 + start_bin */
	mov.l	@(0x34,r15),r6
	add	r1,r6		/* st_0 + start_bin */
	fldi0	fr4		/* sum_max */
	fldi0	fr3		/* sum_st0 */
	fldi0	fr7		/* sum_sq */
	mov	r7,r2
	cmp/pl	r2
	bf	32f
	.align	2
31:
	fmov.s	@r4+,fr1
	fmov.s	@r5+,fr0
	fcmp/gt	fr1,fr0
	bf	311f
	fmov	fr0,fr1
311:
	fmov.s	@r6+,fr0
	fadd	fr1,fr4
	fadd	fr0,fr3
	fsub	fr0,fr1
	fmul	fr1,fr1
	dt	r2
	bf.s	31b
	fadd	fr1,fr7
32:
	fsub	fr3,fr4		/* sum_max - sum_st0 */
	fmul	fr5,fr7		/* sum_sq * inv_len */
	fmul	fr5,fr4		/* mean_d */
	fmul	fr4,fr4		/* mean_d^2 */
	fsub	fr4,fr7		/* var */
	fldi0	fr0
	fcmp/gt	fr0,fr7
	bt	33f
	fmov	fr0,fr7
33:
	mov	#16,r0
	fmov.s	fr7,@(r0,r9)
4:
	/* Update smooth_log (b+4), var_smooth (b+0x24), hold_time (b+0x14) */
	mov	#1,r0
	cmp/hi	r0,r10		/* frame_idx > 1? */
	bt	41f
	mov	#4,r0
	fmov.s	fr6,@(r0,r9)	/* b->smooth_log = cur_log */
41:
	mov	#4,r0
	fmov.s	@(r0,r9),fr3	/* old smooth_log */
	mov	#0x50,r0
	fmov.s	@(r0,r8),fr1	/* st->f50 */
	fsub	fr3,fr6		/* d2 = cur_log - smooth_log */
	fmul	fr6,fr1
	fmul	fr6,fr6		/* d2^2 */
	fadd	fr1,fr3
	mov	#4,r0
	fmov.s	fr3,@(r0,r9)	/* b->smooth_log */
	mov	#0x24,r0
	fmov.s	@(r0,r9),fr3	/* b->f24 */
	mov	#0x54,r0
	fmov.s	@(r0,r8),fr1	/* st->f54 */
	fsub	fr3,fr6
	fmul	fr6,fr1
	fadd	fr1,fr3
	mov	#0x24,r0
	fmov.s	fr3,@(r0,r9)	/* b->f24 */
	mov	#0x14,r0
	fmov.s	@(r0,r9),fr1	/* b->f14 */
	mov	#0x30,r0
	fmov.s	@(r0,r8),fr3	/* st->f30 */
	fadd	fr3,fr1
	mov	#0x44,r0
	fmov.s	@(r0,r8),fr3	/* st->f44 */
	fcmp/gt	fr2,fr3		/* st->f44 > b->diff_log? */
	bf	42f
	fldi0	fr1
42:
	mov	#0x14,r0
	fmov.s	fr1,@(r0,r9)	/* b->f14 */
	dt	r14
	bt	9f
	bra	1b
	add	#0x40,r9
9:
	lds.l	@r15+,fpscr
	fmov.s	@r15+,fr15
	fmov.s	@r15+,fr14
	fmov.s	@r15+,fr13
	fmov.s	@r15+,fr12
	mov.l	@r15+,r14
	mov.l	@r15+,r13
	mov.l	@r15+,r12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8
	.align	2
8:
	.long	0x3a83126f, 0x439683d7, 0x444a2248, 0x43d31bfb, 0x449999a2, 0xc53b8000, 0x47c35000
81:	.long	0x807fffff
82:	.long	0x3f000000

/* void aec_k_noise_tail(const struct noise_tail_args *a) */
	FUNC	aec_k_noise_tail
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	mov.l	r12,@-r15
	fmov.s	fr12,@-r15
	fmov.s	fr13,@-r15
	fmov.s	fr14,@-r15
	fmov.s	fr15,@-r15
	sts.l	fpscr,@-r15
	mov.l	@(0x1c,r4),r11	/* n_bins */
	cmp/pl	r11
	bf	9f
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov.l	@(0x04,r4),r5	/* st_c (NULL -> skip add) */
	mov.l	@(0x08,r4),r6	/* out_log */
	mov.l	@(0x0c,r4),r7	/* st_4 */
	mov.l	@(0x10,r4),r8	/* st_8 */
	mov.l	@(0x14,r4),r9	/* st_10 */
	mov.l	@(0x18,r4),r10	/* in_14 */
	mov.l	@r4,r4		/* st_0 */
	mova	8f,r0
	fmov.s	@r0+,fr15	/* 0x3ad9b4b5 */
	fmov.s	@r0+,fr13	/* 0x3eaf7778 */
	fmov.s	@r0+,fr12	/* 0x3f26eae5 */
	fmov.s	@r0+,fr11	/* 0x3f804e5d */
	fmov.s	@r0+,fr10	/* 175.0f (0x432f0000) */
	mov.l	@r0,r12		/* 0x407fffff */
	fldi0	fr14
	mov	#23,r0
	tst	r5,r5
	bt	2f
	.align	2
1:
	fmov.s	@r4,fr1
	fmov.s	@r5+,fr2
	fadd	fr2,fr1
	fcmp/gt	fr1,fr14
	bf	11f
	fmov	fr14,fr1
11:
	fmov.s	fr1,@r4
	add	#4,r4
	fadd	fr10,fr1
	tst	r6,r6
	bt	111f
	fmov.s	fr1,@r6
	add	#4,r6
111:
	fmul	fr15,fr1
	ftrc	fr1,fpul
	sts	fpul,r1
	fcmp/gt	fr1,fr14
	bf.s	12f
	exts.w	r1,r2
	add	#-1,r2
	exts.w	r2,r2
12:
	lds	r2,fpul
	add	#0x7f,r2
	float	fpul,fr7
	shld	r0,r2
	fsub	fr7,fr1
	fmov	fr1,fr8
	fmul	fr13,fr8
	fadd	fr12,fr8
	fmul	fr1,fr8
	fadd	fr11,fr8
	flds	fr8,fpul
	sts	fpul,r1
	and	r12,r1
	or	r2,r1
	lds	r1,fpul
	fsts	fpul,fr8
	fmov.s	fr8,@r7
	add	#4,r7
	fmul	fr8,fr8
	fmov.s	fr8,@r8
	add	#4,r8
	mov.l	@r10+,r1
	mov.l	r1,@r9
	dt	r11
	bf.s	1b
	add	#4,r9
	bra	9f
	nop
	.align	2
2:
	fmov.s	@r4,fr1
	fcmp/gt	fr1,fr14
	bf	21f
	fmov	fr14,fr1
21:
	fmov.s	fr1,@r4
	add	#4,r4
	fadd	fr10,fr1
	tst	r6,r6
	bt	211f
	fmov.s	fr1,@r6
	add	#4,r6
211:
	fmul	fr15,fr1
	ftrc	fr1,fpul
	sts	fpul,r1
	fcmp/gt	fr1,fr14
	bf.s	22f
	exts.w	r1,r2
	add	#-1,r2
	exts.w	r2,r2
22:
	lds	r2,fpul
	add	#0x7f,r2
	float	fpul,fr7
	shld	r0,r2
	fsub	fr7,fr1
	fmov	fr1,fr8
	fmul	fr13,fr8
	fadd	fr12,fr8
	fmul	fr1,fr8
	fadd	fr11,fr8
	flds	fr8,fpul
	sts	fpul,r1
	and	r12,r1
	or	r2,r1
	lds	r1,fpul
	fsts	fpul,fr8
	fmov.s	fr8,@r7
	add	#4,r7
	fmul	fr8,fr8
	fmov.s	fr8,@r8
	add	#4,r8
	mov.l	@r10+,r1
	mov.l	r1,@r9
	dt	r11
	bf.s	2b
	add	#4,r9
9:
	lds.l	@r15+,fpscr
	fmov.s	@r15+,fr15
	fmov.s	@r15+,fr14
	fmov.s	@r15+,fr13
	fmov.s	@r15+,fr12
	mov.l	@r15+,r12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8
	.align	2
8:
	.long	0x3ad9b4b5, 0x3eaf7778, 0x3f26eae5, 0x3f804e5d, 0x432f0000, 0x407fffff

/* void aec_k_noise_ramp_tail(const struct noise_ramp_tail_args *a) */
	FUNC	aec_k_noise_ramp_tail
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	mov.l	r12,@-r15
	fmov.s	fr12,@-r15
	fmov.s	fr13,@-r15
	fmov.s	fr14,@-r15
	fmov.s	fr15,@-r15
	sts.l	fpscr,@-r15
	mov.l	@(0x18,r4),r3	/* start */
	mov.l	@(0x1c,r4),r11	/* end */
	sub	r3,r11		/* count = end - start */
	cmp/pl	r11
	bt	0f
	bra	9f
	nop
0:
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	shll2	r3		/* start * 4 */
	mov.l	@(0x00,r4),r5	/* st_0 */
	add	r3,r5
	mov.l	@(0x04,r4),r6	/* out_log (may be NULL) */
	tst	r6,r6
	bt	1f
	add	r3,r6
1:
	mov.l	@(0x08,r4),r7	/* st_4 */
	add	r3,r7
	mov.l	@(0x0c,r4),r8	/* st_8 */
	add	r3,r8
	mov.l	@(0x10,r4),r9	/* st_10 */
	add	r3,r9
	mov.l	@(0x14,r4),r10	/* in_14 */
	add	r3,r10
	mov.l	@(0x20,r4),r1	/* flag */
	mov	r4,r0
	add	#0x24,r0
	fmov.s	@r0+,fr5	/* f1 */
	fmov.s	@r0+,fr6	/* f2 */
	fmov.s	@r0+,fr7	/* f3 */
	fmov.s	@r0+,fr8	/* f4 */
	fmov.s	@r0+,fr9	/* f5 */
	fmov.s	@r0,fr10	/* step */
	mova	8f,r0
	fmov.s	@r0+,fr11	/* 0x3ad9b4b5 */
	fmov.s	@r0+,fr12	/* 0x3eaf7778 */
	fmov.s	@r0+,fr13	/* 0x3f26eae5 */
	fmov.s	@r0+,fr14	/* 0x3f804e5d */
	fmov.s	@r0+,fr15	/* 175.0f */
	mov.l	@r0+,r12	/* 0x407fffff */
	mov	r11,r2
	tst	r1,r1
	bf.s	2f
	fldi0	fr4
	add	#-1,r2
	fmov.s	@r0,fr4		/* 0.5f */
2:
	lds	r2,fpul
	float	fpul,fr1
	fmul	fr10,fr1
	fadd	fr1,fr4		/* t = flag ? count*step : (count-1)*step + 0.5f */
	mov	#23,r0
	.align	2
1:
	fldi1	fr1
	fcmp/gt	fr4,fr1
	bt.s	2f
	fmov	fr4,fr2
	fmov	fr1,fr2
2:
	fsub	fr2,fr1
	fmul	fr5,fr2
	fmul	fr6,fr1
	fmov.s	@r10+,fr3	/* a = in_14[i] */
	fmov.s	@r5,fr0		/* b = st_0[i] */
	fadd	fr1,fr2
	fcmp/gt	fr3,fr0
	bf.s	3f
	fsub	fr10,fr4
	fneg	fr2
3:
	fmov.s	fr3,@r9		/* st_10[i] = in_14[i] */
	add	#4,r9
	fcmp/gt	fr0,fr7
	bf	4f
	fcmp/gt	fr2,fr8
	bf.s	4f
	fmov	fr8,fr1
	fsub	fr2,fr1
	fmul	fr9,fr1
	fadd	fr1,fr2
4:
	fadd	fr2,fr0
	fldi0	fr3
	fcmp/gt	fr0,fr3
	bf	5f
	fmov	fr3,fr0
5:
	fmov.s	fr0,@r5		/* st_0[i] */
	add	#4,r5
	fadd	fr15,fr0	/* o = st_0[i] + 175.0f */
	tst	r6,r6
	bt	6f
	fmov.s	fr0,@r6
	add	#4,r6
6:
	fmul	fr11,fr0
	ftrc	fr0,fpul
	sts	fpul,r1
	fcmp/gt	fr0,fr3
	bf.s	7f
	exts.w	r1,r2
	add	#-1,r2
	exts.w	r2,r2
7:
	lds	r2,fpul
	add	#0x7f,r2
	float	fpul,fr1
	shld	r0,r2
	fsub	fr1,fr0
	fmov	fr0,fr2
	fmul	fr12,fr2
	fadd	fr13,fr2
	fmul	fr0,fr2
	fadd	fr14,fr2
	flds	fr2,fpul
	sts	fpul,r1
	and	r12,r1
	or	r2,r1
	lds	r1,fpul
	fsts	fpul,fr2
	fmov.s	fr2,@r7		/* st_4[i] = e */
	add	#4,r7
	fmul	fr2,fr2
	fmov.s	fr2,@r8	/* st_8[i] = e * e */
	dt	r11
	bf.s	1b
	add	#4,r8
9:
	lds.l	@r15+,fpscr
	fmov.s	@r15+,fr15
	fmov.s	@r15+,fr14
	fmov.s	@r15+,fr13
	fmov.s	@r15+,fr12
	mov.l	@r15+,r12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8
	.align	2
8:
	.long	0x3ad9b4b5, 0x3eaf7778, 0x3f26eae5, 0x3f804e5d, 0x432f0000, 0x407fffff, 0x3f000000

/* void aec_k_scale_inplace(float *dst, int n, float scale) */
	FUNC	aec_k_scale_inplace
	sts.l	fpscr,@-r15
	cmp/pl	r5
	bf	9f
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov	r5,r1
	shlr	r1
	tst	r1,r1
	bt	2f
	mov	#4,r0
	.align	2
1:
	fmov.s	@r4,fr0
	fmov.s	@(r0,r4),fr1
	fmul	fr5,fr0
	fmul	fr5,fr1
	fmov.s	fr0,@r4
	fmov.s	fr1,@(r0,r4)
	dt	r1
	bf.s	1b
	add	#8,r4
2:
	mov	#1,r1
	tst	r1,r5
	bt	9f
	fmov.s	@r4,fr0
	fmul	fr5,fr0
	fmov.s	fr0,@r4
9:
	rts
	lds.l	@r15+,fpscr

/* void aec_k_scale_copy(float *dst, const float *src, int n, float scale) */
	FUNC	aec_k_scale_copy
	sts.l	fpscr,@-r15
	cmp/pl	r6
	bf	9f
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov	r6,r1
	shlr	r1
	tst	r1,r1
	bt	2f
	mov	#4,r0
	.align	2
1:
	fmov.s	@r5+,fr0
	fmov.s	@r5+,fr1
	fmul	fr5,fr0
	fmul	fr5,fr1
	fmov.s	fr0,@r4
	fmov.s	fr1,@(r0,r4)
	dt	r1
	bf.s	1b
	add	#8,r4
2:
	mov	#1,r1
	tst	r1,r6
	bt	9f
	fmov.s	@r5+,fr0
	fmul	fr5,fr0
	fmov.s	fr0,@r4
9:
	rts
	lds.l	@r15+,fpscr

/* void aec_k_aec_echo_smooth_vad(const float *echo_spec, float *echo_mag, const float *erle,
 *                                const float *mic_mag, const float *mic_nf, int n,
 *                                float u, float d, float *sums) */
	FUNC	aec_k_aec_echo_smooth_vad
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	sts.l	fpscr,@-r15
	/* 4 saved regs = 16 bytes; caller stack args at +16: mic_nf, +20: n, +24: sums */
	mov.l	@(16,r15),r8	/* mic_nf */
	mov.l	@(20,r15),r2	/* n */
	mov.l	@(24,r15),r9	/* sums */
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	fldi0	fr8		/* sum0 */
	fldi0	fr9		/* sum1 */
	cmp/pl	r2
	bf	9f
	mova	8f,r0
	fmov.s	@r0+,fr0	/* +eps */
	fmov.s	@r0+,fr7	/* -eps */
	fmov.s	@r0,fr10	/* 0.7f */
	tst	r9,r9
	bt	20f
	mov	#0,r10		/* even/odd toggle */
	.align	2
1:
	fmov.s	@r4+,fr2
	fmov.s	@r4+,fr3
	fabs	fr2
	fabs	fr3
	fmov.s	@r5,fr1
	fadd	fr3,fr2
	fsub	fr1,fr2
	fcmp/gt	fr0,fr2
	bt	2f
	fcmp/gt	fr2,fr7
	bf	4f
	bra	3f
	fmul	fr4,fr2
2:
	fmul	fr5,fr2
3:
	fadd	fr2,fr1
	fmov.s	fr1,@r5
4:
	mov	#1,r0
	tst	r0,r10
	bf	6f
	fmov.s	@r6,fr2		/* erle[i] */
	fcmp/gt	fr2,fr10	/* 0.7f > erle[i]? */
	bt	5f
	fmov.s	@r7,fr1		/* mic_mag[i] */
5:
	fadd	fr1,fr8
	fmov.s	@r8,fr3		/* mic_nf[i] */
	fadd	fr3,fr9
	add	#8,r6
	add	#8,r7
	add	#8,r8
6:
	add	#1,r10
	add	#4,r5
	dt	r2
	bf	1b
	fmov.s	fr8,@r9
	add	#4,r9
	bra	9f
	fmov.s	fr9,@r9
	.align	2
20:
	fmov.s	@r4+,fr2
	fmov.s	@r4+,fr3
	fabs	fr2
	fabs	fr3
	fmov.s	@r5,fr1
	fadd	fr3,fr2
	fsub	fr1,fr2
	fcmp/gt	fr0,fr2
	bt	21f
	fcmp/gt	fr2,fr7
	bf	23f
	bra	22f
	fmul	fr4,fr2
21:
	fmul	fr5,fr2
22:
	fadd	fr2,fr1
	fmov.s	fr1,@r5
23:
	dt	r2
	bf.s	20b
	add	#4,r5
9:
	lds.l	@r15+,fpscr
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8
	.align	2
8:	.long	0x26901d7d, 0xa6901d7d, 0x3f333333

/* void aec_k_aec_err_smooth_nf(const struct aec_err_smooth_args *a)
 * Fuses err_spec = mic - echo_spec (DC zeroed + tail copy), smooth(err->err_mag),
 * smooth(mic->mic_mag), and optional mic_nf update into one pass. */
	FUNC	aec_k_aec_err_smooth_nf
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	mov.l	r12,@-r15
	mov.l	r13,@-r15
	mov.l	r14,@-r15
	fmov.s	fr12,@-r15
	fmov.s	fr13,@-r15
	fmov.s	fr14,@-r15
	fmov.s	fr15,@-r15
	sts.l	fpscr,@-r15
	mov.l	@(0x18,r4),r11	/* n_bins */
	mov.l	@(0x1c,r4),r12	/* total_bins */
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov.l	@(0x00,r4),r5	/* mic */
	mov.l	@(0x04,r4),r6	/* echo_spec */
	mov.l	@(0x08,r4),r7	/* err_spec */
	mov.l	@(0x0c,r4),r8	/* err_mag */
	mov.l	@(0x10,r4),r9	/* mic_mag */
	mov.l	@(0x14,r4),r10	/* mic_nf */
	mov.l	@(0x20,r4),r13	/* frame_cnt */
	mov	r4,r0
	add	#0x24,r0
	fmov.s	@r0+,fr8	/* u_err */
	fmov.s	@r0+,fr9	/* d_err */
	fmov.s	@r0+,fr10	/* u_mic */
	fmov.s	@r0+,fr11	/* d_mic */
	fmov.s	@r0+,fr12	/* nf_up */
	fmov.s	@r0,fr13	/* nf_dn */
	mova	8f,r0
	fmov.s	@r0+,fr14	/* +eps */
	fmov.s	@r0,fr15	/* -eps */
	/* r14: -1 if mic_nf==NULL, 0 if frame_cnt<=9, 1 if frame_cnt>9 */
	mov	#-1,r14
	tst	r10,r10
	bt	0f
	mov	#9,r0
	cmp/gt	r0,r13
	movt	r14
0:
	mov	r12,r13
	sub	r11,r13		/* tail_bins = total_bins - n_bins */
	cmp/pl	r11
	bt	1f
	bra	40f
	nop
1:
	/* Bin 0: err_spec[0..1] = 0.0f, em = 0.0f */
	fmov.s	@r5+,fr4	/* mic[0] */
	fmov.s	@r5+,fr5	/* mic[1] */
	add	#8,r6
	fldi0	fr6
	fmov.s	fr6,@r7
	add	#4,r7
	fmov.s	fr6,@r7
	add	#4,r7
	bra	20f
	nop
	.align	2
10:
	fmov.s	@r5+,fr4	/* mr */
	fmov.s	@r5+,fr5	/* mi */
	fmov.s	@r6+,fr0	/* xr */
	fmov.s	@r6+,fr1	/* xi */
	fmov	fr4,fr6
	fsub	fr0,fr6		/* er = mr - xr */
	fmov	fr5,fr7
	fsub	fr1,fr7		/* ei = mi - xi */
	fmov.s	fr6,@r7
	add	#4,r7
	fmov.s	fr7,@r7
	add	#4,r7
	fabs	fr6
	fabs	fr7
	fadd	fr7,fr6		/* em = |er| + |ei| */
20:
	fmov.s	@r8,fr2		/* cur_err */
	fsub	fr2,fr6
	fcmp/gt	fr14,fr6
	bt	21f
	fcmp/gt	fr6,fr15
	bf	23f
	bra	22f
	fmul	fr9,fr6
21:
	fmul	fr8,fr6
22:
	fadd	fr6,fr2
	fmov.s	fr2,@r8
23:
	add	#4,r8
	fabs	fr4
	fabs	fr5
	fmov.s	@r9,fr3		/* cur_mic */
	fadd	fr5,fr4		/* mm = |mr| + |mi| */
	fsub	fr3,fr4
	fcmp/gt	fr14,fr4
	bt	24f
	fcmp/gt	fr4,fr15
	bf	26f
	bra	25f
	fmul	fr11,fr4
24:
	fmul	fr10,fr4
25:
	fadd	fr4,fr3
	fmov.s	fr3,@r9
26:
	add	#4,r9
	cmp/pz	r14
	bf	30f
	fcmp/gt	fr2,fr3		/* mic_mag > err_mag? */
	bt.s	27f
	fmov	fr2,fr0
	fmov	fr3,fr0
27:
	fmov.s	@r10,fr1	/* cur_nf */
	fsub	fr1,fr0		/* diff = min - cur_nf */
	cmp/pl	r14		/* frame_cnt > 9? */
	bf	28f
	fldi0	fr6
	fcmp/gt	fr6,fr0		/* diff > 0? */
	bt	29f
28:
	fmul	fr13,fr0	/* diff * nf_dn */
	bra	291f
	fadd	fr0,fr1
29:
	fmul	fr12,fr1	/* cur_nf * nf_up */
291:
	fmov.s	fr1,@r10
	add	#4,r10
30:
	dt	r11
	bf	10b
40:
	/* Copy tail bins [n_bins .. total_bins-1] from mic (r5) to err_spec (r7) */
	cmp/pl	r13
	bf	9f
	mov	r5,r0
	or	r7,r0
	tst	#7,r0
	bf	45f
	fschg
	mov	r13,r1
	shlr	r1
	tst	r1,r1
	bt	43f
	mov	#8,r0
	.align	2
42:
	fmov	@r5+,dr0
	fmov	@r5+,dr2
	fmov	dr0,@r7
	fmov	dr2,@(r0,r7)
	dt	r1
	bf.s	42b
	add	#16,r7
43:
	mov	#1,r0
	tst	r0,r13
	bt	44f
	fmov	@r5+,dr0
	fmov	dr0,@r7
44:
	bra	9f
	fschg
	.align	2
45:
	mov.l	@r5+,r0
	mov.l	@r5+,r1
	mov.l	r0,@r7
	mov.l	r1,@(4,r7)
	dt	r13
	bf.s	45b
	add	#8,r7
9:
	lds.l	@r15+,fpscr
	fmov.s	@r15+,fr15
	fmov.s	@r15+,fr14
	fmov.s	@r15+,fr13
	fmov.s	@r15+,fr12
	mov.l	@r15+,r14
	mov.l	@r15+,r13
	mov.l	@r15+,r12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8
	.align	2
8:	.long	0x26901d7d, 0xa6901d7d

/* void aec_k_aec_sh_err_smooth(const float *mic, const float *sh_echo, float *sh_err,
 *                              float *sh_err_mag, const int *sh_bins, int sh_n, float u, float d) */
	FUNC	aec_k_aec_sh_err_smooth
	mov.l	@r15,r2	/* sh_bins */
	mov.l	@(4,r15),r3	/* sh_n */
	sts.l	fpscr,@-r15
	cmp/pl	r3
	bf	9f
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mova	8f,r0
	fmov.s	@r0+,fr6	/* +eps */
	fmov.s	@r0,fr7		/* -eps */
	.align	2
1:
	mov.l	@r2+,r1		/* b */
	shll2	r1
	shll	r1		/* b * 8 */
	add	r4,r1		/* &mic[2*b] */
	fmov.s	@r1+,fr0	/* mr */
	fmov.s	@r5+,fr2	/* xr */
	fmov.s	@r1,fr1		/* mi */
	fmov.s	@r5+,fr3	/* xi */
	fsub	fr2,fr0		/* er */
	fsub	fr3,fr1		/* ei */
	fmov.s	fr0,@r6
	add	#4,r6
	fmov.s	fr1,@r6
	add	#4,r6
	fabs	fr0
	fabs	fr1
	fmov.s	@r7,fr2		/* cur */
	fadd	fr1,fr0		/* m = |er| + |ei| */
	fsub	fr2,fr0
	fcmp/gt	fr6,fr0
	bt	2f
	fcmp/gt	fr0,fr7
	bf	4f
	bra	3f
	fmul	fr4,fr0
2:
	fmul	fr5,fr0
3:
	fadd	fr0,fr2
	fmov.s	fr2,@r7
4:
	dt	r3
	bf.s	1b
	add	#4,r7
9:
	rts
	lds.l	@r15+,fpscr
	.align	2
8:	.long	0x26901d7d, 0xa6901d7d

/* void aec_k_aec_post(const struct aec_post_args *a)
 * Fuses aec_echo_est + aec_div_clamp in one pass over ref_mag[0..n_bins-1]. */
	FUNC	aec_k_aec_post
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	mov.l	r12,@-r15
	mov.l	r13,@-r15
	sts.l	fpscr,@-r15
	mov.l	@(0x24,r4),r2	/* n_bins */
	cmp/pl	r2
	bf	9f
	mov	#0x04,r0
	shll16	r0
	lds	r0,fpscr
	mov.l	@(0x00,r4),r5	/* out_4 */
	mov.l	@(0x04,r4),r6	/* echo_spec */
	mov.l	@(0x08,r4),r7	/* erle */
	mov.l	@(0x0c,r4),r8	/* ref_mag */
	mov.l	@(0x10,r4),r9	/* echo_gain */
	mov.l	@(0x14,r4),r10	/* err_spec */
	mov.l	@(0x18,r4),r11	/* mic_spec */
	mov.l	@(0x1c,r4),r12	/* ref_nf */
	mov.l	@(0x20,r4),r13	/* div_cnt */
	mova	8f,r0
	fmov.s	@r0,fr5		/* 1.41f */
	.align	2
1:
	fmov.s	@r8+,fr4	/* rm = ref_mag[i] */
	fmov.s	@r6+,fr0	/* echo.re */
	fmov.s	@r6+,fr1	/* echo.im */
	fabs	fr0
	fabs	fr1
	fmov.s	@r7+,fr2	/* erle[i] */
	fadd	fr1,fr0
	fmov.s	@r5,fr3		/* out_4[i] */
	fmul	fr2,fr0
	fcmp/gt	fr3,fr0
	bf	2f
	fmov	fr0,fr3
2:
	fmov.s	@r9+,fr1	/* echo_gain[i] */
	fmov	fr4,fr0
	fmul	fr1,fr0
	fcmp/gt	fr3,fr0
	bf	3f
	fmov	fr0,fr3
3:
	fmov.s	fr3,@r5
	add	#4,r5
	fmov.s	@r12+,fr1	/* ref_nf[i] */
	fcmp/gt	fr1,fr4		/* ref_mag > ref_nf? */
	bf	6f
	mov	#4,r0
	fmov.s	@r10,fr0
	fmov.s	@(r0,r10),fr1
	fabs	fr0
	fabs	fr1
	fadd	fr1,fr0
	fmov.s	@r11,fr2
	fmov.s	@(r0,r11),fr3
	fabs	fr2
	fabs	fr3
	fadd	fr3,fr2
	fmul	fr5,fr2
	mov.l	@r13,r1
	add	#-1,r1
	cmp/pz	r1
	bt	4f
	mov	#0,r1
4:
	fcmp/gt	fr2,fr0
	bf.s	6f
	mov.l	r1,@r13
	add	#2,r1
	mov.l	r1,@r13
	mov.l	@r11,r0
	mov.l	@(4,r11),r1
	mov.l	r0,@r10
	mov.l	r1,@(4,r10)
6:
	add	#8,r10
	add	#8,r11
	dt	r2
	bf.s	1b
	add	#4,r13
9:
	lds.l	@r15+,fpscr
	mov.l	@r15+,r13
	mov.l	@r15+,r12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8
	.align	2
8:	.long	0x3fb47ae1
