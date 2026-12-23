"""Host-only GCM self-tests and 16 KiB receive timing. No SH4 performance claims."""
from tempfile import TemporaryDirectory
import subprocess
import os
from pathlib import Path
import build

root = Path(__file__).resolve().parents[1]
m = Path(os.environ.get('MBEDTLS_DIR', root / 'third_party/mbedtls')).resolve()
if not (m / 'library/gcm.c').exists():
    raise SystemExit('Set MBEDTLS_DIR to mbed TLS 3.6.7')
with TemporaryDirectory() as tmp:
 t=Path(tmp)
 patched=build.patched_sources(t,m)['gcm.c']
 (t/'b.c').write_text(r'''
#include <mbedtls/gcm.h>
#include <assert.h>
#include <time.h>
#include <stdio.h>
#include <string.h>
int main(void){
 static unsigned char p[16384],c[16384],d[16384],tag[16],key[16],iv[12],aad[13];
 mbedtls_gcm_context g;
 assert(!mbedtls_gcm_self_test(0));mbedtls_gcm_init(&g);
 assert(!mbedtls_gcm_setkey(&g,MBEDTLS_CIPHER_ID_AES,key,128));
 for(int i=0;i<16384;i++) p[i]=i;
 assert(!mbedtls_gcm_crypt_and_tag(&g,MBEDTLS_GCM_ENCRYPT,sizeof p,iv,12,aad,13,p,c,16,tag));
 clock_t a=clock();
 for(int i=0;i<3000;i++)assert(!mbedtls_gcm_auth_decrypt(&g,sizeof p,iv,12,aad,13,tag,16,c,d));
 printf("%zu bytes context %.2f us per record\n",sizeof g,1e6*(clock()-a)/CLOCKS_PER_SEC/3000);
 assert(!memcmp(p,d,sizeof p));tag[0]^=1;
 assert(mbedtls_gcm_auth_decrypt(&g,sizeof p,iv,12,aad,13,tag,16,c,d)==MBEDTLS_ERR_GCM_AUTH_FAILED);
 mbedtls_gcm_free(&g);
}
''')
 for large in [False, True]:
  (t/'bench.h').write_text('#define MBEDTLS_PLATFORM_C\n#define MBEDTLS_AES_C\n#define MBEDTLS_CIPHER_C\n#define MBEDTLS_SELF_TEST\n#define MBEDTLS_GCM_C\n'+('#define MBEDTLS_GCM_LARGE_TABLE\n' if large else ''))
  subprocess.run(['gcc','-Os','-I.', '-I'+str(m/'include'),'-I'+str(m/'library'),'-DMBEDTLS_CONFIG_FILE=<bench.h>','b.c',*[patched if large and x=='gcm' else m/'library'/(x+'.c') for x in 'cipher cipher_wrap aes gcm platform platform_util constant_time block_cipher'.split()],'-o','b.exe'],cwd=t,check=True)
  print("Patched" if large else "Original", flush=True)
  subprocess.run([t/'b.exe'],check=True)
