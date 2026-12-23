/* CPAndroid: the Multimedia entry "Android Screen" (flash, Plugins/CPA). Only the page, its buttons and its keys: the
 * session runs in libcicplay.so, which CPPlugin.so (Plugins/CPL) loads and binds (cpl_android_api.h). Without CarPlay's
 * plugin, or with one that does not know this entry, the page only says so. Nothing runs and no file is touched at boot.
 * The key, focus and visibility decoding is CPPlugin.cpp's. */
#include "cpl_android_api.h"
namespace bmw {
class IDispatcher; class Bundle; class Parcel;
class Variant { public: unsigned int type() const; };
template <class K, class V> class Map { public: void* getAssocAt(const K&, unsigned int&) const; };
template <class T> class BasicString {
public:
    explicit BasicString(const T*);
    BasicString(const BasicString&);
    ~BasicString();
private:
    T* data;
};
template <class R, class A1, class A2, class A3, class A4> class Delegate { public: void* object; R (*stub)(void*, A1); };
class PluginApp {
public:
    PluginApp(IDispatcher&, BasicString<char>, const Bundle& dependencies, const Bundle& parameters);
    void addHandler(unsigned, const Delegate<bool, const Parcel&, void, void, void>&);
    void addHandler(unsigned, unsigned, const Delegate<bool, const Parcel&, void, void, void>&);
    void updateModel(unsigned, const char*);
private:
    unsigned int reserved[128];   /* deliberately oversized, as in CPPlugin.cpp */
};
}
extern "C" { void* dlopen(const char*, int); void* dlsym(void*, const char*); }

