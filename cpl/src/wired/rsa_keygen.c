/* RSA-2048 key generation for the wired pairing record (e = 65537).
 *
 * mbedtls_rsa_gen_key draws a fresh random candidate for every try and, since mbed TLS 3.6.7, first runs a
 * constant-time GCD of it with the product of the primes below 1000: on the SH4 that GCD is most of the time a key
 * takes. Here each prime is searched for the classic way instead: a random odd 1024-bit start X, the window
 * X, X + 2, ..., X + 2 (WIN - 1) sieved by every odd prime below SIEVE_LIMIT, and the survivors tested in order with
 * Miller-Rabin until one passes. The key is then put together and checked by mbed TLS itself (mbedtls_rsa_complete,
 * mbedtls_rsa_check_privkey), with the conditions mbedtls_rsa_gen_key applies (FIPS 186-4 B.3.1 / B.3.3):
 *   - P and Q are 1024 bits with their top 32 bits >= 0xb504f334 (ceil(2^32 / sqrt 2)), so N has 2048 bits;
 *   - gcd(e, (P - 1)(Q - 1)) = 1: 65537 is prime, and the sieve drops every candidate with P = 1 mod 65537;
 *   - |P - Q| > 2^924, P > Q, D = e^-1 mod lcm(P - 1, Q - 1) longer than 1024 bits.
 * Miller-Rabin: base 2, then 5 random bases in [2, P - 2] (6 rounds, as mbedtls_mpi_gen_prime does for 1024 bits;
 * FIPS 186-4 table C.2 asks for 5 for an error below 2^-100).
 *
 * The sieve only skips candidates: a wrong residue could cost time, never let a composite through.
 *
 * What it gives up next to mbed TLS 3.6.7: the sieve's run time depends on the candidates (not constant time), and a
 * search upwards from a random start picks primes that follow long gaps slightly more often than others. Only the
 * mbed TLS public API is used, and nothing depends on the size of mbedtls_mpi_uint (the same seed gives the same key
 * with 32-bit and 64-bit limbs). No static state: it is reentrant. */
#include "rsa_keygen.h"

#include <stdint.h>
#include <string.h>

#include <mbedtls/bignum.h>
#include <mbedtls/platform_util.h>

#define PRIME_BYTES 128        /* 1024-bit primes */
#define E_PUBLIC 65537
#define TOP_MIN 0xb504f334u    /* the top 32 bits of a prime: P * Q needs 2048 bits */
#define TOP_MAX 0xffffff00u    /* and of the window's start: X + 2 (WIN - 1) stays below 2^1024 */
#define MR_RANDOM_ROUNDS 5

#define WIN 4096               /* odd candidates sieved at once: 11.5 primes in one on average */
/* The window is sieved by the odd primes below this (at most 2^20, for mod_large). Each doubling leaves about 5 %
 * fewer candidates for Miller-Rabin and doubles the sieve's work; on the SH4 2^19 came out best (a window's sieve
 * costs less than one exponentiation and leaves 8.4 % of it), also with exponentiations 3 times as fast. */
#define SIEVE_LIMIT (1u << 19)
#define SEG 8192               /* odd numbers in one segment of the sieve that lists those primes */
#define N_BASE 180             /* room for the odd primes below sqrt(2^20) = 1024: 171 */

#if SIEVE_LIMIT > (1u << 20) || SIEVE_LIMIT < 2 * SEG
#error "SIEVE_LIMIT out of range"
#endif

struct sieve {
    uint32_t comp[WIN / 32];   /* bit k: X + 2k has a factor below SIEVE_LIMIT, or is 1 mod 65537 */
    uint32_t words[32];        /* X in 32-bit digits, most significant first */
    uint16_t base[N_BASE];     /* the odd primes below sqrt(SIEVE_LIMIT) */
    uint8_t seg[SEG / 8];      /* bit i: lo + 2i is composite */
};

/* Working numbers, kept across candidates so that their limbs are allocated once. */
struct work {
    mbedtls_mpi X, P, W, R, A, Y, T, RR;
    unsigned char buf[PRIME_BYTES];
};

/* The high half of a * b (dmulu.l on the SH4). A macro: gcc 3.3 at -Os does not inline a function for it. */
#define MULHI(a, b) ((uint32_t)(((uint64_t)(a) * (b)) >> 32))

