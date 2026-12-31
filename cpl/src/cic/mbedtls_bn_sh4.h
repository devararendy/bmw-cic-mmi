/* SH-4 assembly for mbed TLS 3.6's bignum core (32-bit limbs): mbedtls_bn_sh4.S. Called by the bignum_core.c of
 * patches/mbedtls-3.6.7-sh4.patch when built with MBEDTLS_SH4_ASM; the results are those of mbed TLS's own C, bit for bit.
 * Leaf code apart from local calls, position independent, no relocations; r8-r14 kept, MACH/MACL clobbered, FPU untouched.
 * Whatever depends on secret values takes the same instructions and addresses for every value (as the C does). */
#ifndef MBEDTLS_BN_SH4_H
#define MBEDTLS_BN_SH4_H

#include <stddef.h>
#include <stdint.h>

/* mbedtls_mpi_core_mla: d[0..d_len) += s[0..s_len) * b, returns the carry out of d. s_len is cut to d_len if longer, as
 * the C does. d and s are the same array or do not overlap. */
uint32_t mbedtls_bn_sh4_mla(uint32_t *d, size_t d_len, const uint32_t *s, size_t s_len, uint32_t b);

/* mbedtls_mpi_core_montmul with B_limbs == AN_limbs = n >= 1: X = A * B / R mod N with the C's final conditional
 * subtraction. A == B (the same pointer) squares. X may be A, B or N; T has 2 n + 1 limbs and overlaps nothing. */
void mbedtls_bn_sh4_montmul(uint32_t *X, const uint32_t *A, const uint32_t *B, const uint32_t *N, size_t n,
                            uint32_t mm, uint32_t *T);

/* One step of mbedtls_mpi_core_gcd_modinv_odd's loop on u and v (n >= 1 limbs each), with the ordering swap left to
 * the next step: on entry (u, v) stand for (v, u) when swap is all ones (0: as they are). Returns the swap of this
 * step, 0 or all ones; m[0], m[1]: the step's conditions (u and v odd; u odd, v even) as masks. */
uint32_t mbedtls_bn_sh4_gcd_uv(uint32_t *u, uint32_t *v, size_t n, uint32_t swap, uint32_t m[2]);

/* The same step on the inverse's q and r (n >= 1 limbs, below N, which is odd), after mbedtls_bn_sh4_gcd_uv: m[0] and
 * m[1] as it gave them, m[2] its swap. t: 2 n limbs of scratch, overlapping nothing. */
void mbedtls_bn_sh4_gcd_qr(uint32_t *q, uint32_t *r, const uint32_t *N, size_t n, const uint32_t m[3], uint32_t *t);

/* mbedtls_mpi_core_add, _sub, _add_if (mask: all ones or 0), _lt_ct (all ones if A < B), _cond_assign (X != A) and
 * _ct_uint_table_lookup. n may be 0. */
uint32_t mbedtls_bn_sh4_add(uint32_t *X, const uint32_t *A, const uint32_t *B, size_t n);
uint32_t mbedtls_bn_sh4_sub(uint32_t *X, const uint32_t *A, const uint32_t *B, size_t n);
uint32_t mbedtls_bn_sh4_add_if(uint32_t *X, const uint32_t *A, size_t n, uint32_t mask);
uint32_t mbedtls_bn_sh4_lt(const uint32_t *A, const uint32_t *B, size_t n);
void mbedtls_bn_sh4_cond_assign(uint32_t *X, const uint32_t *A, size_t n, uint32_t mask);
void mbedtls_bn_sh4_table_lookup(uint32_t *dest, const uint32_t *table, size_t limbs, size_t count, size_t index);

#endif
