"""Host correctness test for the exact patched GCM source. Requires gcc and cryptography."""
import os
import subprocess
import tempfile
from pathlib import Path

from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from build import ROOT, SRC, patched_sources

TEST = r'''
#include <stdio.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
#include <string.h>
#include <assert.h>
#include "mbedtls/aes.h"
#include "mbedtls/gcm.h"

static unsigned char in[65540], out[65540], plain[65536], tag[16], iv[12], key[16], aad[13];
static void take(unsigned char *p, size_t n) { assert(fread(p,1,n,stdin) == n); }

int main(void) {
    unsigned n, off;
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    assert(mbedtls_aes_self_test(0) == 0);
    assert(mbedtls_gcm_self_test(0) == 0);
    while (scanf("%u %u:", &n, &off) == 2) {
        mbedtls_gcm_context ctx;
        unsigned char *src = in + off, *dst = out + (3-off);
        assert(n <= sizeof plain && off < 4);
        take(key,16); take(iv,12); take(aad,13); take(plain,n); take(src,n); take(tag,16);
        mbedtls_gcm_init(&ctx);
        assert(!mbedtls_gcm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, key, 128));
        assert(!mbedtls_gcm_auth_decrypt(&ctx,n,iv,12,aad,13,tag,16,src,dst));
        assert(!memcmp(dst,plain,n));
        tag[0] ^= 1;
        assert(mbedtls_gcm_auth_decrypt(&ctx,n,iv,12,aad,13,tag,16,src,dst)
               == MBEDTLS_ERR_GCM_AUTH_FAILED);
        for (unsigned i=0; i<n; ++i) assert(!dst[i]);
        tag[0] ^= 1;
        assert(!mbedtls_gcm_auth_decrypt(&ctx,n,iv,12,aad,13,tag,16,src,src));
        assert(!memcmp(src,plain,n));
        mbedtls_gcm_free(&ctx);
        putchar('.');
    }
    return 0;
}
'''

with tempfile.TemporaryDirectory() as tmp:
    b = Path(tmp)
    m = Path(os.environ.get('MBEDTLS_DIR', ROOT/'third_party/mbedtls'))
    lib = m/'library'
    patched = patched_sources(b, m)
    exe = b/'check.exe'
    src = b/'check.c'
    src.write_text(TEST)
    subprocess.run(['gcc', '-std=c99', '-O3', '-fomit-frame-pointer', '-fno-strict-aliasing',
                    '-DMBEDTLS_CONFIG_FILE=<cicaa_config.h>', '-I', SRC/'libcicaa',
                    '-I', m/'include', '-I', lib, src, patched['gcm.c'],
                    *[lib/(name+'.c') for name in ('aes','block_cipher','platform_util','constant_time')],
                    '-o',exe],check=True)
    records = []
    for n in [*range(65), 255, 512, 4096, 16383, 16384, 32768, 65536]:
        for off in range(4):
            key, iv, aad, plain = map(os.urandom, (16,12,13,n))
            records.append(f'{n} {off}:'.encode()+key+iv+aad+plain+AESGCM(key).encrypt(iv,plain,aad))
    result = subprocess.run([exe], input=b''.join(records), stdout=subprocess.PIPE, check=True)
    assert result.stdout == b'.'*len(records)
    print('PASS AES and GCM self-tests,',len(records),'independent vectors, in-place and bad tags')