/* X mod p, with no division in the loop: c = 2^32 mod p folds each 32-bit digit of X in, and a Barrett step with
 * m = floor((2^32 - 1) / p) reduces a 32-bit u (its quotient is at most 1 short, so one subtraction finishes it).
 * For p < 2^16: r * c <= (p - 1)^2, and after a carry out of r * c + digit, the rest plus c stays below 2^32. */
static uint32_t mod_small(const uint32_t *words, uint32_t p)
{
    const uint32_t *end = words + 32;
    uint32_t m = 0xffffffffu / p, c = 0xffffffffu - m * p + 1, r = 0;
    while (words < end) {
        uint32_t t = r * c, u = t + *words++;
        if (u < t)
            u += c;
        r = u - MULHI(u, m) * p;
        if (r >= p)
            r -= p;
    }
    return r;
}

/* The same for 2^16 <= p < 2^20: r * c + digit = hi * 2^32 + lo has hi <= 2^8, so lo + hi * c is below 2^33,
 * and folded once more (a carry: the rest plus c) it is below 2^32. */
static uint32_t mod_large(const uint32_t *words, uint32_t p)
{
    const uint32_t *end = words + 32;
    uint32_t m = 0xffffffffu / p, c = 0xffffffffu - m * p + 1, r = 0;
    while (words < end) {
        uint32_t x = *words++, lo = r * c + x, hi = MULHI(r, c) + (lo < x), u = lo + hi * c;
        if (u < lo)
            u += c;
        r = u - MULHI(u, m) * p;
        if (r >= p)
            r -= p;
    }
    return r;
}

/* Marks the k < WIN with 2k = t (mod p), 0 <= t < p. */
static void mark(uint32_t *comp, uint32_t p, uint32_t t)
{
    uint32_t k = (t & 1) ? (t + p) >> 1 : t >> 1;
    for (; k < WIN; k += p)
        comp[k >> 5] |= 1u << (k & 31);
}

/* X mod p is r: marks the candidates p divides (X + 2k = 0). */
static void mark_prime(struct sieve *s, uint32_t p)
{
    uint32_t r = p < 0x10000 ? mod_small(s->words, p) : mod_large(s->words, p);
    mark(s->comp, p, r ? p - r : 0);
}

/* Fills s->comp for the window that starts at buf (big endian, odd). The odd primes below SIEVE_LIMIT are listed
 * by a segmented sieve of Eratosthenes as they are needed, so no table of them is kept. */
static void sieve_window(struct sieve *s, const unsigned char *buf)
{
    uint32_t lo, n_base = 0, i, r;
    memset(s->comp, 0, sizeof(s->comp));
    for (i = 0; i < 32; i++)
        s->words[i] = (uint32_t)buf[4 * i] << 24 | (uint32_t)buf[4 * i + 1] << 16 | (uint32_t)buf[4 * i + 2] << 8 |
                      buf[4 * i + 3];

    /* 65537 must not divide P - 1: drop X + 2k = 1 (mod 65537). */
    r = mod_large(s->words, E_PUBLIC);
    mark(s->comp, E_PUBLIC, r <= 1 ? 1 - r : E_PUBLIC + 1 - r);

    for (lo = 3; lo < SIEVE_LIMIT; lo += 2 * SEG) {
        uint32_t hi = lo + 2 * SEG, n = SEG, j;
        if (hi > SIEVE_LIMIT) {
            n = (SIEVE_LIMIT - lo) / 2;
            hi = lo + 2 * n;
        }
        memset(s->seg, 0, sizeof(s->seg));
        if (lo == 3) {
            /* The first segment sieves itself; its primes below sqrt(SIEVE_LIMIT) sieve the others. */
            for (i = 0; (3 + 2 * i) * (3 + 2 * i) < hi; i++)
                if (!(s->seg[i >> 3] & (1 << (i & 7))))
                    for (j = ((3 + 2 * i) * (3 + 2 * i) - 3) / 2; j < n; j += 3 + 2 * i)
                        s->seg[j >> 3] |= (uint8_t)(1 << (j & 7));
            for (i = 0; (3 + 2 * i) * (3 + 2 * i) < SIEVE_LIMIT; i++)
                if (!(s->seg[i >> 3] & (1 << (i & 7))) && n_base < N_BASE)
                    s->base[n_base++] = (uint16_t)(3 + 2 * i);
        } else {
            for (i = 0; i < n_base && (uint32_t)s->base[i] * s->base[i] < hi; i++) {
                uint32_t q = s->base[i], first = (lo + q - 1) / q * q;
                if (!(first & 1))
                    first += q;
                for (j = (first - lo) / 2; j < n; j += q)
                    s->seg[j >> 3] |= (uint8_t)(1 << (j & 7));
            }
        }
        for (i = 0; i < n; i++)
            if (!(s->seg[i >> 3] & (1 << (i & 7))))
                mark_prime(s, lo + 2 * i);
    }
}

