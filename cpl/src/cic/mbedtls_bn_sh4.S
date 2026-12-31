/*
 * mbed TLS 3.6's bignum core for the BMW CIC's SH7785 (SH-4 ISA, -m4 -ml, PIC): mbedtls_bn_sh4.h has the contracts.
 * 32-bit limbs, little endian. Leaf code (montmul calls its own row loop by bsr), no relocations, r8-r14 kept.
 *
 * A limb product with its carries: d + s * b + c < 2^64, so
 *     dmulu.l s,b ; sts macl,lo ; sts mach,hi
 *     addc c,lo ; addc zero,hi ; addc d,lo ; addc zero,hi        (hi: the next c)
 * never carries out of hi: each "addc zero,hi" absorbs T and leaves T = 0. With T = 0 at the start of a row, no clrt
 * is needed in it; dt leaves T = 0 while a loop goes on. Chains that a loop's dt would break (the final subtraction,
 * the GCD's borrows) keep their bit in a register: shlr bit (T = bit) ; addc/subc ; movt bit.
 */

	.text

	.macro	FUNC name
	.align	5
	.global	\name
	.type	\name,@function
\name:
	.endm

/* The row loop: d[0..len) += s[0..len) * b + carry.
 * In:  r4 d, r6 s, r7 len (>= 0), r1 b, r0 carry in, r8 = 0.
 * Out: r0 carry out, r4 = d + len, r6 = s + len. Clobbers r2, r3, r5, r7, r9, r10, T, MACH, MACL. Keeps r1, r8, r11-r14.
 * s is read ahead of d's stores by at most one limb, so d == s works. 4 limbs a pass, 10 instructions each. */
	.align	5
row:
	mov	r7,r2
	shlr2	r2		! passes of 4
	mov	#3,r3
	tst	r2,r2		! T = 0 if there is a pass: the chain starts clear
	bt/s	2f
	and	r3,r7		! limbs after them
1:	mov.l	@r6+,r3		! s0
	dmulu.l	r3,r1
	mov.l	@(0,r4),r10	! d0
	mov.l	@r6+,r3		! s1
	sts	macl,r5
	sts	mach,r9
	addc	r0,r5
	addc	r8,r9
	addc	r5,r10
	addc	r8,r9		! carry -> r9
	dmulu.l	r3,r1
	mov.l	r10,@(0,r4)
	mov.l	@(4,r4),r10	! d1
	mov.l	@r6+,r3		! s2
	sts	macl,r5
	sts	mach,r0
	addc	r9,r5
	addc	r8,r0
	addc	r5,r10
	addc	r8,r0		! carry -> r0
	dmulu.l	r3,r1
	mov.l	r10,@(4,r4)
	mov.l	@(8,r4),r10	! d2
	mov.l	@r6+,r3		! s3
	sts	macl,r5
	sts	mach,r9
	addc	r0,r5
	addc	r8,r9
	addc	r5,r10
	addc	r8,r9		! carry -> r9
	dmulu.l	r3,r1
	mov.l	r10,@(8,r4)
	mov.l	@(12,r4),r10	! d3
	sts	macl,r5
	sts	mach,r0
	addc	r9,r5
	addc	r8,r0
	addc	r5,r10
	addc	r8,r0		! carry -> r0
	mov.l	r10,@(12,r4)
	add	#16,r4
	dt	r2
	bf	1b
2:	tst	r7,r7
	bt	4f
	clrt
3:	mov.l	@r6+,r3
	dmulu.l	r3,r1
	mov.l	@r4,r10
	sts	macl,r5
	sts	mach,r9
	addc	r0,r5
	addc	r8,r9
	addc	r5,r10
	addc	r8,r9
	mov.l	r10,@r4
	add	#4,r4
	mov	r9,r0
	dt	r7
	bf	3b
4:	rts
	nop


/* Two rows at once: T[p] += u0 s[j] + u1 s[j-1] + their carries, for r0 positions p, j on.
 * In:  r0 positions (>= 0), r1 u0, r2 u1, r3 &s[j], r4 &T[p], r5 = 0, r7 s[j-1], r8 c0, r10 c1.
 * Out: r8 c0, r10 c1, r7 the last s read, r3 and r4 past the positions. Clobbers r0, r6, r9, r11-r13, T, MACH, MACL.
 * Keeps r1, r2, r5, r14. 17 instructions a position (two products), s[j] loaded once for both. */
	.align	5
row2:
	mov	r0,r12
	shlr	r0		! pairs of positions
	mov	#1,r13
	and	r13,r12
	mov.l	r12,@-r15	! one more after them
	tst	r0,r0		! T = 0 if there is a pair
	bt	2f
