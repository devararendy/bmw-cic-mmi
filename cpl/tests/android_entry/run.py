"""The menu entry Android Screen on a PC: CPAndroid.cpp with a fake HmiMain, and cpl_hmi.cpp's id shift and routing."""
import re, subprocess, tempfile
from pathlib import Path
P = Path(__file__).resolve().parents[2] / 'src/plugin'
src = (P / 'CPAndroid.cpp').read_text().replace('typedef char descriptor_must_be_20_bytes[sizeof(CicPluginAppInfo) == 20 ? 1 : -1];', '')
xml, cxml, hmi = (P / 'CPAndroid.xml').read_text(), (P / 'CPPlugin.xml').read_text(), (P / 'cpl_hmi.cpp').read_text()
code = r'''
#include <cassert>
#include <cstring>
#include <map>
#include <string>
#include <vector>
''' + src.replace('#include "cpl_android_api.h"', '#include "%s"' % (P / 'cpl_android_api.h')) + r'''
static std::map<std::pair<unsigned, unsigned>, Handler> H;
static std::map<unsigned, std::string> M;
template <class T> bmw::BasicString<T>::BasicString(const T*) {}
template <class T> bmw::BasicString<T>::~BasicString() {}
template <class T> bmw::BasicString<T>::BasicString(const BasicString&) {}
template class bmw::BasicString<char>;
bmw::PluginApp::PluginApp(IDispatcher&, BasicString<char>, const Bundle&, const Bundle&) {}
void bmw::PluginApp::addHandler(unsigned a, const Handler& h) { H[std::make_pair(a, 0u)] = h; }
void bmw::PluginApp::addHandler(unsigned a, unsigned e, const Handler& h) { H[std::make_pair(a, e)] = h; }
void bmw::PluginApp::updateModel(unsigned m, const char* t) { M[m] = t; }
template <class K, class V> void* bmw::Map<K, V>::getAssocAt(const K&, unsigned&) const { return 0; }
unsigned bmw::Variant::type() const { return 0; }
static std::vector<unsigned char> bytes; static size_t at;
static bool u8(const bmw::Parcel*, unsigned char& b) { if (at >= bytes.size()) return false; b = bytes[at++]; return true; }
static unsigned avail(const bmw::Parcel*) { return (unsigned)(bytes.size() - at); }
static std::string log_; static int have_plugin = 1, have_lib = 1, loaded = 0; static unsigned v11;
static void o_open(void*) { log_ += "open "; } static void o_con(void*) { log_ += "connect "; } static void o_dis(void*) { log_ += "disconnect "; }
static void o_keys(const unsigned* v, unsigned valid) { v11 = v[11]; log_ += valid == 7u << 11 ? "keys " : "BAD "; }
static void o_focus(int g, int) { log_ += g ? "focus1 " : "focus0 "; } static void o_vis(int v) { log_ += v == 1 ? "vis1 " : "vis0 "; } static void o_gone(void*) { log_ += "gone "; }
static const cpl_android_ops_t OPS = {CPL_ANDROID_API_VERSION, o_open, o_con, o_dis, o_keys, o_focus, o_vis, o_gone};
static const cpl_android_ops_t* plugin_ops(int load) { if (load && have_lib) loaded = 1; return loaded ? &OPS : 0; }
void* dlopen(const char* p, int) { return !p ? (void*)1 : have_plugin ? (void*)2 : 0; }
void* dlsym(void* h, const char* n) {
    if (h == (void*)2) return !strcmp(n, "cpl_android_ops") ? (void*)&plugin_ops : 0;
    if (!strcmp(n, "_ZNK3bmw6Parcel9readUInt8ERh")) return (void*)&u8;
    if (!strcmp(n, "_ZNK3bmw6Parcel9dataAvailEv")) return (void*)&avail;
    return 0;
}
static int dummy;
static bool fire(void* app, unsigned a, unsigned e, std::vector<unsigned char> b = {}) {
    bytes = b; at = 0; Handler h = H.at(std::make_pair(a, e)); assert(h.object == app); return h.stub(app, *(const bmw::Parcel*)&dummy);
}
static void deleted(void*) { log_ += "deleted "; }
int main() {
    bmw::IDispatcher& d = *(bmw::IDispatcher*)&dummy; const bmw::Bundle& b = *(const bmw::Bundle*)&dummy;
    void* app = cpa_create(d, "CPAndroid", b, b); assert(app && !cpa_create(d, "", b, b));
    have_plugin = 0; fire(app, 120, 1); fire(app, 487, 0); fire(app, 481, 0); assert(log_ == "" && M[482].size());   /* no CarPlay: only a text */
    have_plugin = 1; have_lib = 0; M.clear(); fire(app, 481, 0); assert(log_ == "" && M[482].size());
    have_lib = 1; fire(app, 120, 1); assert(log_ == "" && !loaded);                         /* opening the page loads nothing */
    fire(app, 510, 11, {1}); fire(app, 511, 0, {1, 0, 0, 0, 0, 5}); assert(log_ == "");
    assert(fire(app, 481, 0) && log_ == "open connect "); log_ = "";
    assert(!fire(app, 511, 0, {1, 0, 0, 0, 1, 5}) && v11 == 261); fire(app, 511, 0, {1, 0}); fire(app, 510, 1, {0}); fire(app, 510, 11, {1});
    assert(log_ == "keys focus0 vis1 "); log_ = "";
    fire(app, 487, 0); fire(app, 121, 1); assert(log_ == "disconnect open "); log_ = "";
    static void (*vt[2])(void*) = {0, deleted}; *(void***)app = (void**)vt;
    cpa_destroy(app); assert(log_ == "gone deleted ");
}
'''
ids = lambda s: sorted({int(x) for x in re.findall(r'\b(?:id|target|action|model)="(\d+)"', s)} - {26, 26 + 100})
have, theirs = ids(xml), ids(cxml)
assert not set(have) & set(theirs), 'ids shared with CarPlay\'s page'
assert {i - 100 for i in have} <= set(theirs) | {23, 413}, 'an id that is not CarPlay\'s + 100'
for n in re.search(r'enum \{ ACTION_CONNECT(.*?)EVENT_VISIBLE', src, re.S)[0].split('=')[1:-0 or None]:
    v = re.match(r'\s*(\d+)', n)
    if v and int(v[1]) > 100: assert int(v[1]) in have, v[1]
a, m = hmi.index('EVENT_OPEN_CP = 402'), 'EVENT_MAIN = 406'
assert m in hmi and {502, 506, 482, 540, 541} <= set(have) and '#define CPL_ANDROID_IDS 100' in (P / 'cpl_android_api.h').read_text()
man = (P / 'CPAndroid.manifest').read_text()
assert man.count('/usr/Hmi/data/ro/Plugins/CPA/CPAndroid.') == 2 and 'Plugins/CPL' not in man
with tempfile.TemporaryDirectory() as t:
    f = Path(t) / 'a.cpp'; f.write_text(code)
    subprocess.run(['g++', '-std=c++11', '-w', '-fsanitize=address,undefined', '-fno-sanitize=vptr,alignment', str(f), '-o', t + '/a'], check=True)
    subprocess.run([t + '/a'], check=True)
print('PASS Android Screen entry: ids, no CarPlay, no library, connect, keys, focus, page, destroy')