/* Miller-Rabin on the odd P: base 2, then MR_RANDOM_ROUNDS random bases. 0 if P is probably prime,
 * MBEDTLS_ERR_MPI_NOT_ACCEPTABLE if it is composite, another error if one came up. RR is R^2 mod P for
 * mbedtls_mpi_exp_mod, worked out by the first round and kept for the others. */
static int miller_rabin(struct work *w, int (*f_rng)(void *, unsigned char *, size_t), void *p_rng)
{
    int ret, round;
    size_t s, j;
    MBEDTLS_MPI_CHK(mbedtls_mpi_sub_int(&w->W, &w->P, 1));
    s = mbedtls_mpi_lsb(&w->W);
    MBEDTLS_MPI_CHK(mbedtls_mpi_copy(&w->R, &w->W));
    MBEDTLS_MPI_CHK(mbedtls_mpi_shift_r(&w->R, s));
    for (round = 0; round <= MR_RANDOM_ROUNDS; round++) {
        if (round == 0) {
            MBEDTLS_MPI_CHK(mbedtls_mpi_lset(&w->A, 2));
        } else {
            /* Uniform in [2, P - 2]: P has 1024 bits, so 128 random bytes are in range more than 70 % of the time. */
            int tries = 0;
            do {
                if (++tries > 30) {
                    ret = MBEDTLS_ERR_MPI_NOT_ACCEPTABLE;
                    goto cleanup;
                }
                MBEDTLS_MPI_CHK(f_rng(p_rng, w->buf, PRIME_BYTES));
                MBEDTLS_MPI_CHK(mbedtls_mpi_read_binary(&w->A, w->buf, PRIME_BYTES));
            } while (mbedtls_mpi_cmp_mpi(&w->A, &w->W) >= 0 || mbedtls_mpi_cmp_int(&w->A, 1) <= 0);
        }
        MBEDTLS_MPI_CHK(mbedtls_mpi_exp_mod(&w->Y, &w->A, &w->R, &w->P, &w->RR));
        if (mbedtls_mpi_cmp_int(&w->Y, 1) == 0 || mbedtls_mpi_cmp_mpi(&w->Y, &w->W) == 0)
            continue;
        for (j = 1; j < s; j++) {
            MBEDTLS_MPI_CHK(mbedtls_mpi_mul_mpi(&w->T, &w->Y, &w->Y));
            MBEDTLS_MPI_CHK(mbedtls_mpi_mod_mpi(&w->Y, &w->T, &w->P));
            if (mbedtls_mpi_cmp_mpi(&w->Y, &w->W) == 0 || mbedtls_mpi_cmp_int(&w->Y, 1) == 0)
                break;
        }
        if (j >= s || mbedtls_mpi_cmp_mpi(&w->Y, &w->W) != 0) {
            ret = MBEDTLS_ERR_MPI_NOT_ACCEPTABLE;
            goto cleanup;
        }
    }
    ret = 0;
cleanup:
    return ret;
}

/* A 1024-bit prime into w->P, top 32 bits >= TOP_MIN, P != 1 (mod 65537). */
static int gen_prime(struct work *w, struct sieve *s, int (*f_rng)(void *, unsigned char *, size_t), void *p_rng)
{
    int ret;
    uint32_t k, top;
    for (;;) {
        MBEDTLS_MPI_CHK(f_rng(p_rng, w->buf + 4, PRIME_BYTES - 4));
        do {
            MBEDTLS_MPI_CHK(f_rng(p_rng, w->buf, 4));
            top = (uint32_t)w->buf[0] << 24 | (uint32_t)w->buf[1] << 16 | (uint32_t)w->buf[2] << 8 | w->buf[3];
        } while (top < TOP_MIN || top > TOP_MAX);
        w->buf[PRIME_BYTES - 1] |= 1;
        sieve_window(s, w->buf);
        MBEDTLS_MPI_CHK(mbedtls_mpi_read_binary(&w->X, w->buf, PRIME_BYTES));
        for (k = 0; k < WIN; k++) {
            if (s->comp[k >> 5] & (1u << (k & 31)))
                continue;
            MBEDTLS_MPI_CHK(mbedtls_mpi_add_int(&w->P, &w->X, (mbedtls_mpi_sint)(2 * k)));
            /* R^2 mod P belongs to the candidate: emptied so that the first exponentiation works it out. */
            mbedtls_mpi_free(&w->RR);
            ret = miller_rabin(w, f_rng, p_rng);
            if (ret != MBEDTLS_ERR_MPI_NOT_ACCEPTABLE)
                goto cleanup; /* a prime, or an error */
        }
        /* No prime among WIN odd numbers (about 1 window in 10^5): a new start. */
    }
cleanup:
    return ret;
}