1:	mov.l	@r3+,r6		! s[j]
	mov.l	@(0,r4),r12	! T[p]
	dmulu.l	r6,r1
	sts	macl,r13
	sts	mach,r9
	dmulu.l	r7,r2		! u1 s[j-1]
	mov.l	@r3+,r7		! s[j+1], for the second position (r7 read by the dmulu above already)
	addc	r8,r13
	addc	r5,r9
	addc	r12,r13
	addc	r5,r9
	sts	macl,r12
	sts	mach,r11
	addc	r10,r12
	addc	r5,r11
	addc	r13,r12
	addc	r5,r11
	mov.l	r12,@(0,r4)
	dmulu.l	r7,r1
	mov.l	@(4,r4),r12
	sts	macl,r13
	sts	mach,r8
	dmulu.l	r6,r2
	addc	r9,r13
	addc	r5,r8
	addc	r12,r13
	addc	r5,r8
	sts	macl,r12
	sts	mach,r10
	addc	r11,r12
	addc	r5,r10
	addc	r13,r12
	addc	r5,r10
	mov.l	r12,@(4,r4)
	dt	r0
	bf/s	1b
	add	#8,r4
2:	mov.l	@r15+,r12
	tst	r12,r12
	bt	3f
	clrt
	mov.l	@r3+,r6		! s[j]
	dmulu.l	r6,r1
	mov.l	@(0,r4),r12	! T[p]
	sts	macl,r13
	sts	mach,r9
	dmulu.l	r7,r2		! u1 s[j-1]
	addc	r8,r13
	addc	r5,r9
	addc	r12,r13
	addc	r5,r9
	sts	macl,r12
	sts	mach,r11
	addc	r10,r12
	addc	r5,r11
	addc	r13,r12
	addc	r5,r11
	mov.l	r12,@(0,r4)
	add	#4,r4
	mov	r9,r8
	mov	r11,r10
	mov	r6,r7
3:	rts
	nop


/* uint32_t mbedtls_bn_sh4_mla(uint32_t *d, size_t d_len, const uint32_t *s, size_t s_len, uint32_t b)
 * r4 d, r5 d_len, r6 s, r7 s_len, b on the stack. */
	FUNC	mbedtls_bn_sh4_mla
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	sts.l	pr,@-r15
	mov.l	@(16,r15),r1	! b
	cmp/hs	r7,r5		! d_len >= s_len?
	bt	1f
	mov	r5,r7		! no: s_len = d_len, as the C
1:	sub	r7,r5		! limbs of d after s's
	mov.l	r5,@-r15
	mov	#0,r8
	bsr	row
	mov	#0,r0
	mov.l	@r15+,r5
	tst	r5,r5
	bt	3f
2:	mov.l	@r4,r3		! the carry through the rest of d, as far as it goes and on
	clrt
	addc	r0,r3
	movt	r0
	mov.l	r3,@r4
	dt	r5
	bf/s	2b
	add	#4,r4
3:	lds.l	@r15+,pr
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8


/* void mbedtls_bn_sh4_montmul(uint32_t *X, const uint32_t *A, const uint32_t *B, const uint32_t *N, size_t n,
 *                             uint32_t mm, uint32_t *T)
 * r4 X, r5 A, r6 B, r7 N; n, mm, T on the stack.
 *
 * A != B: CIOS, one pass over B and N per limb of A: with a = A[i], u = (T[0] + a B[0]) mm,
 *     T = (T + a B + u N) / 2^32       in T[0..n], T[n] <= 1
 * 18 instructions per limb pair: a B[j] + T[j] + c0 and u N[j] + that + c1, two carry words.
 * A == B: the square into T[0..2n) (the products A[i] A[j], i < j, once each, doubled, plus the squares A[i]^2), then
 * n reduction rows T[i..] += (T[i] mm) N: 3/4 of CIOS's multiplies, both parts two rows a pass (row2).
 * Both give (A B + M N) / R for the one M < R that makes it whole, so the same as the C's CIOS; then the C's ending:
 * X = T - N, and X = T where (carry out of T) xor (borrow of T - N), the select by mask, not by branch. */
