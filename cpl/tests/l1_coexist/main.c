/* CarPlay's screen hook (cpl/src/cic/l1_layer.c) and Android Auto's (aa/src/plugin/l1/l1_layer.c), both the real code,
 * on one fake HmiMain import of lmgrShowDisplayables: each order of use, repeated, with a camera list in between. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
struct l1_link { uintptr_t l_addr; char *l_name; void *l_ld; struct l1_link *l_next; };
typedef int (*show_fn)(int *, int, int);
#define P(s) void s##_init(struct l1_link *, show_fn); int s##_start(void); void s##_end(void); \
    unsigned long s##_shows(void); int s##_state(void); void *s##_hook(void);
P(cp) P(aa)
void cp_aa(int);
static int client_calls, bad;
static int client(int *c, int n, int d) { (void)c; (void)n; (void)d; client_calls++; return 0; }
static void *slot;
static struct { uint32_t name; unsigned char info, other; uint16_t shndx; uint64_t value, size; } sym[2] = {{0}, {.name = 1}};
static struct { uint64_t off, info; int64_t add; } rela[1];
static struct { int64_t tag; uint64_t val; } dyn[8];
static struct l1_link lib = {0, (char *)"/x/srvlayermanager_client.so", 0, 0}, map = {0, (char *)"", dyn, &lib};
static void fresh(int aa_there)
{
    static const char str[] = "\0lmgrShowDisplayables";
    rela[0].off = (uintptr_t)&slot; rela[0].info = (1ull << 32) | 7;
    dyn[0].tag = 5; dyn[0].val = (uintptr_t)str; dyn[1].tag = 6; dyn[1].val = (uintptr_t)sym;
    dyn[2].tag = 23; dyn[2].val = (uintptr_t)rela; dyn[3].tag = 2; dyn[3].val = sizeof rela;
    dyn[4].tag = 20; dyn[4].val = 7; dyn[5].tag = 9; dyn[5].val = sizeof rela[0];
    slot = (void *)client;
    cp_init(&map, client); aa_init(&map, client); cp_aa(aa_there);
}
static void hmi(int cid) { int c[1] = {cid}; int n = client_calls; ((show_fn)slot)(c, 1, 0); if (client_calls != n + 1) { bad++; printf("FAIL list reached the client %d times\n", client_calls - n); } }
#define CK(c) do { if (!(c)) { bad++; printf("FAIL %s:%d %s\n", __func__, __LINE__, #c); } } while (0)
static void use_cp(void)
{
    unsigned long n;
    CK(cp_start() == 0); n = cp_shows(); hmi(256); CK(cp_shows() == n + 1);
    hmi(28); CK(cp_state() == 3); cp_end();
}
static void use_aa(void)
{
    unsigned long n = aa_shows();
    static int started; (void)started;
    hmi(256); CK(aa_shows() == n + 1); hmi(28); CK(aa_state() == 3); aa_end();
}
int main(void)
{
    int i;
    fresh(1); puts("CarPlay/Android screen first, then Android Auto, then in turns");
    use_cp(); CK(slot == (void *)client);
    CK(aa_start() == 0); use_aa();
    for (i = 0; i < 3; i++) { use_cp(); CK(slot == aa_hook()); use_aa(); }
    fresh(1); puts("Android Auto first, then in turns");
    CK(aa_start() == 0); use_aa();
    for (i = 0; i < 3; i++) { use_cp(); CK(slot == aa_hook()); use_aa(); }
    fresh(1); puts("CarPlay twice without Android Auto in between");
    use_cp(); use_cp(); CK(slot == (void *)client);
    fresh(0); puts("Android Auto not installed: the hook stays, as before");
    use_cp(); CK(slot == cp_hook()); use_cp(); CK(slot == cp_hook());
    fresh(0); slot = aa_hook(); puts("not installed, unknown pointer: refused, untouched");
    CK(cp_start() != 0); CK(slot == aa_hook());
    fresh(1); slot = (void *)0x08900000; puts("an unresolved import inside HmiMain: refused, untouched");
    CK(cp_start() != 0); CK(slot == (void *)0x08900000);
    puts(bad ? "FAILED" : "all ok"); return bad != 0;
}
