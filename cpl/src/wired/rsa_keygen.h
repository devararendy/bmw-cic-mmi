#ifndef RSA_KEYGEN_H
#define RSA_KEYGEN_H

#include <mbedtls/rsa.h>

/* Generates a 2048-bit RSA keypair (e = 65537) into an initialized ctx using a
 * sieved prime search and Miller-Rabin primality testing, then completes and
 * validates the key with mbedTLS. Returns 0 on success or an mbedTLS error code. */
int cp_rsa_gen_key_2048(mbedtls_rsa_context *ctx,
                        int (*f_rng)(void *, unsigned char *, size_t),
                        void *p_rng);

#endif