#define F_X	0
#define F_A	4		/* A; in the square's reduction: pairs of rows left */
#define F_B	8		/* B; in the square: &A[i] of the cross rows, then the carry above the reduction rows */
#define F_ROWS	12		/* CIOS: rows left; the square: &T[2i+1] of the cross rows, &T[i] of the reduction */
#define F_N	16
#define F_n	52
#define F_mm	56
#define F_T	60
	FUNC	mbedtls_bn_sh4_montmul
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	mov.l	r12,@-r15
	mov.l	r13,@-r15
	mov.l	r14,@-r15
	sts.l	pr,@-r15
	add	#-20,r15
	mov.l	r4,@(F_X,r15)
	mov.l	r5,@(F_A,r15)
	mov.l	r6,@(F_B,r15)
	mov.l	r7,@(F_N,r15)
	mov.l	@(F_n,r15),r0
	cmp/eq	r5,r6
	bt	.Lsqr

	/* ---- A != B: CIOS ---- */
	mov.l	@(F_T,r15),r1	! T[0..n] = 0
	mov	r0,r2
	add	#1,r2
	mov	#0,r3
1:	mov.l	r3,@r1
	dt	r2
	bf/s	1b
	add	#4,r1
	mov.l	r0,@(F_ROWS,r15)
	mov	r5,r14		! &A[i]
	mov	#0,r6		! zero
	/* r1 a, r2 u, r3 &B[j], r4 &N[j], r5 &T[j-1], r7/r8 carries of a B, r9/r10 of u N, r11-r13 temporaries,
	 * r0 pairs left */
.Lrow:
	mov.l	@(F_n,r15),r0
	add	#-1,r0
	shlr	r0		! pairs of limbs after the first
	mov.l	@r14+,r1	! a
	mov.l	@(F_B,r15),r3
	mov.l	@(F_N,r15),r4
	mov.l	@(F_T,r15),r5
	mov.l	@r3+,r11	! B[0]
	dmulu.l	r11,r1
	mov.l	@r4+,r12	! N[0]
	mov.l	@(0,r5),r13	! T[0]
	mov.l	@(F_mm,r15),r2
	sts	macl,r11
	sts	mach,r7
	clrt
	addc	r13,r11
	addc	r6,r7		! r11: T[0] + a B[0] (low), r7: c0
	mul.l	r2,r11
	sts	macl,r2		! u
	dmulu.l	r12,r2
	sts	macl,r12
	sts	mach,r9
	addc	r11,r12		! 0, carry out
	addc	r6,r9		! r9: c1
	tst	r0,r0
	bt	.Lpairs_done
.Lpair:
	mov.l	@r3+,r11	! B[j]
	mov.l	@r4+,r12	! N[j]
	dmulu.l	r11,r1
	mov.l	@(4,r5),r13	! T[j]
	sts	macl,r11
	sts	mach,r8
	dmulu.l	r12,r2
	addc	r7,r11
	addc	r6,r8
	addc	r13,r11
	addc	r6,r8		! r11 = a B[j] + T[j] + c0 (low), r8: c0
	sts	macl,r12
	sts	mach,r10
	addc	r9,r12
	addc	r6,r10
	addc	r11,r12
	addc	r6,r10		! r10: c1
	mov.l	r12,@(0,r5)	! T[j-1]
	mov.l	@r3+,r11	! B[j+1]
	mov.l	@r4+,r12	! N[j+1]
	dmulu.l	r11,r1
	mov.l	@(8,r5),r13	! T[j+1]
	sts	macl,r11
	sts	mach,r7
	dmulu.l	r12,r2
	addc	r8,r11
	addc	r6,r7
	addc	r13,r11
	addc	r6,r7
	sts	macl,r12
	sts	mach,r9
	addc	r10,r12
	addc	r6,r9
	addc	r11,r12
	addc	r6,r9
	mov.l	r12,@(4,r5)	! T[j]
	add	#8,r5
	dt	r0
	bf	.Lpair
.Lpairs_done:
	mov.l	@(F_n,r15),r0
	tst	#1,r0
	bf	.Ltop		! n odd: no limb left
	clrt
	mov.l	@r3+,r11
	mov.l	@r4+,r12
	dmulu.l	r11,r1
	mov.l	@(4,r5),r13
	sts	macl,r11
	sts	mach,r8
	dmulu.l	r12,r2
	addc	r7,r11
	addc	r6,r8
	addc	r13,r11
	addc	r6,r8
	sts	macl,r12
	sts	mach,r10
	addc	r9,r12
	addc	r6,r10
	addc	r11,r12
	addc	r6,r10
	mov.l	r12,@(0,r5)
	add	#4,r5
	mov	r8,r7
	mov	r10,r9
.Ltop:				! T[n-1], T[n] = T[n] + c0 + c1
	mov.l	@(4,r5),r13
	clrt
	addc	r7,r13
	movt	r11
	clrt
	addc	r9,r13
	movt	r12
	add	r12,r11
	mov.l	r13,@(0,r5)
	mov.l	r11,@(4,r5)
	mov.l	@(F_ROWS,r15),r0
	dt	r0
	bf/s	.Lrow
	mov.l	r0,@(F_ROWS,r15)
	mov.l	@(F_T,r15),r5	! the result T[0..n), its carry T[n]
	bra	.Lfinal
	mov	r11,r1

	/* ---- A == B: square, then reduce ---- */
