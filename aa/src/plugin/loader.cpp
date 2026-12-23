// AAPlugin.so: thin NOR shim. HmiMain finds and creates it at boot whatever the HDD's spin-up; the code is
// libaahmi.so on the HDD. As the CarPlay port's CPPlugin shim: what does not need the HDD happens at create
// (the installer's "loaded" mark, the HMI ProcUnit), and should the HDD not be mounted yet a thread retries
// each second and posts the start to the HMI thread through libaahmi's run(). An action of the page on the HMI
// thread starts it directly too.
#include "aap_app.h"
#include "aap_paths.h"
extern "C" {
void* dlopen(const char*, int);
void* dlsym(void*, const char*);
int open(const char*, int, ...);
int close(int);
int write(int, const void*, unsigned);
int access(const char*, int);
unsigned sleep(unsigned);
int pthread_create(int*, const void*, void* (*)(void*), void*);
int pthread_join(int, void**);
int pthread_mutex_init(void*, const void*);
int pthread_mutex_lock(void*);
int pthread_mutex_unlock(void*);
int pthread_self();
}
#define LDR_O_WRONLY 1
#define LDR_O_CREAT 0x100
#define LDR_O_TRUNC 0x200
#define LDR_RETRY_S 600          /* the HDD is long there by then; an action of the page still starts it */

static const AapHmi* api;
static void* lib;
static bmw::PluginApp* started;
static bmw::PluginApp* g_app;
static void* g_pu;               /* HMI ProcUnit, captured at create on the HMI thread */
static int g_hmi_tid, g_tid, g_tid_ok;
static volatile int g_quit, g_posted;
static unsigned long g_mtx[16];  /* pthread_mutex_t, oversized */
static int g_mtx_init = 0;

static void put(const char* path, const char* text) {
    int f = open(path, LDR_O_WRONLY | LDR_O_CREAT | LDR_O_TRUNC, 0644);
    if (f < 0) return;
    unsigned n = 0; while (text[n]) ++n;
    write(f, text, n); close(f);
}
static void lock() { if (g_mtx_init) pthread_mutex_lock(g_mtx); }
static void unlock() { if (g_mtx_init) pthread_mutex_unlock(g_mtx); }

/* Is [a, a + n) inside one of HmiMain's PT_LOAD segments (ELF header at its link address 0x08040000)? An older,
 * smaller build has nothing mapped at a later build's address: reading there would end HmiMain. */
static int hmi_mapped(unsigned long a, unsigned long n) {
    const unsigned char* eh = (const unsigned char*)0x08040000UL;
    if (eh[0] != 0x7f || eh[1] != 'E' || eh[2] != 'L' || eh[3] != 'F') return 0;
    unsigned long phoff = *(const unsigned long*)(eh + 28);
    unsigned phentsize = *(const unsigned short*)(eh + 42), phnum = *(const unsigned short*)(eh + 44);
    if (phoff + (unsigned long)phnum * phentsize > 4096 || phentsize < 32) return 0;
    for (unsigned i = 0; i < phnum; ++i) {
        const unsigned long* ph = (const unsigned long*)(eh + phoff + i * phentsize);
        if (ph[0] == 1 /* PT_LOAD */ && a >= ph[2] && a + n <= ph[2] + ph[5]) return 1;
    }
    return 0;
}
/* The current ProcUnit function of every supported build (iba_profiles.h 0x08d5c528 rows), checked by its code.
 * libaahmi verifies the build's fingerprints and the executor before it uses the ProcUnit. */
static void* capture_pu() {
    static const unsigned char kPuSig[32] = {
        0x86,0x2f,0xc6,0x2f,0xe6,0x2f,0x22,0x4f,0x12,0xc7,0x12,0xdc,0x0c,0x3c,0x12,0xd1,
        0x03,0x01,0xf3,0x6e,0x08,0x20,0x09,0x8d,0x00,0xe8,0x03,0x64,0x0f,0xd0,0xce,0x05};
    static const unsigned long kPuAddrs[] = {
        0x08d5c528UL, 0x08d5b544UL, 0x08d5c930UL, 0x08d330f8UL, 0x08d5b568UL, 0x08c5c818UL, 0x08d67328UL,
        0x08d67decUL, 0x08d5bc28UL, 0x08d68464UL, 0x08d5514cUL, 0x08d61e90UL, 0x08c5c450UL, 0x08c5b7c0UL,
        0x08d331c4UL, 0x08c5c454UL, 0x08c5b7c4UL, 0x08d5be30UL, 0x08aa2d50UL, 0x08a1c9f4UL};
    typedef void* (*CurPu)();
    for (unsigned i = 0; i < sizeof kPuAddrs / sizeof kPuAddrs[0]; ++i) {
        if (!hmi_mapped(kPuAddrs[i], 32)) continue;
        const unsigned char* p = (const unsigned char*)kPuAddrs[i];
        unsigned j = 0;
        while (j < 32 && p[j] == kPuSig[j]) ++j;
        if (j == 32) return ((CurPu)kPuAddrs[i])();
    }
    return 0;
}

