"""Exercise the flash loader (as the CarPlay shim): loaded mark at create, late HDD, retry thread posting the start
to the HMI thread, a page action starting it directly, single start, destroy joining the thread."""
import subprocess
import tempfile
from pathlib import Path

src = Path(__file__).resolve().parents[1] / "src"
loader = (src / "plugin/loader.cpp").read_text()
header = (src / "plugin/aap_app.h").read_text()
header = "\n".join(line for line in header.splitlines() if not line.startswith("typedef char delegate_"))
loader = loader.replace('#include "aap_app.h"', '')
# Host: no QNX libc prototypes, no HmiMain ELF at 0x08040000, host pointers are wider.
loader = loader[:loader.index('extern "C" {\nvoid* dlopen')] + loader[loader.index("#define LDR_O_WRONLY"):]
loader = loader.replace("typedef char descriptor_must_be_20_bytes[sizeof(CicPluginAppInfo) == 20 ? 1 : -1];", "")
loader = loader.replace("static int hmi_mapped(unsigned long a, unsigned long n) {",
                        "static int hmi_mapped(unsigned long, unsigned long) { return 0; }\nstatic int hmi_mapped_unused(unsigned long a, unsigned long n) {")
loader = loader.replace("g_pu = capture_pu();", "g_pu = capture_pu(); if (fake_pu) g_pu = &fake_pu;")
code = r"""
#include <cassert>
#include <pthread.h>
#include <unistd.h>
#include "aap_paths.h"
""" + header + r"""
#include <cstring>
#include <string>
#include <map>
#include <pthread.h>
#include <unistd.h>
static int fake_pu, mounted, starts, calls, runs, run_ok = 1, hmi = 1;
static std::map<std::string, std::string> files;
static void (*posted)(void*); static void* posted_arg;
extern "C" {
static void* m_dlopen(const char* path, int) { assert(!strcmp(path, "/mnt/hbdebug/aap/libaahmi.so")); return mounted ? &mounted : 0; }
static int m_open(const char* p, int, ...) { files[p] = ""; return (int)files.size(); }
static int m_close(int) { return 0; }
static std::string last;
static int m_write(int, const void* b, unsigned n) { last.assign((const char*)b, n); return n; }
static int m_access(const char*, int) { return mounted ? 0 : -1; }
static unsigned m_sleep(unsigned) { usleep(2000); return 0; }
static int m_self() { return hmi; }
static int m_create(int* t, const void*, void* (*f)(void*), void* a) { pthread_t th; int r = pthread_create(&th, 0, f, a); *t = 1; static pthread_t keep; keep = th; (void)keep; return r; }
static pthread_t g_last_thread;
}
#define dlopen m_dlopen
#define open m_open
#define close m_close
#define write(f,b,n) (m_write(f,b,n), files.rbegin(), 0)
#define access m_access
#define sleep m_sleep
#define pthread_self m_self
#define pthread_join(t,r) (usleep(20000), 0)
#define pthread_mutex_init(m,a) 0
#define pthread_mutex_lock(m) 0
#define pthread_mutex_unlock(m) 0
#define pthread_create m_create
namespace bmw {
PluginApp::PluginApp(IDispatcher&, BasicString<char>, const Bundle&, const Bundle&) {}
void PluginApp::addHandler(unsigned, const Delegate<bool, const Parcel&, void, void, void>&) {}
template<> BasicString<char>::BasicString(const char*) : data(0) {}
template<> BasicString<char>::~BasicString() {}
Parcel::Parcel(bool) {}
Parcel::~Parcel() {}
}
static void start(bmw::PluginApp*) { ++starts; }
static bool stop(void*) { return true; }
static bool dispatch(unsigned id, void*, const bmw::Parcel&) { ++calls; return id == ACTION_CONNECT; }
static int run(void (*fn)(void*), void* arg, void* pu) { ++runs; assert(pu == &fake_pu); if (!run_ok) return 0; posted = fn; posted_arg = arg; return 1; }
static const AapHmi* entry() { static const AapHmi h = {start, stop, dispatch, run}; return &h; }
extern "C" void* dlsym(void*, const char* name) { assert(!strcmp(name, "aap_hmi_v2")); return (void*)entry; }
""" + loader + r"""
static void native_delete(void*) {}
static void (*fake_vt[2])(void*) = {0, native_delete};
int main() {
    bmw::IDispatcher* d = 0; bmw::Bundle* b = 0;
    /* 1: HDD up at create: started at once, loaded mark, no thread */
    mounted = 1; fake_pu = 1;
    void* app = aap_create(*d, "AAPlugin", *b, *b);
    assert(app && starts == 1 && files.count("/dev/shmem/aap.loaded") && !g_tid_ok);
    *(void**)app = fake_vt; aap_destroy(app); assert(!started);
    /* 2: HDD late: create waits, the thread posts the start, the HMI thread runs it once */
    api = 0; lib = 0; starts = 0; mounted = 0; files.clear();
    app = aap_create(*d, "AAPlugin", *b, *b);
    assert(!starts && files.count("/dev/shmem/aap.loaded") && g_tid_ok);
    mounted = 1;
    for (int i = 0; i < 500 && !posted; ++i) usleep(2000);
    assert(posted && runs == 1 && !starts);
    hmi = 2; posted(posted_arg); assert(!starts);          /* not the HMI thread: refused */
    hmi = 1; posted(posted_arg); assert(starts == 1);
    posted(posted_arg); assert(starts == 1);                /* single start */
    bmw::Parcel p(false);
    assert(action<ACTION_CONNECT>(app, p) && calls == 1);
    *(void**)app = fake_vt; aap_destroy(app);
    /* 3: HDD late and the post refused: a page action starts it */
    api = 0; lib = 0; starts = 0; mounted = 0; posted = 0; runs = 0; run_ok = 0; g_tid_ok = 0;
    app = aap_create(*d, "AAPlugin", *b, *b);
    mounted = 1;
    for (int i = 0; i < 500 && !runs; ++i) usleep(2000);
    usleep(20000);
    assert(runs == 1 && !posted && !starts);
    assert(!action<ACTION_LOGS>(app, p) && starts == 1 && calls == 2);
    *(void**)app = fake_vt; aap_destroy(app);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "loader.exe"
    subprocess.run(["g++", "-std=gnu++11", "-I", src / "common", "-x", "c++", "-", "-o", exe, "-lpthread"],
                   input=code.encode(), check=True)
    subprocess.run([exe], check=True)
print("PASS loader: loaded mark at create, late HDD posted to the HMI thread once, refused post -> page action")