.Lsqr:
	mov.l	@(F_T,r15),r1	! T[0..2n] = 0
	mov	r0,r2
	add	r2,r2
	add	#1,r2
	mov	#0,r3
1:	mov.l	r3,@r1
	dt	r2
	bf/s	1b
	add	#4,r1
	/* T[i+j] += A[i] A[j] for i < j: row i is A[i+1..n) * A[i] into T[2i+1..i+n), its carry to T[i+n] (nothing
	 * there yet). Rows i and i+1 a pass: their first two positions row i's alone, then both (row2), then T[i+n] and
	 * T[i+n+1] new. F_B &A[i], F_ROWS &T[2i+1], r14 the length of row i, n-1-i. */
	mov.l	@(F_T,r15),r4
	add	#4,r4
	mov.l	r4,@(F_ROWS,r15)
	mov	r0,r14
	add	#-1,r14
	mov	#0,r5
.Lcross2:
	mov	#1,r0
	cmp/gt	r0,r14
	bf	.Lcross1
	mov.l	@(F_B,r15),r3
	mov.l	@(F_ROWS,r15),r4
	mov.l	@r3+,r1		! A[i]
	mov.l	@r3+,r2		! A[i+1]
	dmulu.l	r2,r1
	mov.l	@r3+,r7		! A[i+2]
	mov.l	@(0,r4),r12
	sts	macl,r6
	sts	mach,r8
	clrt
	addc	r12,r6
	addc	r5,r8
	mov.l	r6,@(0,r4)
	dmulu.l	r7,r1
	mov.l	@(4,r4),r12
	sts	macl,r6
	sts	mach,r9
	addc	r8,r6
	addc	r5,r9
	addc	r12,r6
	addc	r5,r9
	mov.l	r6,@(4,r4)
	mov	r9,r8
	mov	#0,r10
	add	#8,r4
	mov	r14,r0
	bsr	row2
	add	#-2,r0
	dmulu.l	r7,r2		! A[i+1] A[n-1] + c0 + c1 into T[i+n], T[i+n+1]
	sts	macl,r6
	sts	mach,r9
	clrt
	addc	r8,r6
	addc	r5,r9
	addc	r10,r6
	addc	r5,r9
	mov.l	r6,@r4
	mov.l	r9,@(4,r4)
	mov.l	@(F_B,r15),r3
	add	#8,r3
	mov.l	r3,@(F_B,r15)
	mov.l	@(F_ROWS,r15),r4
	add	#16,r4
	mov.l	r4,@(F_ROWS,r15)
	bra	.Lcross2
	add	#-2,r14
.Lcross1:			! a last row of one product, or none
	tst	r14,r14
	bt	.Ldiag
	mov.l	@(F_B,r15),r3
	mov.l	@(F_ROWS,r15),r4
	mov.l	@r3+,r1
	mov.l	@r3,r2
	dmulu.l	r2,r1
	mov.l	@r4,r12
	sts	macl,r6
	sts	mach,r9
	clrt
	addc	r12,r6
	addc	r5,r9
	mov.l	r6,@r4
	mov.l	r9,@(4,r4)
.Ldiag:				! T = 2 T + the squares A[i]^2 at T[2i], T[2i+1]; r9: the bit shifted up, r10: the carry
	mov.l	@(F_A,r15),r6
	mov.l	@(F_T,r15),r4
	mov.l	@(F_n,r15),r7
	mov	#0,r9
	mov	#0,r10
1:	mov.l	@r6+,r1
	dmulu.l	r1,r1
	mov.l	@(0,r4),r2
	mov.l	@(4,r4),r3
	shlr	r9
	rotcl	r2
	rotcl	r3
	movt	r9
	sts	macl,r1
	sts	mach,r5
	shlr	r10
	addc	r1,r2
	addc	r5,r3
	movt	r10
	mov.l	r2,@(0,r4)
	mov.l	r3,@(4,r4)
	dt	r7
	bf/s	1b
	add	#8,r4
	/* reduction: row i adds (T[i] mm) N to T[i..i+n), the carry to T[i+n]; what that carries goes to T[i+n+1]
	 * with the next row's (kept at F_B). Two rows a pass: u0 from T[i], u1 from T[i+1] once row i has added to
	 * it, then row2 over positions i+2 .. i+n-1, then T[i+n] and T[i+n+1]. r14 mm; F_ROWS &T[i], F_A pairs of
	 * rows left. */
	mov	#0,r0
	mov.l	r0,@(F_B,r15)
	mov.l	@(F_T,r15),r4
	mov.l	r4,@(F_ROWS,r15)
	mov.l	@(F_n,r15),r0
	shlr	r0
	tst	r0,r0
	bt	.Lred_odd
	mov.l	r0,@(F_A,r15)
	mov	#0,r5
	mov.l	@(F_mm,r15),r14