int cp_rsa_gen_key_2048(mbedtls_rsa_context *ctx, int (*f_rng)(void *, unsigned char *, size_t), void *p_rng)
{
    int ret, padding, md_alg;
    struct sieve s;
    struct work w;
    mbedtls_mpi Q, E, D;

    if (ctx == NULL || f_rng == NULL || mbedtls_rsa_get_len(ctx) != 0)
        return MBEDTLS_ERR_RSA_BAD_INPUT_DATA;
    padding = mbedtls_rsa_get_padding_mode(ctx);
    md_alg = mbedtls_rsa_get_md_alg(ctx);
    mbedtls_mpi_init(&w.X);
    mbedtls_mpi_init(&w.P);
    mbedtls_mpi_init(&w.W);
    mbedtls_mpi_init(&w.R);
    mbedtls_mpi_init(&w.A);
    mbedtls_mpi_init(&w.Y);
    mbedtls_mpi_init(&w.T);
    mbedtls_mpi_init(&w.RR);
    mbedtls_mpi_init(&Q);
    mbedtls_mpi_init(&E);
    mbedtls_mpi_init(&D);

    MBEDTLS_MPI_CHK(mbedtls_mpi_lset(&E, E_PUBLIC));
    for (;;) {
        MBEDTLS_MPI_CHK(gen_prime(&w, &s, f_rng, p_rng));
        MBEDTLS_MPI_CHK(mbedtls_mpi_copy(&Q, &w.P));
        /* |P - Q| > 2^(1024 - 100) (FIPS 186-4 B.3.3 step 5.4); short only with probability 2^-99. */
        do {
            MBEDTLS_MPI_CHK(gen_prime(&w, &s, f_rng, p_rng));
            MBEDTLS_MPI_CHK(mbedtls_mpi_sub_mpi(&w.T, &w.P, &Q));
        } while (mbedtls_mpi_bitlen(&w.T) <= 1024 - 99);
        if (mbedtls_mpi_cmp_mpi(&w.P, &Q) < 0)
            mbedtls_mpi_swap(&w.P, &Q);

        MBEDTLS_MPI_CHK(mbedtls_rsa_import(ctx, NULL, &w.P, &Q, NULL, &E));
        MBEDTLS_MPI_CHK(mbedtls_rsa_complete(ctx));
        MBEDTLS_MPI_CHK(mbedtls_rsa_export(ctx, NULL, NULL, NULL, &D, NULL));
        /* D > 2^1024 (FIPS 186-4 B.3.1 criterion 3(a)); shorter only with probability about 2^-1000. */
        if (mbedtls_mpi_bitlen(&D) > 1024)
            break;
        mbedtls_rsa_free(ctx);
        mbedtls_rsa_init(ctx);
        MBEDTLS_MPI_CHK(mbedtls_rsa_set_padding(ctx, padding, (mbedtls_md_type_t)md_alg));
    }
    ret = mbedtls_rsa_check_privkey(ctx);

cleanup:
    mbedtls_platform_zeroize(&s, sizeof(s));
    mbedtls_platform_zeroize(w.buf, sizeof(w.buf));
    mbedtls_mpi_free(&w.X);
    mbedtls_mpi_free(&w.P);
    mbedtls_mpi_free(&w.W);
    mbedtls_mpi_free(&w.R);
    mbedtls_mpi_free(&w.A);
    mbedtls_mpi_free(&w.Y);
    mbedtls_mpi_free(&w.T);
    mbedtls_mpi_free(&w.RR);
    mbedtls_mpi_free(&Q);
    mbedtls_mpi_free(&E);
    mbedtls_mpi_free(&D);
    if (ret != 0) {
        mbedtls_rsa_free(ctx);
        if ((-ret & ~0x7f) == 0)
            ret = MBEDTLS_ERR_RSA_KEY_GEN_FAILED + ret;
    }
    return ret;
}