namespace {
enum { ACTION_CONNECT = 481, ACTION_DISCONNECT = 487, MODEL_STATUS = 482, PAGE_MAIN = 120, PAGE_MAIN_FIRST = 121,
       SCREEN = 510, KEYS = 511, EVENT_VISIBLE = 11, PARAM_VISIBLE = 23 };
typedef bmw::Delegate<bool, const bmw::Parcel&, void, void, void> Handler;
typedef bmw::Map<unsigned, bmw::Variant> KeyMap;
typedef bmw::Delegate<bool, const KeyMap&, void, void, void> KeyHandler;
typedef bool (*ParcelReadU8)(const bmw::Parcel*, unsigned char&);
typedef unsigned (*ParcelAvail)(const bmw::Parcel*);
static ParcelReadU8 g_u8 = 0;
static ParcelAvail g_avail = 0;
static const cpl_android_ops_t* g_ops = 0;

/* CPPlugin.so is in HmiMain already, opened under this path (its manifest's <file>): dlopen only gives its handle. */
static const cpl_android_ops_t* ops(int load) {
    if (g_ops) return g_ops;
    void* h = dlopen("/usr/Hmi/data/ro/Plugins/CPL/CPPlugin.so", 2 /* RTLD_NOW */);
    cpl_android_ops_fn get = h ? (cpl_android_ops_fn)dlsym(h, "cpl_android_ops") : 0;
    const cpl_android_ops_t* o = get ? get(load) : 0;
    if (o && o->version == CPL_ANDROID_API_VERSION) g_ops = o;
    return g_ops;
}
static bool onConnect(void* app, const bmw::Parcel&) {
    if (ops(1)) { g_ops->page_open(app); g_ops->connect(app); }
    else static_cast<bmw::PluginApp*>(app)->updateModel(MODEL_STATUS, "Update Apple CarPlay from the USB stick");
    return true;
}
static bool onDisconnect(void* app, const bmw::Parcel&) { if (ops(0)) g_ops->disconnect(app); return true; }
static void page_open(void* app) { if (ops(0)) g_ops->page_open(app); }

/* ---------------- keys, focus, visibility: as CPPlugin.cpp ---------------- */
/* The value's container (its first word at +4) and type, or 0. */
static const unsigned* map_value(const KeyMap& map, unsigned key, unsigned* type) {
    if (reinterpret_cast<const unsigned*>(&map)[1] == 0) return 0;
    unsigned hash = 0;
    const unsigned char* node = static_cast<const unsigned char*>(map.getAssocAt(key, hash));
    if (!node) return 0;
    const bmw::Variant* value = reinterpret_cast<const bmw::Variant*>(node + 12);
    const unsigned* container = *reinterpret_cast<const unsigned* const*>(value);
    if (container) *type = value->type();
    return container;
}
static int map_bool(const KeyMap& map, unsigned key) {
    unsigned type = 0; const unsigned* c = map_value(map, key, &type);
    return c && type == 19 ? reinterpret_cast<const unsigned char*>(c)[4] != 0 : -1;
}
static bool onKeys(void*, const KeyMap& map) {
    unsigned values[16], valid = 0;
    for (unsigned i = 0; i < 16; ++i) {
        unsigned type = 0; const unsigned* c = map_value(map, i, &type);
        values[i] = 0;
        if (!c || (type != 16 && type != 19)) continue;
        values[i] = type == 19 ? reinterpret_cast<const unsigned char*>(c)[4] : c[1];
        if ((i == 11 && type == 16) || ((i == 4 || i == 12 || i == 13) && type == 19)) valid |= 1u << i;
    }
    if (g_ops) g_ops->on_keys(values, valid);
    return false;
}
static bool onFocus(void*, const KeyMap& map) { int v = map_bool(map, 4); if (g_ops) g_ops->on_focus(v, v >= 0); return false; }
static bool onVisible(void*, const KeyMap& map) { if (g_ops) g_ops->on_visible(map_bool(map, PARAM_VISIBLE)); return false; }
static bool onPage(void* app, const KeyMap&) { page_open(app); return false; }

static int parcel_bool(const bmw::Parcel& p) {
    unsigned char b = 0;
    return g_u8 && g_avail && g_avail(&p) == 1 && g_u8(&p, b) ? b != 0 : -1;
}
static bool onKeysParcel(void*, const bmw::Parcel& p) {
    unsigned values[16], i;
    for (i = 0; i < 16; ++i) values[i] = 0;
    unsigned char b[6];
    if (!g_u8 || !g_avail || g_avail(&p) != 6) return false;
    for (i = 0; i < 6; ++i) if (!g_u8(&p, b[i])) return false;
    values[13] = b[0] != 0; values[12] = b[1] != 0;
    values[11] = ((unsigned)b[2] << 24) | ((unsigned)b[3] << 16) | ((unsigned)b[4] << 8) | b[5];
    if (g_ops) g_ops->on_keys(values, 7u << 11);
    return false;
}
static bool onFocusParcel(void*, const bmw::Parcel& p) { if (g_ops) g_ops->on_focus(parcel_bool(p), 0); return false; }
static bool onVisibleParcel(void*, const bmw::Parcel& p) { if (g_ops) g_ops->on_visible(parcel_bool(p)); return false; }
static bool onPageParcel(void* app, const bmw::Parcel&) { page_open(app); return false; }

static void key_handlers(bmw::PluginApp* app) {
    typedef void (*AddMap)(bmw::PluginApp*, unsigned, const KeyHandler&);
    typedef void (*AddMapSub)(bmw::PluginApp*, unsigned, unsigned, const KeyHandler&);
    void* self = dlopen(0, 2);
    if (self) {
        g_u8 = (ParcelReadU8)dlsym(self, "_ZNK3bmw6Parcel9readUInt8ERh");
        g_avail = (ParcelAvail)dlsym(self, "_ZNK3bmw6Parcel9dataAvailEv");
    }
    AddMap add = self ? (AddMap)dlsym(self, "_ZN3bmw9PluginApp17addHandlerWithMapEjRKNS_8DelegateIbRKNS_3MapIjNS_7VariantEEEvvvEE") : 0;
    AddMapSub sub = self ? (AddMapSub)dlsym(self, "_ZN3bmw9PluginApp17addHandlerWithMapEjjRKNS_8DelegateIbRKNS_3MapIjNS_7VariantEEEvvvEE") : 0;
    if (add && sub) {
        KeyHandler keys = {app, &onKeys}, focus = {app, &onFocus}, vis = {app, &onVisible}, page = {app, &onPage};
        add(app, KEYS, keys); sub(app, SCREEN, 1, focus); sub(app, SCREEN, EVENT_VISIBLE, vis);
        sub(app, PAGE_MAIN, 1, page); sub(app, PAGE_MAIN_FIRST, 1, page);
        return;
    }
    Handler h; h.object = app;
    h.stub = &onKeysParcel; app->addHandler(KEYS, h);
    h.stub = &onFocusParcel; app->addHandler(SCREEN, 1, h);
    h.stub = &onVisibleParcel; app->addHandler(SCREEN, EVENT_VISIBLE, h);
    h.stub = &onPageParcel; app->addHandler(PAGE_MAIN, 1, h); app->addHandler(PAGE_MAIN_FIRST, 1, h);
}
} /* anonymous namespace */

extern "C" void* cpa_create(bmw::IDispatcher& dispatcher, const char* name, const bmw::Bundle& dependencies, const bmw::Bundle& parameters) {
    if (!name || !*name) return 0;
    bmw::PluginApp* app = new bmw::PluginApp(dispatcher, bmw::BasicString<char>(name), dependencies, parameters);
    if (!app) return 0;
    Handler h; h.object = app;
    h.stub = &onConnect; app->addHandler(ACTION_CONNECT, h);
    h.stub = &onDisconnect; app->addHandler(ACTION_DISCONNECT, h);
    key_handlers(app);
    return app;
}
extern "C" void cpa_destroy(void* app) {
    if (!app) return;
    if (g_ops) g_ops->gone(app);
    g_ops = 0;
    typedef void (*DeletingDestructor)(void*);
    (*reinterpret_cast<DeletingDestructor**>(app))[1](app);   /* native deleting destructor, as CPPlugin.cpp */
}
extern "C" {
struct CicPluginAppInfo {
    unsigned int opaque[3];
    void* (*create)(bmw::IDispatcher&, const char*, const bmw::Bundle&, const bmw::Bundle&);
    void (*destroy)(void*);
};
typedef char descriptor_must_be_20_bytes[sizeof(CicPluginAppInfo) == 20 ? 1 : -1];
CicPluginAppInfo pluginAppInfo = {{0, 0, 0}, &cpa_create, &cpa_destroy};
}