.Lred2:
	mov.l	@(F_ROWS,r15),r4
	mov.l	@(F_N,r15),r3
	mov.l	@r4,r12		! T[i]
	mov	r14,r1
	mul.l	r12,r1
	mov.l	@r3+,r6		! N[0]
	sts	macl,r1		! u0
	dmulu.l	r6,r1
	mov.l	@r3+,r7		! N[1]
	sts	macl,r13
	sts	mach,r8
	clrt
	addc	r12,r13		! 0, carry out
	addc	r5,r8
	dmulu.l	r7,r1
	mov.l	@(4,r4),r12	! T[i+1]
	sts	macl,r13
	sts	mach,r9
	addc	r8,r13
	addc	r5,r9
	addc	r12,r13
	addc	r5,r9		! r13: T[i+1] with row i, r9: c0
	mul.l	r14,r13
	mov	r9,r8
	sts	macl,r2		! u1
	dmulu.l	r6,r2
	mov.l	@(F_n,r15),r0
	add	#8,r4
	sts	macl,r12
	sts	mach,r10
	clrt
	addc	r13,r12		! 0, carry out
	addc	r5,r10		! r10: c1
	bsr	row2
	add	#-2,r0
	mov.l	@r4,r12		! T[i+n] += c0 + the carry kept, then u1 N[n-1] + c1
	mov.l	@(F_B,r15),r13
	shlr	r13
	addc	r8,r12
	movt	r13
	dmulu.l	r7,r2
	sts	macl,r6
	sts	mach,r11
	clrt
	addc	r10,r6
	addc	r5,r11
	addc	r12,r6
	addc	r5,r11
	mov.l	r6,@r4
	mov.l	@(4,r4),r12	! T[i+n+1] += c1 + the carry kept
	shlr	r13
	addc	r11,r12
	movt	r13
	mov.l	r12,@(4,r4)
	mov.l	r13,@(F_B,r15)
	mov.l	@(F_ROWS,r15),r4
	add	#8,r4
	mov.l	r4,@(F_ROWS,r15)
	mov.l	@(F_A,r15),r0
	dt	r0
	bf/s	.Lred2
	mov.l	r0,@(F_A,r15)
.Lred_odd:			! n odd: the last row alone
	mov.l	@(F_n,r15),r0
	tst	#1,r0
	bt	.Lred_done
	mov.l	@(F_ROWS,r15),r11
	mov.l	@r11,r1
	mov.l	@(F_mm,r15),r2
	mul.l	r2,r1
	mov	r11,r4
	mov.l	@(F_N,r15),r6
	mov.l	@(F_n,r15),r7
	sts	macl,r1		! u
	mov	#0,r8
	bsr	row
	mov	#0,r0
	mov.l	@r4,r2		! T[i+n]
	mov.l	@(F_B,r15),r3
	shlr	r3
	addc	r0,r2
	movt	r3
	mov.l	r2,@r4
	mov.l	r3,@(F_B,r15)
.Lred_done:
	mov.l	@(F_n,r15),r0
	mov.l	@(F_T,r15),r5
	shll2	r0
	add	r0,r5		! the result T[n..2n)
	mov.l	@(F_B,r15),r1	! its carry

	/* ---- X = T - N; X = T where carry xor borrow. r5: T's result, r1: its carry ---- */
.Lfinal:
	mov.l	@(F_X,r15),r4
	mov.l	@(F_N,r15),r6
	mov.l	@(F_n,r15),r3
	mov	r5,r2
	mov	#0,r10		! the borrow
1:	mov.l	@r5+,r11
	mov.l	@r6+,r12	! N[j] read before X[j] is written: X may be N
	shlr	r10
	subc	r12,r11
	movt	r10
	mov.l	r11,@r4
	dt	r3
	bf/s	1b
	add	#4,r4
	xor	r10,r1
	neg	r1,r1		! all ones: T is the result
	mov.l	@(F_X,r15),r4
	mov.l	@(F_n,r15),r3
