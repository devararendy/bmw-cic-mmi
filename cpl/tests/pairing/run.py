#!/usr/bin/env python3
"""The first pairing: the two RSA keys (wired/rsa_keygen.c) checked by OpenSSL, their priority, and the page's progress text.
   cpl/tests/pairing/run.py [number of keys, default 12]"""
import re, subprocess, sys, tempfile, time
from pathlib import Path
R = Path(__file__).resolve().parents[3]; C = R / 'cpl/src'; M = R / 'aa/third_party/mbedtls'
T = Path(tempfile.mkdtemp()); N = int(sys.argv[1]) if len(sys.argv) > 1 else 12
def sh(*a): return subprocess.run([str(x) for x in a], check=True, capture_output=True, text=True).stdout
(T / 'k.c').write_text(r'''
#include <stdio.h>
#include <stdlib.h>
#include "wired/rsa_keygen.h"
#include <mbedtls/pk.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ctr_drbg.h>
static int dead(void *c, unsigned char *o, size_t n) { (void)c; (void)o; (void)n; return -1; }
int main(int c, char **v) {
    mbedtls_entropy_context e; mbedtls_ctr_drbg_context d; unsigned char pem[4096]; mbedtls_pk_context k;
    mbedtls_entropy_init(&e); mbedtls_ctr_drbg_init(&d);
    if (mbedtls_ctr_drbg_seed(&d, mbedtls_entropy_func, &e, 0, 0)) return 1;
    for (int i = 0; i < atoi(v[2]); i++) {
        char f[300]; mbedtls_pk_init(&k);
        if (mbedtls_pk_setup(&k, mbedtls_pk_info_from_type(MBEDTLS_PK_RSA)) || cp_rsa_gen_key_2048(mbedtls_pk_rsa(k), mbedtls_ctr_drbg_random, &d) ||
            mbedtls_pk_write_key_pem(&k, pem, sizeof pem)) return 2;
        snprintf(f, sizeof f, "%s/%d.pem", v[1], i); FILE *o = fopen(f, "w"); fputs((char *)pem, o); fclose(o); mbedtls_pk_free(&k);
    }
    mbedtls_pk_init(&k); if (mbedtls_pk_setup(&k, mbedtls_pk_info_from_type(MBEDTLS_PK_RSA))) return 1;
    return cp_rsa_gen_key_2048(mbedtls_pk_rsa(k), dead, 0) == 0 ? 3 : 0;   /* a cancelled generator (adb.c) must end it */
}''')
sh('cc', '-O2', '-w', '-I', C, '-I', M / 'include', '-o', T / 'k', T / 'k.c', C / 'wired/rsa_keygen.c', *sorted((M / 'library').glob('*.c')))
t = time.time(); sh(T / 'k', T, N); t = time.time() - t
mods = set()
for i in range(N):
    o = subprocess.run(['openssl', 'rsa', '-in', str(T / f'{i}.pem'), '-check', '-noout', '-modulus', '-text'], capture_output=True, text=True)
    assert o.returncode == 0 and 'RSA key ok' in o.stdout + o.stderr and '2048 bit' in o.stdout and '65537' in o.stdout, o.stderr
    mods.add(re.search('Modulus=(\\w+)', o.stdout)[1])
assert len(mods) == N
print(f'ok   {N} keys valid for OpenSSL, all different, {t / N * 1000:.0f} ms each here; a cancelled one ends')
for f in ('wired/lockdown.c', 'cic/adb.c'):
    s = (C / f).read_text(); lo, gen = s.index('KEYGEN_PRIO;'), s.rindex('cp_rsa_gen_key_2048(' if 'adb' in f else 'make_rsa(&host')
    assert lo < gen < s.index('orig_policy, &orig_param)' if 'lockdown' in f else 'policy, &was)', gen) and 'KEYGEN_PRIO 8' in s and 'mbedtls_rsa_gen_key(' not in s
print('ok   both keys are made at priority 8, and the priority is given back')

s = (C / 'plugin/cpl_hmi.cpp').read_text()
fn = lambda sig: s[s.index(sig):s.index('\n}\n', s.index(sig)) + 3]
steps = s[s.index('struct start_step {'):s.index('static const start_step* step_of(')]
(T / 'p.cpp').write_text('#include <stdio.h>\n#include <string.h>\n#include "cic/cpl_messages.h"\nstatic long now_; static long mono_ms() { return now_; }\nstatic int g_session_shown;\n'
    + fn('static unsigned int put_int(') + fn('static unsigned int put_str(') + fn('static unsigned int str_eq(') + steps
    + fn('static const start_step* step_of(') + fn('static unsigned step_text(') + fn('static void status_show_step(') + r'''
static void status_show(void*, const char* t) { if (strlen(t) > 120) puts("LONG"); puts(t); }
int main() { struct { long at; const char* t; int shown; } v[] = {
  {0, CPL_MSG_CONNECT_USB}, {2000, CPL_MSG_PAIRING_START}, {5000, CPL_MSG_PAIRING_START}, {95000, CPL_MSG_PAIRING_START},
  {96000, CPL_MSG_PAIRING_TRUST}, {216000, CPL_MSG_PAIRING_TRUST}, {217000, CPL_MSG_STATE_RUNNING}, {218000, CPL_MSG_STATE_RUNNING, 1},
  {219000, CPL_MSG_NO_IPHONE}, {220000, CPL_MSG_AND_ALLOW}};
  for (auto& x : v) { now_ = x.at; g_session_shown = x.shown; status_show_step(0, x.t); }
  for (auto& k : kSteps) { char b[160]; now_ = 0; unsigned n = put_str(b, 0, k.text); b[step_text(b, n, &k, 99999)] = 0; if (strlen(b) > 110) puts("LONG"); } }
''')
sh('c++', '-std=c++11', '-w', '-fsanitize=address,undefined', '-I', C, '-o', T / 'p', T / 'p.cpp')
want = ['Connect iPhone via USB | 10%', 'Pairing iPhone... | 20%', 'Pairing iPhone... | 20% (3 s)', 'Pairing iPhone... | 20% (93 s) | Slow: Disconnect and replug',
        'Tap Trust on iPhone | 40%', 'Tap Trust on iPhone | 40% (120 s)', 'CarPlay running | 90%', 'CarPlay running', 'No iPhone', 'Tap Allow on the phone | 50%']
got = sh(T / 'p').splitlines(); assert got == want, got
print('ok   progress text: percent, seconds of the step, the slow note, nothing once the picture is up')