/* Any thread: the library and its entry, once. 1 when api is there. */
static int load_api() {
    lock();
    if (!api) {
        if (!lib) lib = dlopen(AAP_DIR "/libaahmi.so", 2 /* RTLD_NOW */);
        if (lib) {
            typedef const AapHmi* (*Entry)();
            Entry entry = (Entry)dlsym(lib, "aap_hmi_v2");
            api = entry ? entry() : 0;
            put(AAP_LOADER, api ? "ok\n" : "libaahmi.so: no aap_hmi_v2 (plugin files of two versions?)\n");
        }
    }
    int ok = api != 0;
    unlock();
    return ok;
}
// HMI thread only: create, a page action, or the job the retry thread posted.
static bool bind_runtime(bmw::PluginApp* app) {
    if (started) return started == app;
    if (g_quit || !load_api()) return false;
    started = app;
    api->start(app);
    return true;
}
static void deferred_start(void* app) {
    g_posted = 0;
    if (!g_quit && app == g_app && pthread_self() == g_hmi_tid) bind_runtime((bmw::PluginApp*)app);
}
/* HDD not there at create: wait for it, then start on the HMI thread through libaahmi's executor post. */
static void* retry_thread(void*) {
    for (unsigned s = 0; s < LDR_RETRY_S && !g_quit && !started; ++s) {
        sleep(1);
        if (g_quit || started || g_posted) continue;
        if (access(AAP_DIR "/libaahmi.so", 0) || !load_api()) continue;
        if (!g_pu) break;                                   /* no ProcUnit: an action of the page starts it */
        g_posted = 1;
        if (!api->run(&deferred_start, g_app, g_pu)) {
            g_posted = 0;
            put(AAP_LOADER, "libaahmi.so loaded, HMI post refused: starts with the first action of the page\n");
            break;
        }
    }
    return 0;
}
template<unsigned Id> static bool action(void* obj, const bmw::Parcel& p) {
    return bind_runtime((bmw::PluginApp*)obj) && api->action(Id, obj, p);
}
template<unsigned Id> static void install(bmw::PluginApp* app) {
    Handler h = {app, &action<Id>};
    app->addHandler(Id, h);
}
static void* aap_create(bmw::IDispatcher& dispatcher, const char* name,
                        const bmw::Bundle& dependencies, const bmw::Bundle& parameters) {
    if (!name || !*name) return 0;
    if (!g_mtx_init) g_mtx_init = pthread_mutex_init(g_mtx, 0) == 0;
    put(AAP_LOADED, AAP_VERSION "\n");   /* RAM: for the installer's connector check, whether the HDD is up or not */
    bmw::PluginApp* app = new bmw::PluginApp(dispatcher, bmw::BasicString<char>(name), dependencies, parameters);
    if (!app) return 0;
    install<ACTION_CONNECT>(app);
    install<ACTION_DISCONNECT>(app);
    install<ACTION_AUDIO>(app);
    install<ACTION_LOGS>(app);
    install<ACTION_AUTO>(app);
    g_app = app; g_quit = 0;
    g_hmi_tid = pthread_self();
    g_pu = capture_pu();
    if (!bind_runtime(app)) {
        put(AAP_LOADER, "waiting for the HDD (libaahmi.so)\n");
        if (!g_tid_ok) g_tid_ok = pthread_create(&g_tid, 0, &retry_thread, 0) == 0;
    }
    return app;
}
static void aap_destroy(void* app) {
    if (!app) return;
    if (started == app) {
        if (!api->stop(app)) return;
        started = 0;
    }
    g_quit = 1;
    if (g_tid_ok) { pthread_join(g_tid, 0); g_tid_ok = 0; }
    g_app = 0;
    typedef void (*DeletingDestructor)(void*);
    DeletingDestructor* nativeVtable = *reinterpret_cast<DeletingDestructor**>(app);
    nativeVtable[1](app);   /* native deleting destructor: framework allocator + cleanup */
}

extern "C" {
struct CicPluginAppInfo {
    unsigned int opaque[3];
    void* (*create)(bmw::IDispatcher&, const char*, const bmw::Bundle&, const bmw::Bundle&);
    void (*destroy)(void*);
};
typedef char descriptor_must_be_20_bytes[sizeof(CicPluginAppInfo) == 20 ? 1 : -1];
CicPluginAppInfo pluginAppInfo = {{0, 0, 0}, &aap_create, &aap_destroy};
}