1:	mov.l	@r4,r11
	mov.l	@r2+,r12
	xor	r11,r12
	and	r1,r12
	xor	r12,r11
	mov.l	r11,@r4
	dt	r3
	bf/s	1b
	add	#4,r4
	add	#20,r15
	lds.l	@r15+,pr
	mov.l	@r15+,r14
	mov.l	@r15+,r13
	mov.l	@r15+,r12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8


/* uint32_t mbedtls_bn_sh4_gcd_uv(uint32_t *u, uint32_t *v, size_t n, uint32_t swap, uint32_t m[2])
 * One step of the C's loop, as (U, V) = swap ? (v, u) : (u, v):
 *     d = V - U ; t1 = (U, V odd) ? U : d ; t2 = ((U, V odd) ? d : (U odd, V even) ? V : U) >> 1
 *     u = t1 ; v = t2 ; return t2 < t1 (all ones) or 0
 * m[0] = (U, V odd), m[1] = (U odd, V even) as masks, for mbedtls_bn_sh4_gcd_qr.
 * in one pass over the limbs: t2's limb j-1 takes its top bit from limb j, so u, v and the compare go one limb behind
 * the reads. r4 u, r5 v, r6 limbs left, r7 swap, r8 both odd, r9 U odd V even (masks), r10 d's borrow, r11 the
 * compare's borrow, r12 t1 and r13 t2 (unshifted) of the limb before, r0 = -8: the limb before is at @(r0,u). */
/* the next limb: r1 = t1, r3 = t2 before the shift; r2, r14 clobbered */
	.macro	GCD_LIMB
	mov.l	@r4+,r1
	mov.l	@r5+,r2
	mov	r1,r3
	xor	r2,r3		! U ^ V (= u ^ v)
	mov	r3,r14
	and	r7,r14
	xor	r14,r1		! U
	xor	r14,r2		! V
	shlr	r10
	mov	r2,r14
	subc	r1,r14		! d
	movt	r10
	and	r9,r3
	xor	r1,r3		! (U odd, V even) ? V : U
	xor	r14,r1
	and	r8,r1
	xor	r14,r1		! t1
	xor	r3,r14
	and	r8,r14
	xor	r14,r3		! t2 before the shift
	.endm
	FUNC	mbedtls_bn_sh4_gcd_uv
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	mov.l	r12,@-r15
	mov.l	r13,@-r15
	mov.l	r14,@-r15
	mov.l	@r4,r1
	mov.l	@r5,r2
	mov	r1,r3
	xor	r2,r3
	and	r7,r3
	xor	r3,r1		! U[0]
	xor	r3,r2		! V[0]
	mov	#1,r14
	mov	r1,r8
	and	r2,r8
	and	r14,r8
	neg	r8,r8		! both odd
	not	r2,r9
	and	r1,r9
	and	r14,r9
	neg	r9,r9		! U odd, V even
	mov.l	@(28,r15),r1
	mov.l	r8,@r1
	mov.l	r9,@(4,r1)
	mov	#0,r10
	mov	#0,r11
	mov	#-8,r0
	GCD_LIMB
	mov	r1,r12
	mov	r3,r13
	add	#-1,r6
	tst	r6,r6
	bt	2f
1:	GCD_LIMB
	mov	r3,r2		! t2 of the limb before: its top bit is this limb's low bit
	shlr	r2
	rotcr	r13
	mov	r13,r14		! borrow of t2 - t1 up to the limb before
	shlr	r11
	subc	r12,r14
	movt	r11
	mov.l	r12,@(r0,r4)
	mov.l	r13,@(r0,r5)
	mov	r1,r12
	mov	r3,r13
	dt	r6
	bf	1b
2:	shlr	r13		! the last limb: nothing above it
	mov	r13,r14
	shlr	r11
	subc	r12,r14
	movt	r11
	mov	#-4,r0
	mov.l	r12,@(r0,r4)
	mov.l	r13,@(r0,r5)
	neg	r11,r0
	mov.l	@r15+,r14
	mov.l	@r15+,r13
	mov.l	@r15+,r12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8


/* void mbedtls_bn_sh4_gcd_qr(uint32_t *q, uint32_t *r, const uint32_t *N, size_t n, const uint32_t m[3], uint32_t *t)
 * The inverse's half of the step, after mbedtls_bn_sh4_gcd_uv gave m[0] (both odd), m[1] (u odd, v even) and m[2] = its
 * swap:
 *     d = q - r mod N ; t1 = m0 ? r : d ; t2 = (m0 ? d : m1 ? q : r) / 2 mod N ; (r, q) = m2 ? (t2, t1) : (t1, t2)
 * in three passes (registers): d = q - r into t[0..n) and its borrow; t[0..n) = t1 and t[n..2n) = t2 before the halving,
 * d + N where the borrow was; the halving (+ N if odd, then >> 1 with the carry on top) and the swap into r and q.
 * r4 q, r5 r, r6 N, r7 n; m and t on the stack. */
	FUNC	mbedtls_bn_sh4_gcd_qr
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	r11,@-r15
	mov.l	r12,@-r15
	mov.l	r13,@-r15
	mov.l	r14,@-r15
	mov.l	@(28,r15),r8	! m
	mov.l	@(32,r15),r9	! t
	/* pass 1: t = q - r, r10 = the borrow */
	mov	r4,r1
	mov	r5,r2
	mov	r9,r3
	mov	r7,r11
	mov	#0,r10
1:	mov.l	@r1+,r12
	mov.l	@r2+,r13
	shlr	r10
	subc	r13,r12
	movt	r10
	mov.l	r12,@r3
	dt	r11
	bf/s	1b
	add	#4,r3
	/* pass 2: r0 the offset, r4 q, r5 r, r6 N, r9 t, r3 t + n, r7 left, r10 the borrow as a mask, r11 m0, r12 m1,
	 * r13 the carry of d + N */
	mov	r7,r3
	shll2	r3
	add	r9,r3
	mov.l	@r8,r11
	mov.l	@(4,r8),r12
	mov.l	r7,@-r15
	neg	r10,r10
	mov	#0,r13
	mov	#0,r0
2:	mov.l	@(r0,r4),r1	! q
	mov.l	@(r0,r5),r2	! r
	mov.l	@(r0,r6),r14	! N
	mov.l	@(r0,r9),r8	! q - r
	and	r10,r14
	shlr	r13
	addc	r14,r8		! d
	movt	r13
	mov	r2,r14
	xor	r8,r14
	and	r11,r14
	xor	r8,r14		! t1
	mov.l	r14,@(r0,r9)
	xor	r2,r1
	and	r12,r1
	xor	r2,r1		! m1 ? q : r
	xor	r1,r8
	and	r11,r8
	xor	r8,r1		! t2 before the halving
	mov.l	r1,@(r0,r3)
	dt	r7
	bf/s	2b
	add	#4,r0
	/* pass 3: r9 &t1, r3 &t2, r6 &N (read on), r4 q, r5 r (written at r0, a limb behind), r7 left, r10 the mask of
	 * N to add (t2 odd), r11 the swap, r12 the carry, r13/r14 t1 and t2 (+ N, before the shift) of the limb before */
	mov.l	@r15+,r7
	mov.l	@(28,r15),r8
	mov.l	@(8,r8),r11	! swap
	mov.l	@r9+,r13	! limb 0
	mov.l	@r3+,r14
	mov.l	@r6+,r1
	mov	#1,r10
	and	r14,r10
	neg	r10,r10
	and	r10,r1
	clrt
	addc	r1,r14
	movt	r12
	mov	#0,r0
	add	#-1,r7
	tst	r7,r7
	bt	4f
3:	mov.l	@r9+,r1		! t1
	mov.l	@r3+,r2		! t2
	mov.l	@r6+,r8		! N
	and	r10,r8
	shlr	r12
	addc	r8,r2
	movt	r12
	mov	r2,r8		! the limb before's t2: its top bit is this limb's low bit
	shlr	r8
	rotcr	r14
	mov	r13,r8
	xor	r14,r8
	and	r11,r8
	xor	r8,r13		! r
	xor	r8,r14		! q
	mov.l	r13,@(r0,r5)
	mov.l	r14,@(r0,r4)
	add	#4,r0
	mov	r1,r13
	dt	r7
	bf/s	3b
	mov	r2,r14
4:	shlr	r12		! the last limb: the carry of t2 + N on top
	rotcr	r14
	mov	r13,r8
	xor	r14,r8
	and	r11,r8
	xor	r8,r13
	xor	r8,r14
	mov.l	r13,@(r0,r5)
	mov.l	r14,@(r0,r4)
	mov.l	@r15+,r14
	mov.l	@r15+,r13
	mov.l	@r15+,r12
	mov.l	@r15+,r11
	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8


/* The short loops. Two limbs a pass after the odd one; a carry or borrow is kept in r3 across dt (shlr r3 sets T from
 * it, movt r3 takes it back). X may be A or B. */

/* uint32_t mbedtls_bn_sh4_add(uint32_t *X, const uint32_t *A, const uint32_t *B, size_t n): X = A + B, the carry out
 * uint32_t mbedtls_bn_sh4_sub(uint32_t *X, const uint32_t *A, const uint32_t *B, size_t n): X = A - B, the borrow */
	.macro	ADDSUB name, op
	FUNC	\name
	mov	#0,r3
	shlr	r7
	bf	1f		! n even
	mov.l	@r5+,r0		! the odd limb first
	mov.l	@r6+,r1
	clrt
	\op	r1,r0
	movt	r3
	mov.l	r0,@r4
	add	#4,r4
1:	tst	r7,r7
	bt	3f
2:	mov.l	@r5+,r0
	mov.l	@r6+,r1
	mov.l	@r5+,r2
	shlr	r3
	\op	r1,r0
	mov.l	@r6+,r1
	\op	r1,r2
	movt	r3
	mov.l	r0,@r4
	mov.l	r2,@(4,r4)
	dt	r7
	bf/s	2b
	add	#8,r4
3:	rts
	mov	r3,r0
	.endm
	ADDSUB	mbedtls_bn_sh4_add, addc
	ADDSUB	mbedtls_bn_sh4_sub, subc

/* uint32_t mbedtls_bn_sh4_add_if(uint32_t *X, const uint32_t *A, size_t n, uint32_t mask): X += A & mask, the carry */
	FUNC	mbedtls_bn_sh4_add_if
	mov	#0,r3
	shlr	r6
	bf	1f
	mov.l	@r5+,r1
	mov.l	@r4,r0
	and	r7,r1
	clrt
	addc	r1,r0
	movt	r3
	mov.l	r0,@r4
	add	#4,r4
1:	tst	r6,r6
	bt	3f
2:	mov.l	@r5+,r1
	mov.l	@r4,r0
	and	r7,r1
	shlr	r3
	addc	r1,r0
	mov.l	r0,@r4
	mov.l	@r5+,r1
	mov.l	@(4,r4),r0
	and	r7,r1
	addc	r1,r0
	movt	r3
	mov.l	r0,@(4,r4)
	dt	r6
	bf/s	2b
	add	#8,r4
3:	rts
	mov	r3,r0

/* uint32_t mbedtls_bn_sh4_lt(const uint32_t *A, const uint32_t *B, size_t n): all ones if A < B, else 0 */
	FUNC	mbedtls_bn_sh4_lt
	mov	#0,r3
	shlr	r6
	bf	1f
	mov.l	@r4+,r0
	mov.l	@r5+,r1
	clrt
	subc	r1,r0
	movt	r3
1:	tst	r6,r6
	bt	3f
2:	mov.l	@r4+,r0
	mov.l	@r5+,r1
	mov.l	@r4+,r2
	mov.l	@r5+,r7
	shlr	r3
	subc	r1,r0
	subc	r7,r2
	movt	r3
	dt	r6
	bf	2b
3:	rts
	neg	r3,r0

/* void mbedtls_bn_sh4_cond_assign(uint32_t *X, const uint32_t *A, size_t n, uint32_t mask): X = mask ? A : X, every
 * limb read and written either way */
	FUNC	mbedtls_bn_sh4_cond_assign
	tst	r6,r6
	bt	2f
1:	mov.l	@r5+,r1
	mov.l	@r4,r2
	xor	r2,r1
	and	r7,r1
	xor	r1,r2
	mov.l	r2,@r4
	dt	r6
	bf/s	1b
	add	#4,r4
2:	rts
	nop

/* void mbedtls_bn_sh4_table_lookup(uint32_t *dest, const uint32_t *table, size_t limbs, size_t count, size_t index):
 * dest = the entry index of count entries of limbs each, every entry read, as mbedtls_mpi_core_ct_uint_table_lookup.
 * The mask of entry i: (i ^ index) | -(i ^ index) has its top bit set unless they are equal. */
	FUNC	mbedtls_bn_sh4_table_lookup
	mov.l	r8,@-r15
	mov.l	r9,@-r15
	mov.l	r10,@-r15
	mov.l	@(12,r15),r8	! index
	mov	#0,r9		! i
	tst	r7,r7
	bt	3f
1:	mov	r9,r1
	xor	r8,r1
	neg	r1,r2
	or	r2,r1
	shll	r1
	movt	r1
	add	#-1,r1		! all ones if i == index
	mov	r4,r2
	mov	r6,r3
	tst	r3,r3
	bt	2f
4:	mov.l	@r5+,r0
	mov.l	@r2,r10
	xor	r10,r0
	and	r1,r0
	xor	r0,r10
	mov.l	r10,@r2
	dt	r3
	bf/s	4b
	add	#4,r2
2:	dt	r7
	bf/s	1b
	add	#1,r9
3:	mov.l	@r15+,r10
	mov.l	@r15+,r9
	rts
	mov.l	@r15+,r8
