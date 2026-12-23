/* AAPlugin: Android Auto for the BMW CIC HIGH (QNX 6.3.2, SH4, HmiMain 9283417A).
 *
 * One page with connection controls, audio and logging indicators and startup progress.
 *
 *  Connect  -> dlopen libcicaa.so (AA protocol over USB, TLS, channels) and start it.
 *           -> patched DM642 DSP image is linked in RAM (dspload on) once per boot.
 *           -> when the first phone video arrives: native HMI video route
 *              (audio C4, video source 8 -> sink 1, StartVideo, geometry, layer 26,
 *              menu layer alpha 0) and the cicaalive process feeds the DSP.
 *           -> our TerminalUI page (210) takes the iDrive: rotary/push/directions go
 *              to the phone. MENU leaves AA (it keeps running); pressing
 *              Connect again brings it back. The AA "exit" icon also leaves.
 *  Disconnect -> ends the AA session on the phone too (ByeByeRequest).
 *  Switch Audio -> BT Audio (default: phone music over Bluetooth, CIC source kept) or
 *              AA Audio (all AA audio over USB -> DSP); takes effect at the next Connect.
 *  Keys     -> in AA Audio mode the steering-wheel and panel skip keys go to the phone
 *              as media next/previous (see key_hook()).
 *  GPS      -> the CIC position (RHMI data model vehicle.location) goes to the phone
 *              while AA runs (see onLocation()).
 *  Logging  -> creates/removes /mnt/hbdebug/aap/logs.on. Nothing is written
 *              anywhere unless it is ON; then logs go to /mnt/hbdebug/aap/logs/.
 *
 * Private HmiMain ABI (fixed addresses) is checked against code signatures before
 * any call; on mismatch nothing is touched. Addresses are written for the E9x build
 * and translated for other known builds (iba_profiles.h). Native HMI services are only used on
 * the HMI ProcUnit thread (marshalled through the HMI executor). */
#include "aap_app.h"
#include <stdio.h>
#include <unistd.h>
#include "aap_paths.h"
#include "l1/aa_l1.h"

/* QNX 6.3 libc (no C++ runtime headers available for this target). */
extern "C" {
int open(const char*, int, ...);
int write(int, const void*, unsigned int);
int close(int);
int read(int, void*, unsigned int);
int unlink(const char*);
int mkdir(const char*, int);
int access(const char*, int);
struct timespec { long tv_sec; long tv_nsec; };
int clock_gettime(int, struct timespec*);
int nanosleep(const struct timespec*, struct timespec*);
int pthread_create(int*, const void*, void* (*)(void*), void*);
int pthread_join(int, void**);
int pthread_self(void);
int pthread_mutex_init(void*, const void*);
int pthread_mutex_lock(void*);
int pthread_mutex_unlock(void*);
void* dlopen(const char*, int);
void* dlsym(void*, const char*);
int spawnl(int, const char*, const char*, ...);
int waitpid(int, int*, int);
int kill(int, int);
int shm_open(const char*, int, ...);
void* mmap(void*, unsigned int, int, int, int, long);
int munmap(void*, unsigned int);
int* __get_errno_ptr(void);
}
#define errno (*__get_errno_ptr())
#define ECHILD 10
#define EINTR 4
#define P_NOWAIT 1
#define WNOHANG 0x0040
#define O_RDONLY 0x0000
#define O_WRONLY 0x0001
#define O_APPEND 0x0008
#define O_CREAT  0x0100
#define O_TRUNC  0x0200

typedef char pointer_must_be_32_bits[sizeof(void*) == 4 ? 1 : -1];
/* ---------------- small helpers (no printf in the plugin) ---------------- */
static unsigned int put_int(char* buf, unsigned int pos, int v) {
    char tmp[12]; unsigned int n = 0;
    unsigned int u = v < 0 ? (unsigned int)(-v) : (unsigned int)v;
    if (v < 0) buf[pos++] = '-';
    do { tmp[n++] = (char)('0' + u % 10); u /= 10; } while (u);
    while (n) buf[pos++] = tmp[--n];
    return pos;
}
static unsigned int put_str(char* buf, unsigned int pos, const char* s) {
    while (*s) buf[pos++] = *s++;
    return pos;
}
static unsigned int str_eq(const char* a, const char* b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
static void copy_str(char* to, const char* from, unsigned cap) {
    unsigned i = 0; for (; from && from[i] && i + 1 < cap; ++i) to[i] = from[i]; to[i] = 0;
}
static long mono_ms() {
    struct timespec t; clock_gettime(2 /* CLOCK_MONOTONIC */, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}
static int file_exists(const char* p) { return access(p, 0) == 0; }

/* ---------------- logging: only while logs.on exists ---------------- */
static volatile int g_logs = 0;
static int alog(const char* s) {
    if (!g_logs) return 1;
    int f = open(AAP_LOGDIR "/plugin.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (f < 0) return 1;
    {   /* time stamp (monotonic, s.ms): leaving AA took ~10 s, which step? */
        unsigned long ms = (unsigned long)mono_ms();
        char p[24]; int k = 0; char d[12]; int m = 0; unsigned long s0 = ms / 1000UL;
        do { d[m++] = (char)('0' + s0 % 10); s0 /= 10; } while (s0);
        while (m) p[k++] = d[--m];
        p[k++] = '.'; p[k++] = (char)('0' + ms % 1000 / 100); p[k++] = (char)('0' + ms % 100 / 10); p[k++] = (char)('0' + ms % 10); p[k++] = ' ';
        write(f, p, k);
    }
    unsigned n = 0; while (s[n]) ++n;
    write(f, s, n); write(f, "\n", 1); close(f);
    return 1;
}
static void alog_val(const char* tag, int value) {
    if (!g_logs) return;
    char b[112]; unsigned n = put_str(b, 0, tag); n = put_str(b, n, "="); n = put_int(b, n, value); b[n] = 0; alog(b);
}

/* ---------------- UI: serialise worker-thread updates ---------------- */
static bmw::PluginApp* g_app = 0;
static unsigned long g_ui_mtx[16];
static volatile int g_ui_ready = 0;
static int g_hmi_tid = -1;
struct UiGuard {
    int locked;
    UiGuard() : locked(0) { if (g_ui_ready && pthread_self() != g_hmi_tid) { pthread_mutex_lock(g_ui_mtx); locked = 1; } }
    ~UiGuard() { if (locked) pthread_mutex_unlock(g_ui_mtx); }
};
#include "aap_i18n.h"
/* Every model text goes out translated (English texts are the keys, see aap_i18n.h).
 * Texts are UTF-8. updateModel(unsigned, const char*) widens each byte as Latin-1, so
 * they are sent as UTF-16 through updateModel(unsigned, const BasicString<ushort>&)
 * (approach from PR #38 by 0lfu). The BasicString<ushort> constructor/destructor come
 * from dlsym; without them the char* call gets Latin-1 bytes (the accents of
 * es/de/fr/it/nl/pt still show) and '?' for anything else. */
typedef void (*U16Ctor)(void*, const unsigned short*);
typedef void (*U16Dtor)(void*);
static struct { U16Ctor ctor; U16Dtor dtor; } g_u16;   /* .bss: 0 until u16_init() */
static unsigned utf8_next(const unsigned char** pp) {
    const unsigned char* p = *pp; unsigned c = *p++;
    if (c >= 0xc0u && c < 0xe0u && (p[0] & 0xc0u) == 0x80u) { c = ((c & 0x1fu) << 6) | (p[0] & 0x3fu); p += 1; }
    else if (c >= 0xe0u && c < 0xf0u && (p[0] & 0xc0u) == 0x80u && (p[1] & 0xc0u) == 0x80u) {
        c = ((c & 0x0fu) << 12) | ((p[0] & 0x3fu) << 6) | (p[1] & 0x3fu); p += 2;
    } else if (c >= 0x80u) c = '?';
    *pp = p; return c;
}
static void u16_init() {
    void* self = dlopen(0, 2);
    if (self) {
        g_u16.ctor = (U16Ctor)dlsym(self, "_ZN3bmw11BasicStringItEC1EPKt");
        g_u16.dtor = (U16Dtor)dlsym(self, "_ZN3bmw11BasicStringItED1Ev");
    }
}
static void ui(bmw::PluginApp* a, unsigned m, const char* v) {
    v = tr(v);
    const unsigned char* p = reinterpret_cast<const unsigned char*>(v ? v : "");
    if (g_u16.ctor && g_u16.dtor) {
        unsigned short w[200]; unsigned n = 0;
        while (*p && n + 1 < sizeof w / sizeof w[0]) w[n++] = (unsigned short)utf8_next(&p);
        w[n] = 0;
        unsigned ws[4] = {0, 0, 0, 0};          /* bmw::BasicString<unsigned short> (one pointer) */
        g_u16.ctor(ws, w);
        { UiGuard g; a->updateModel(m, *reinterpret_cast<const bmw::BasicString<unsigned short>*>(ws)); }
        g_u16.dtor(ws);
        return;
    }
    char b[200]; unsigned n = 0;
    while (*p && n + 1 < sizeof b) { unsigned c = utf8_next(&p); b[n++] = (char)(c <= 0xffu ? c : '?'); }
    b[n] = 0;
    UiGuard g; a->updateModel(m, b);
}
static const char* snap(const char* src, char* buf, unsigned int cap) {
    unsigned int i = 0;
    if (src) for (; i + 1 < cap && src[i]; ++i) buf[i] = src[i];
    buf[i] = 0; return buf;
}
static void status_line(bmw::PluginApp* app);
static void language_activate(bmw::PluginApp* app);
static void add(bmw::PluginApp* app, unsigned id, bool (*stub)(void*, const bmw::Parcel&)) {
    Handler h; h.object = app; h.stub = stub; app->addHandler(id, h);
}

/* ---------------- libcicaa (AA protocol) ---------------- */
typedef int (*fn_int)(void);
typedef const char* (*fn_str)(void);
typedef int (*fn_input)(int, int, int);
typedef void (*fn_void)(void);
static fn_int g_aa_start = 0, g_aa_busy = 0, g_aa_proj = 0;
static fn_str g_aa_status = 0, g_aa_result = 0;
static fn_input g_aa_input = 0;
typedef void (*fn_vint)(int);
static fn_vint g_aa_mic_hold = 0;          /* libcicaa: hold the car microphone while AA is shown */
static fn_int g_aa_speech_want = 0;        /* libcicaa: 1 = mic, 2 = playback */
static fn_int g_aa_lost = 0;               /* libcicaa: last session broke (optional export) */
/* Reconnect after a broken session (issue 45), also with Autoconnect off: attempts left, and
 * whether AA was off screen when it broke (then it comes back in the background). */
static volatile int g_recover_n = 0, g_recover_hidden = 0;
static volatile int g_user_off = 0;        /* Disconnect pressed: no autoconnect until Connect */
static fn_void g_aa_project = 0;
static volatile int g_aa_polling = 0;
/* HMI owns the join handle across reconnects. A finished poll still needs a join. */
static int g_poll_tid, g_poll_joinable;
static volatile int g_poll_quit;
static int poll_join() {
    if (!g_poll_joinable) return 1;
    int rc = pthread_join(g_poll_tid, 0);
    if (rc) { alog_val("AA poll join failed", rc); return 0; }
    g_poll_joinable = 0;
    return 1;
}
static volatile int g_live_disp = 0;      /* AA video on screen */
static volatile int g_live_user = 0;      /* user wants AA on screen */
static volatile int g_focus_left = 0;     /* AA display was left by a focus loss (MENU, PDC...) */
/* Camera guard (issues 47, 31): HmiMain's own video (reverse camera / PDC view) on the sink. */
static int g_cam_view = 0, g_cam_resume = 0;
static long g_cam_gone_ms = 0;
static void auto_request(int command);
static volatile int g_park_want = 0;
/* OPTION asked for the plugin's page: once AA is hidden (park_tick) or stopped, EVENT_MAIN opens it from the HMI
 * tick. Car 2026-12-20: without it the HMI stayed on the empty AA page, the menu drawn half over it. */
static volatile int g_opt_page = 0;
/* AA stopped (phone's Exit, session end, Disconnect): the plugin page opens only once the hand-back of L1 and the
 * HMI show list are done (park_tick), not from the "Stopping..." message that comes before them. Car 2026-12-21 (beter):
 * after the phone's Exit the HMI stayed half drawn, MENU then no longer entered AA. */
static volatile int g_main_pending = 0;
static int g_parked = 0;                 /* AA hidden, decoder running (park_tick) */
static volatile int g_boot_ready;         /* boot gate: the CIC has finished loading */
static void park_tick(bmw::PluginApp* app);
static long g_live_disp_ms = 0;

/* ---------------- iDrive -> Android keycodes ---------------- */
/* TerminalUI (car-verified): field11 low16 = key, high16 = detents; field12 != 0 = down.
 * CIC keys: 8 push, 9 north, 10 south, 11 west, 12 east, 13/14 rotary, 2 back. */
static unsigned short g_keymap[64];
static void keymap_load() {
    for (int i = 0; i < 64; ++i) g_keymap[i] = 0;
    g_keymap[2] = 4;  g_keymap[8] = 23;                       /* BACK, DPAD_CENTER */
    g_keymap[9] = 19; g_keymap[10] = 20; g_keymap[11] = 21; g_keymap[12] = 22;   /* DPAD up/down/left/right */
    int f = open(AAP_KEYMAP, 0);
    if (f < 0) return;
    char b[512]; int n = read(f, b, sizeof b - 1); close(f);
    if (n <= 0) return;
    b[n] = 0;
    int vals[2], k = 0, v = 0, in = 0;
    for (int i = 0; i <= n; ++i) {
        char c = b[i];
        if (c >= '0' && c <= '9') { v = v * 10 + (c - '0'); in = 1; continue; }
        if (in) { vals[k++] = v; v = 0; in = 0; }
        if (k == 2) { if (vals[0] < 64) g_keymap[vals[0]] = (unsigned short)vals[1]; k = 0; }
        if (c == '\n') k = 0;
    }
}
static void aa_forward_key(const unsigned* v, unsigned valid) {
    if (!g_live_disp || !g_aa_input || !(valid & (1u << 11))) return;
    unsigned key = v[11] & 0xffff, steps = v[11] >> 16; if (!steps) steps = 1;
    unsigned f12 = (valid & (1u << 12)) ? v[12] : 1;
    int down = f12 != 0;
    if (g_logs) {
        char b[80]; unsigned n = put_str(b, 0, "KEY "); n = put_int(b, n, (int)key);
        n = put_str(b, n, " steps="); n = put_int(b, n, (int)steps); n = put_str(b, n, " down="); n = put_int(b, n, down); b[n] = 0; alog(b);
    }
    if (key == 13) g_aa_input(CICAA_IN_REL, 65536, (int)steps);          /* rotary clockwise */
    else if (key == 14) g_aa_input(CICAA_IN_REL, 65536, -(int)steps);    /* rotary counter-clockwise */
    else if (key < 64 && g_keymap[key]) g_aa_input(CICAA_IN_KEY, g_keymap[key], down);
}
typedef bmw::Map<unsigned, bmw::Variant> KeyMap;
typedef bmw::Delegate<bool, const KeyMap&, void, void, void> KeyHandler;
static void key_dispatch(int focus, const unsigned* values, unsigned valid);
static void key_sample(int focus, const KeyMap* map) {
    unsigned values[16], valid = 0;
    for (unsigned i = 0; i < 16; ++i) values[i] = 0;
    /* const getAssocAt returns an existing node; Variant is node+12. Types 16/19 verified. */
    if (map && reinterpret_cast<const unsigned*>(map)[1] != 0) {
        for (unsigned i = 0; i < 16; ++i) {
            unsigned hash = 0;
            const unsigned char* node = static_cast<const unsigned char*>(map->getAssocAt(i, hash));
            if (!node) continue;
            const bmw::Variant* value = reinterpret_cast<const bmw::Variant*>(node + 12);
            const unsigned* container = *reinterpret_cast<const unsigned* const*>(value);
            if (!container) continue;
            unsigned type = value->type();
            if (type == 16 || type == 19) {
                values[i] = type == 19 ? reinterpret_cast<const unsigned char*>(container)[4] : container[1];
                if ((i == 11 && type == 16) || ((i == 12 || i == 13) && type == 19)) valid |= 1u << i;
            }
        }
    }
    key_dispatch(focus, values, valid);
}
/* Car 2026-12-16: reverse gear sends the focus loss ~1.3 s before the camera view is seen, so
 * AA was hidden as if the user had left it and stayed hidden after the camera. A focus loss
 * followed by the camera view within 3 s counts as the camera's: AA comes back after it. */
static volatile long g_focus_left_ms = 0;
static volatile int g_cam_took_aa = 0;
/* The CIC keeps the AA page in its history: after the phone's Exit, OPTION or a session end, BACK or CD/Multimedia
 * comes back to it with nothing on it (C13 car 2026-12-22, C1A too). HMI thread: the AA page is in front and AA is
 * not wanted on it -> the plugin page. A focus loss (g_focus_left) still brings AA itself back. */
static long g_main_ms = 0;               /* plugin page opened by us: its own page change is no return */
static int page_back() {
    if (g_live_disp || g_cam_view || g_main_pending || g_opt_page) return 0;
    if (g_main_ms && (unsigned long)(mono_ms() - g_main_ms) < 1500UL) return 0;
    if (!g_aa_polling && !g_boot_ready) return 0;      /* the CIC restores its last page while it still loads */
    if (g_aa_polling && (g_focus_left || (g_live_user && (!g_aa_proj || g_aa_proj())))) return 0;   /* AA on its way */
    if (g_parked) g_opt_page = 1; else g_main_pending = 1;   /* park_tick opens it */
    alog("empty AA page -> plugin page"); auto_request(0);
    return 1;
}
/* The page in front again within the 1.5 s after the plugin page was opened is held back above. Car 2026-12-23: a quick
 * second BACK (or the release of the one that left the empty page) did that, and the page stayed, black, until the next
 * key. So it is looked at again: still in front 0.4 s later -> the plugin page after all. From the fifth time in a row
 * (each less than 3 s after the last one) only 2 s later, should HmiMain itself insist on the page. The HMI tick has to
 * run for it, also without a session (allinone5 in the car: after Disconnect nothing ticked and the page stayed black). */
static long g_page_late_ms = 0, g_page_late_last = 0;
static int g_page_late_n = 0;
static void page_shown(int vis) {
    g_page_late_ms = 0;
    if (vis == 1 && !page_back() && g_main_ms && !g_live_disp) { g_page_late_ms = mono_ms(); auto_request(0); }
}
static void page_late_tick() {
    long now = mono_ms();
    if (!g_page_late_ms) return;
    if (!g_page_late_last || (unsigned long)(now - g_page_late_last) > 3000UL) g_page_late_n = 0;
    if ((unsigned long)(now - g_page_late_ms) < (g_page_late_n < 4 ? 400UL : 2000UL)) return;
    g_page_late_ms = 0; g_page_late_last = now; ++g_page_late_n;
    g_main_ms = 0;
    page_back();
}
static void key_dispatch(int focus, const unsigned* values, unsigned valid) {
    if (!focus) {
        /* First key on the (empty) AA page after a focus loss: bring the picture back
           instead of sending the key to the phone (fallback for the focus path below). */
        if (g_focus_left && !g_live_user && g_aa_polling) { g_live_user = 1; g_focus_left = 0; alog("key -> resume AA display"); return; }
        if (page_back()) return;
        aa_forward_key(values, valid);
        return;
    }
    /* Camera guard: reverse gear moves the focus to HmiMain's camera / PDC view and back. Those
       page events are held back while the view is on screen and 2 s after it, so the AA
       display is neither closed under the camera nor left closed after it (issues 47, 31). */
    if (g_cam_view || (g_cam_gone_ms && (unsigned long)(mono_ms() - g_cam_gone_ms) < 2000UL)) { alog("camera guard: page event held back"); return; }
    /* MENU / leaving our page while AA is shown -> back to the car UI (AA keeps running).
       Applied 1.5 s later by cam_tick(), unless the camera view shows up meanwhile. */
    if (g_live_disp) {
        /* As the CarPlay port: only flags here, the hide follows from auto_tick (park_tick). Hiding inside the
           focus event (old "fast switch at once", 2026-12-13) ran within OPTION's setActiveApp and the HMI's
           show list was refused (rc 4): black screen (car 2026-12-15). */
        if ((unsigned long)(mono_ms() - g_live_disp_ms) > 2000UL) {
            g_live_user = 0; g_focus_left = 1; g_park_want = 1; g_focus_left_ms = mono_ms();
            alog("focus lost -> AA hidden at the next tick");
        }
        return;
    }
    /* Focus came back to the AA page (end of PDC/reverse camera, BACK from the menu, an
       OPTION overlay closed...): resume the display by itself, the session never stopped. */
    if (g_focus_left && g_aa_polling) { g_focus_left = 0; g_live_user = 1; alog("focus back -> resume AA display"); }
}
static bool onKeys(void*, const KeyMap& map) { key_sample(0, &map); return false; }
static bool onFocus(void*, const KeyMap& map) { key_sample(1, &map); return false; }
/* Visibility of the AA page (component AA_SCREEN, event 11, parameter 23 = bool visible), as the CarPlay port
 * (its page 410): emitted by CAbstractContainer::onContainerVisible, also when B1107 withholds the focus event.
 * Car 2026-12-18: a phone call took the focus, after hanging up the AA page was in front again but no focus
 * event came, so AA stayed hidden until Connect. Only the "resume" half is used here. */
enum { AA_EVENT_VISIBLE = 11, AA_PARAM_VISIBLE = 23 };
static void visible_event(int vis) {
    if (g_logs) alog_val("AA page visible (-1 not known)", vis);
    if (vis != 1) { page_shown(vis); return; }
    if (g_cam_view || (g_cam_gone_ms && (unsigned long)(mono_ms() - g_cam_gone_ms) < 2000UL)) return;   /* camera guard's */
    if (g_focus_left && !g_live_disp && g_aa_polling) { g_focus_left = 0; g_live_user = 1; alog("AA page visible -> resume AA display"); }
    else page_shown(1);
}
static bool onVisible(void*, const KeyMap& map) {
    int vis = -1;
    if (reinterpret_cast<const unsigned*>(&map)[1] != 0) {
        unsigned hash = 0;
        const unsigned char* node = static_cast<const unsigned char*>(map.getAssocAt(AA_PARAM_VISIBLE, hash));
        if (node) {
            const bmw::Variant* value = reinterpret_cast<const bmw::Variant*>(node + 12);
            const unsigned* container = *reinterpret_cast<const unsigned* const*>(value);
            if (container && value->type() == 19) vis = reinterpret_cast<const unsigned char*>(container)[4] != 0;
        }
    }
    visible_event(vis);
    return false;
}

/* ======================= native HMI video route ======================= */
#include "iba_state.h"
#include "iba_firmware.h"
#include "iba_marshal.h"
#include "iba_profiles.h"
/* HmiMain build profile (iba_profiles.h). 0 until iba_profile_select() found one;
 * until then iba_a() returns the E9x address unchanged. */
static const IbaProfile* g_iba_profile = 0;
static int g_iba_profile_done = 0;
static unsigned long iba_xlat(const IbaProfile* p, unsigned long a) {
    for (unsigned i = 0; p && i < p->nxlat; ++i) if (p->xlat[i].from == a) return p->xlat[i].to;
    return a;
}
static unsigned long iba_a(unsigned long a) { return iba_xlat(g_iba_profile, a); }
/* B1003-500-0947B: the connection master's members sit pxy_delta bytes off, COSQNXGFLayerMgr's SetAlpha / GetAlpha /
 * commit lm_slot_delta slots off 14 / 15 / 18 (both 0 for every other build; CarPlay port). */
static unsigned lm_slot(unsigned s) { return s + (g_iba_profile ? g_iba_profile->lm_slot_delta : 0); }
static int iba_sig_ok(const IbaProfile* p, unsigned long a, const unsigned char* bytes) {
    for (unsigned i = 0; i < p->nfix; ++i) if (p->fix[i].from == a) { bytes = p->fix[i].bytes; break; }
    const unsigned char* code = (const unsigned char*)iba_xlat(p, a);
    for (unsigned j = 0; j < 32; ++j) if (code[j] != bytes[j]) return 0;
    return 1;
}
/* First profile whose anchors and marshal fingerprints all match the running HmiMain. */
static void put_file(const char* path, const char* text);
static const IbaProfile* iba_profile_select() {
    if (g_iba_profile_done) return g_iba_profile;
    g_iba_profile_done = 1;
    for (unsigned p = 0; p < IBA_N(kIbaProfiles); ++p) {
        const IbaProfile* pr = &kIbaProfiles[p];
        int bad = 0;
        for (unsigned i = 0; !bad && i < IBA_N(kIbaAnchors); ++i) bad = !iba_sig_ok(pr, kIbaAnchors[i].address, kIbaAnchors[i].bytes);
        for (unsigned i = 0; !bad && i < IBA_N(kIbaMarshalSigs); ++i) bad = !iba_sig_ok(pr, kIbaMarshalSigs[i].address, kIbaMarshalSigs[i].bytes);
        if (!bad) { g_iba_profile = pr; put_file(AAP_HMI_PROFILE, pr->name); return pr; }
    }
    put_file(AAP_HMI_PROFILE, "UNKNOWN");   /* installer then copies the flash to the stick */
    return 0;
}
static int auto_busy_control();
static void auto_tick(bmw::PluginApp*);
static int auto_is_shutdown();
static void auto_fail_control(const char*);
static const char* volatile g_iba_msg = "";
static void iba_ui(bmw::PluginApp*, const char* s) { g_iba_msg = s; alog(s); }
static IbaState g_iba;
static unsigned long g_iba_target[5];   /* CDelegateTarget: vptr + 16-byte list */
static int g_iba_target_live = 0, g_iba_checked = 0;
static int g_iba_tid = -1;
static int g_iba_sig_bad = 0;
static void *g_iba_cm = 0;
static void* g_iba_mgr = 0;
static unsigned g_iba_sequence = 0;
static int g_l1_shown = 0;          /* the AA picture is on L1 (the plugin owns L1 in HmiMain) */
static int g_iba_suspended = 0;
static const char* const kIbaNames[] = {"check", "request audio C4", "select file",
 "connect video 8->1", "start video", "show layer", "stop video",
 "disconnect video", "release audio", "waiting for ACK", "video running", "finished", "failed"};
/* HmiMain LayerToolkit helper (enable layer 26), as the factory USB player uses it. */
static void* iba_off(void* p, unsigned n) { return (char*)p + n; }
/* A member of the connection master (offsets written for the E9x build, + the profile's pxy_delta). */
static bool iba_b0909() { return g_iba_profile && g_iba_profile->xlat == kXlatB0909; }
/* Build 84 method proxies are wider. Their event members are relative
   to each individual method, not to the start of ConnectionMaster. */
static unsigned cm_offset(unsigned n) {
    if (!iba_b0909()) return n + (g_iba_profile ? g_iba_profile->pxy_delta : 0);
    switch (n) {
    case 0x6c8: return 0x145c;          // build
    case 0x754: return 0x145c + 0x190;  // ack
    case 0x6f4: return 0x145c + 0x60;   // error
    case 0x760: return 0x162c;          // remove
    case 0x7ec: return 0x162c + 0x190;
    case 0x78c: return 0x162c + 0x60;
    default: return 0;                 // no validated extended table layout
    }
}
static void* iba_cm(unsigned n) { return iba_off(g_iba_cm, cm_offset(n)); }
static int iba_before(const char* tag) {
    if (g_logs) { char b[112]; unsigned n = put_str(b, 0, "BEFORE "); n = put_str(b, n, tag); b[n] = 0; alog(b); }
    if (pthread_self() != g_iba_tid) { g_iba.failed = 1; return 0; }
    return 1;
}
static int iba_event(IbaOp op, unsigned h, int ok) {
    if (pthread_self() != g_iba_tid) { g_iba_suspended = 1; return 0; }
    int accepted = g_iba.ack(op, h, ok);
    if (accepted) { alog_val(kIbaNames[op], ok); }
    return accepted;
}
/* Read HighSyncConnectionTableExt only on the owner thread. The validity
 * getter on C13 and C1A reads the word at +100. Never cache the row pointer. */
static unsigned long g_audio_table_vptr;
static int audio_listed(unsigned id, unsigned* state = 0) {
    if (!g_audio_table_vptr || !g_iba_cm || pthread_self() != g_iba_tid) return -1;
    const unsigned char* table = (const unsigned char*)iba_cm(0x890);
    if (*(const unsigned long*)table != g_audio_table_vptr || !*(const unsigned*)(table+100)) return -1;
    unsigned count = table[116];
    const unsigned char* rows = *(const unsigned char* const*)(table+132);
    if (count && (!rows || ((unsigned long)rows & 3))) return -1;
    for (unsigned i=0; i<count; ++i)
        if (*(const unsigned short*)(rows + i*8) == id) { if (state) *state = *(const unsigned*)(rows + i*8 + 4); return 1; }
    return 0;
}
static void audio_table_changed(void*, void*);
static int iba_list(void*, unsigned, void*, int);
static void audio_table_init() {
    // Older property objects do not use the C13/C1A row offsets.
    if (iba_b0909()) return;
    void* self = dlopen(0, 2);
    unsigned long sym = self ? (unsigned long)dlsym(self, "_ZTVN20CPxyConnectionMaster27CHighSyncConnectionTableExtE") : 0;
    if (!sym || (sym & 3) || *(unsigned long*)iba_cm(0x890) != sym + 8) {
        alog("audio: connection table unavailable"); return;
    }
    g_audio_table_vptr = sym + 8;
    alog_val("audio: connection table listener", iba_list(g_iba_cm, 0x890, (void*)&audio_table_changed, 1));
}
static int media_result(unsigned short h, int ok);
static int speech_result(int release, unsigned short h, int ok);
static void iba_audio_ack(void*, unsigned short h) { if (!speech_result(0, h, 1) && !media_result(h, 1)) iba_event(IBA_AUDIO, h, 1); }
static void iba_audio_err(void*, unsigned short h, unsigned char) { if (!speech_result(0, h, 0) && !media_result(h, 0)) iba_event(IBA_AUDIO, h, 0); }
static void iba_release_ack(void*, unsigned short h) { if (!speech_result(1, h, 1)) iba_event(IBA_RELEASE, h, 1); }
static void iba_release_err(void*, unsigned short h, unsigned char) { if (!speech_result(1, h, 0)) iba_event(IBA_RELEASE, h, 0); }
static int iba_signatures() {
    const IbaProfile* pr = iba_profile_select();
    if (!pr) {   /* report the first anchor that differs from the E9x build */
        for (unsigned i = 0; i < IBA_N(kIbaAnchors); ++i)
            if (!iba_sig_ok(&kIbaProfiles[0], kIbaAnchors[i].address, kIbaAnchors[i].bytes)) {
                g_iba_sig_bad = (int)kIbaAnchors[i].address; alog_val("SIGNATURE_MISMATCH", g_iba_sig_bad); break;
            }
        return 0;
    }
    if (g_logs) { char b[112]; unsigned n = put_str(b, 0, "HmiMain profile "); n = put_str(b, n, pr->name); b[n] = 0; alog(b); }
    return 1;
}
static int iba_list(void* proxy, unsigned offset, void* cb, int property = 0) {
    typedef int (*AddListener)(void*, void*, void*, unsigned);
    if (!iba_before("register listener")) return 0;
    return ((AddListener)(property ? iba_a(0x082c2268UL) : iba_a(0x082c2148UL)))(iba_off(proxy, cm_offset(offset)), g_iba_target, cb, 0);
}
static int iba_check(bmw::PluginApp* app) {
    if (g_iba_checked) return g_iba.ready;
    if (g_iba_tid == -1) g_iba_tid = pthread_self();
    g_iba_checked = 1;
    if (!iba_before("firmware check")) { iba_ui(app, "Wrong HMI thread"); return 0; }
    if (!iba_signatures()) { iba_ui(app, "Different HmiMain: not compatible"); return 0; }
    typedef void* (*Factory)(unsigned);
    typedef void (*Ctor)(void*);
    ((Ctor)iba_a(0x08201c58UL))(g_iba_target); g_iba_target_live = 1;
    g_iba_cm = ((Factory)iba_a(0x08b9d1b0UL))(0);
    /* The video route of HmiMain (AuxIn file select, video connection master, video sink) is not used: the
       picture goes DSP -> Carmine L1 directly. Its services are no longer created, checked or listened to, so the
       profiles of the CarPlay port (which dropped those rows) work here (2026-12-16). */
    if (!g_iba_cm) { iba_ui(app, "CIC connection master missing"); return 0; }
    if (*(unsigned long*)iba_cm(0x6c8) != iba_a(0x0920cbbcUL) ||
        (iba_b0909() && *(unsigned long*)iba_cm(0x760) != 0x08c60338UL)) { iba_ui(app, "Unexpected service layout"); return 0; }
#define IBA_LIST(p, o, f) if (!iba_list(p, o, (void*)&f)) { iba_ui(app, "Could not register listener"); return 0; }
    IBA_LIST(g_iba_cm, 0x754, iba_audio_ack)
    IBA_LIST(g_iba_cm, 0x6f4, iba_audio_err)
    IBA_LIST(g_iba_cm, 0x7ec, iba_release_ack)
    IBA_LIST(g_iba_cm, 0x78c, iba_release_err)
#undef IBA_LIST
    audio_table_init();
    g_iba.checked(); alog("CHECK_OK"); return 1;
}
static unsigned g_b0909_role;
static unsigned iba_handle() {
    typedef unsigned short (*Role)();
    unsigned h;
    if (iba_b0909()) {
        // CurrentPU is thread-local. Use the PU captured on the HMI thread.
        h = ((g_b0909_role & 0xffffU) << 4) | 0x2000U;
    } else h = ((((Role)iba_a(0x08d6ebbcUL))() & 0xffffU) << 4) | 0xf000U;
    return (h + (g_iba_sequence++ & 15U)) & 0xffffU;
}
static int g_dsp_pid = 0;
/* cicaalive exit 3: the DSP is left stuck (buffer never returned and the in-process reboot failed or was
 * used, or stream 0x20 still held after 20 tries). dev-dspipc keeps that channel until the DSP reboots, so
 * every later session of this boot would fail the same way: the next dsp_patch_ensure reboots it first. */
static volatile int g_dsp_stale = 0;
static void live_exit_seen(int st) {
    if (st != (3 << 8)) return;   /* wait status of exit(3) */
    g_dsp_stale = 1;
    alog("dsp.stuck: cicaalive left the DSP stuck, the next session reboots it");
}
static int g_dsp_attempted = 0;
static void put_file(const char* path, const char* text) {
    int f = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (f >= 0) { unsigned n = 0; while (text[n]) ++n; write(f, text, n); close(f); }
}
/* cicaalive feeds the DM642 from its own process (never decoded in HmiMain). */
static int live_spawn() {
    unlink(AAP_STOP);
    if (!iba_before("spawn cicaalive")) return 0;
    /* L1 route (the CarPlay port's l1_layer.c, here in HmiMain): surfaces + hook + flip thread before
       cicaalive starts, it reads their bus addresses from AAP_L1_SHM */
    aal1_logs = g_logs;
    if (aal1_start() != 0) alog("L1 route not set up: no AA picture (see aal1 lines)");
    /* argv[3] "c13": the 2010 C13 DSP (3.40) logs StartRefClk / first PTS at debug levels 30..60
       (E9x 4.05: 10), so cicaalive must raise the DSP debug level to see the clock start. */
    const char* dsp = g_iba_profile && g_iba_profile->xlat == kXlatC13 ? "c13" : "";
    g_dsp_pid = spawnl(P_NOWAIT, AAP_LIVE, AAP_LIVE, "live", g_logs ? AAP_LOGDIR "/cicaalive.log" : "", dsp, (char*)0);
    alog_val("cicaalive pid", g_dsp_pid);
    if (g_dsp_pid <= 0) { g_dsp_pid = 0; return 0; }
    return 1;
}
static int live_prepare(bmw::PluginApp* app) {
    if (!g_dsp_attempted) {
        g_dsp_attempted = 1;
        if (!live_spawn()) { g_iba.failed = 1; iba_ui(app, "Could not start cicaalive"); return 0; }
        return 0;   /* next tick shows the layer */
    }
    if (!g_dsp_pid) return 0;
    int status = 0; int r = waitpid(g_dsp_pid, &status, WNOHANG);
    int error = r < 0 ? errno : 0;
    if (r == 0) return 1;
    if (r < 0 && error != ECHILD) { if (error != EINTR) g_iba.failed = 1; return 0; }
    g_dsp_pid = 0; live_exit_seen(status); g_iba.failed = 1; iba_ui(app, "cicaalive ended before showing video"); return 0;
}
static int live_reap() {
    if (!g_dsp_pid) return 1;
    int f = open(AAP_STOP, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f >= 0) close(f);
    int st = 0; int r = waitpid(g_dsp_pid, &st, WNOHANG);
    int error = r < 0 ? errno : 0;
    if (r < 0 && error != ECHILD) return 0;
    if (r == g_dsp_pid || r < 0) { g_dsp_pid = 0; alog_val("cicaalive exit status", st); if (r == g_dsp_pid) live_exit_seen(st); return 1; }
    return 0;
}
/* The HMI menu (cid 256) sits above the video layer (cid 28): give the logical layer
 * whose cid is 256 alpha 0 while AA is shown (HMI then composes cid 28 only). */
typedef int (*LmgrShow)(int*, int, int);
static LmgrShow g_lmgr_show = 0;
static int g_menu_hidden = 0, g_menu_idx = -1, g_menu_hold_on = 0, g_menu_reasserts = 0, g_l1_listed = 0;
static unsigned char g_menu_saved = 255;
static long g_menu_last = 0;
static int l1_cid() {
    static int c = -1;
    if (c < 0) {
        c = 29;   /* as the CarPlay port: a display-1 cid, nothing of the HMI on display 0; L1 is ours (aa_l1.c) */
        int f = open(AAP_DIR "/l1cid.txt", 0 /* O_RDONLY */);
        if (f >= 0) { char b[8]; int n = read(f, b, sizeof b - 1); close(f);
            if (n > 0) { int v = 0, i = 0; while (i < n && b[i] >= '0' && b[i] <= '9') v = v * 10 + (b[i++] - '0'); if (i && v > 0 && v < 0x1000) c = v; } }
    }
    return c;
}
static int text_ptr(unsigned long v) { return v >= 0x08000000UL && v < 0x09000000UL; }
static LmgrShow lmgr_show_fn() {
    if (g_lmgr_show) return g_lmgr_show;
    void* h = dlopen("libproject_qnxapp_collect_srvlayermanager_client.so", 2);
    if (!h) h = dlopen("/usr/lib/libproject_qnxapp_collect_srvlayermanager_client.so", 2);
    if (h) g_lmgr_show = (LmgrShow)dlsym(h, "lmgrShowDisplayables");
    return g_lmgr_show;
}
static int menu_find_layer() {
    if (!g_iba_mgr) return -1;
    for (int i = 0; i < 28; i++) {
        unsigned char* e = (unsigned char*)g_iba_mgr + 16 * i;
        void* obj = *(void**)(e + 12); int cid = -1;
        if (obj) {
            unsigned long* vt = *(unsigned long**)obj;
            if (text_ptr((unsigned long)vt) || ((unsigned long)vt >= 0x09000000UL && (unsigned long)vt < 0x0a000000UL))
                if (text_ptr(vt[17])) { typedef int (*Cid)(void*); cid = ((Cid)vt[17])(obj); }
        }
        if (cid == 256) return i;
    }
    return -1;
}
static void menu_hide_for_video() {
    g_menu_hidden = 1; g_menu_idx = -1; g_menu_hold_on = 0;
    if (g_iba_mgr) {
        int i = menu_find_layer();
        unsigned long* vt = *(unsigned long**)g_iba_mgr;
        if (i >= 0 && vt[lm_slot(14)] == iba_a(0x08af0210UL) && vt[lm_slot(15)] == iba_a(0x08af0278UL)) {
            typedef int (*GetAlpha)(void*, unsigned, unsigned char*);
            typedef void (*SetAlpha)(void*, unsigned, unsigned);
            unsigned char a = 255; if (((GetAlpha)vt[lm_slot(15)])(g_iba_mgr, (unsigned)i, &a)) g_menu_saved = a;
            ((SetAlpha)vt[lm_slot(14)])(g_iba_mgr, (unsigned)i, 0); g_menu_idx = i;
        }
    }
    /* Step B (L1 route, always on): cicaalive drives Carmine L1 itself. The layer manager must
       compose nothing of display 0 but L1, else every HMI re-compose (menu animation) rewrites
       L1DA/L1M with its own buffer and format -> striped flashes (car 2026-12-13). The CarPlay
       port shows list {29} for this; HmiMain's own lists come back on every menu change, so the
       list is asserted again every 500 ms (menu_hold). l1cid.txt overrides the cid (28 = old way). */
    /* Car 2026-12-15: list {29} shown before any picture -> the whole screen black (no HMI, L1 empty). Our list
       goes up only once the flip thread has put a picture on L1 (menu_hold); until then the HMI stays. */
    g_l1_listed = 0;
    lmgr_show_fn();
    aal1_take();                     /* L1 ours (from the first DSP picture on) */
    g_menu_hold_on = 1;              /* menu_hold: our list at the first picture, again after each of HmiMain's */
}
/* As the CarPlay port: our list is shown again only when HmiMain has shown one of its own since
   (the hook counts them); blindly re-showing blanks L1 each time. */
static void menu_hold(long now) {
    static unsigned long seen = 0;
    unsigned long n = aal1_hmi_shows();
    (void)now;
    if (g_cam_view || !g_menu_hidden || !g_menu_hold_on || !g_lmgr_show) return;
    if (!g_l1_listed) {
        if (!aal1_flips()) return;   /* no picture on L1 yet: the HMI stays on screen */
        g_l1_listed = 1; seen = n;
        int cids[1] = {l1_cid()}; int rc = g_lmgr_show(cids, 1, 0); aal1_assert();
        alog_val("L1 show list at the first picture, cid", cids[0]); alog_val("L1 show list rc", rc);
        return;
    }
    if (n == seen) return;
    seen = n; int cids[1] = {l1_cid()}; g_lmgr_show(cids, 1, 0); aal1_assert(); g_menu_reasserts++;
}
/* ---- camera / PDC guard, as the CarPlay port's (cpl_hmi.cpp, with its author's agreement) ----
 * A view is on screen when HmiMain blocks L1 (it showed cid 28: camera / video) or the active application is 11..13
 * (parking / PDC / rear / top view, side view, night vision). Then: L1 handed back, the menu alpha back, and HmiMain
 * re-applies its OWN list (commit), never {256} alone, which would drop the camera's cid 28. The addresses per
 * HmiMain build are theirs; a build without a row, or with failed checks, gets {256} and L1-blocked detection only. */
struct CamBuild { const char* profile; unsigned long appmgr, app_vptr, commit, commit_sig0, commit_sig1, draw_begin, draw_end; int need_tuiv; };
static CamBuild kCamBuilds[] = {
    {"B1107-501-1121A (E60 LCI)", 0x092dff88UL, 0x091e01b4UL, 0x08aec5ecUL, 0x4f222fe6UL, 0x88015041UL, 0x08aee7a0UL, 0x08aeb724UL, 0},
    {"B1009-500-1019C (US E9x, Build 91)", 0x08ffc438UL, 0x08f1a65cUL, 0x08a0724cUL, 0x4f222fe6UL, 0x88015041UL, 0x08a09400UL, 0x08a06384UL, 1},
    {"9283417A (E9x)", 0x092e1100UL, 0x091e1320UL, 0x08aed47cUL, 0x4f222fe6UL, 0x88015041UL, 0x08aef630UL, 0x08aec5b4UL, 0},
    {"B1107-501-1123S (F30 Rev 76617)", 0x092e1918UL, 0x091e1afcUL, 0x08aed884UL, 0x4f222fe6UL, 0x88015041UL, 0x08aefa38UL, 0x08aec9bcUL, 0},
    {"B1203-490-1135A (9278067A, China)", 0x092f2634UL, 0x091f1e0cUL, 0x08af81e0UL, 0x4f222fe6UL, 0x88015041UL, 0x08afa394UL, 0x08af7318UL, 0},
    {"B1203-490-1143A (E89 China)", 0x092f3f84UL, 0x091f3750UL, 0x08af8ca4UL, 0x4f222fe6UL, 0x88015041UL, 0x08afae58UL, 0x08af7ddcUL, 0},
    {"B1107-501-1123C (F-series Japan)", 0x092e0668UL, 0x091e0894UL, 0x08aeccd0UL, 0x4f222fe6UL, 0x88015041UL, 0x08aeee84UL, 0x08aebe08UL, 0},
    {"B1203-490-1215A (F-series China)", 0x092f5b34UL, 0x091f4ffcUL, 0x08af931cUL, 0x4f222fe6UL, 0x88015041UL, 0x08afb4d0UL, 0x08af8454UL, 0},
    {"L5 B1107-501-1121A (Rolls-Royce)", 0x092ddbc8UL, 0x091ddee0UL, 0x08ae61f4UL, 0x4f222fe6UL, 0x88015041UL, 0x08ae83a8UL, 0x08ae532cUL, 0},
    {"L5 B1203-490-1207A (Rolls-Royce China)", 0x092f28e4UL, 0x091f2164UL, 0x08af2d48UL, 0x4f222fe6UL, 0x88015041UL, 0x08af4efcUL, 0x08af1e80UL, 0},
    {"B1103-500-1048A (E9x LCI, C16A)", 0x0929c044UL, 0x091a1790UL, 0x08ac8d24UL, 0x4f222fe6UL, 0x88015041UL, 0x08acaed8UL, 0x08ac7e5cUL, 0},
    {"B1009-500-1023BJ (Build 106)", 0x08ffc020UL, 0x08f1a244UL, 0x08a06e84UL, 0x4f222fe6UL, 0x88015041UL, 0x08a09038UL, 0x08a05fbcUL, 1},
    {"B1009-500-1023C (Build 107)", 0x08ffb2b0UL, 0x08f19574UL, 0x08a06304UL, 0x4f222fe6UL, 0x88015041UL, 0x08a084b8UL, 0x08a0543cUL, 1},
    {"B1103-500-1049A (Build 44)", 0x0929c104UL, 0x091a1850UL, 0x08ac8df0UL, 0x4f222fe6UL, 0x88015041UL, 0x08acafa4UL, 0x08ac7f28UL, 0},
    {"B1009-500-1023AJ (Build 100)", 0x08ffc040UL, 0x08f1a264UL, 0x08a06e88UL, 0x4f222fe6UL, 0x88015041UL, 0x08a0903cUL, 0x08a05fc0UL, 1},
    {"B1009-500-1023B (Build 103)", 0x08ffb2b0UL, 0x08f19574UL, 0x08a06308UL, 0x4f222fe6UL, 0x88015041UL, 0x08a084bcUL, 0x08a05440UL, 1},
    {"B1107-501-1123I (Build 23)", 0x092e0850UL, 0x091e0a78UL, 0x08aecebcUL, 0x4f222fe6UL, 0x88015041UL, 0x08aef070UL, 0x08aebff4UL, 0},
    /* CarPlay port 2026.12.15; our E90 C13 / F10 1123Q profile names carry the rows of the same builds */
    {"B1009-500-1019C (E90 C13)", 0x08ffc438UL, 0x08f1a65cUL, 0x08a0724cUL, 0x4f222fe6UL, 0x88015041UL, 0x08a09400UL, 0x08a06384UL, 1},
    {"B1107-501-1123B (F10 1107)", 0x092defa8UL, 0x091df1d4UL, 0x08aec610UL, 0x4f222fe6UL, 0x88015041UL, 0x08aee7c4UL, 0x08aeb748UL, 0},
    {"B1107-501-1123Q (F10 Rev 71363)", 0x092e18f8UL, 0x091e1adcUL, 0x08aed884UL, 0x4f222fe6UL, 0x88015041UL, 0x08aefa38UL, 0x08aec9bcUL, 0},
    {"B1107-501-1123Q (Build 41)", 0x092e18f8UL, 0x091e1adcUL, 0x08aed884UL, 0x4f222fe6UL, 0x88015041UL, 0x08aefa38UL, 0x08aec9bcUL, 0},
    /* B1003-500-0947B: commit is COSQNXGFLayerMgr slot 17 there (lm_slot) */
    {"B1003-500-0947B (Build 51)", 0x08dc6f08UL, 0x08d005bcUL, 0x088a87e8UL, 0x4f222fe6UL, 0x88015041UL, 0x088ad380UL, 0x088a7920UL, 1},
};
static const CamBuild* g_cam_b = 0;
static int g_cam_armed = 0;
static void cam_arm() {
    if (g_cam_armed || !g_iba_mgr || !g_iba_profile) return;
    g_cam_armed = 1;
    const CamBuild* b = 0;
    for (unsigned i = 0; i < IBA_N(kCamBuilds); ++i)
        if (str_eq(kCamBuilds[i].profile, g_iba_profile->name)) b = &kCamBuilds[i];
    if (!b) { alog("camera guard: no row for this HmiMain build"); return; }
    typedef void* (*Draw)(); void* draw = ((Draw)iba_a(0x08ae34e4UL))();
    void* self = dlopen(0, 2);
    unsigned long* appvt = self ? (unsigned long*)dlsym(self, "_ZTV22CHmiApplicationManager") : 0;
    unsigned long* mvt = *(unsigned long**)g_iba_mgr;
    unsigned long* dvt = draw ? *(unsigned long**)draw : 0;
    int ok = appvt && (unsigned long)appvt + 8 == b->app_vptr && *(unsigned long*)b->appmgr == b->app_vptr &&
             mvt && mvt[18] == b->commit && *(const unsigned long*)b->commit == b->commit_sig0 &&
             *(const unsigned long*)(b->commit + 4) == b->commit_sig1 &&
             dvt && dvt[11] == b->draw_begin && dvt[9] == b->draw_end;
    alog_val("camera guard armed (CarPlay port's checks)", ok);
    if (ok) g_cam_b = b;
}
/* the active application (word 15 of the application manager), -1 unknown */
static int cam_app() {
    if (!g_cam_b || *(unsigned long*)g_cam_b->appmgr != g_cam_b->app_vptr) return -1;
    return (int)((unsigned long*)g_cam_b->appmgr)[15];
}
/* HmiMain re-applies its own list: menu alpha back, dirty flag (mgr + 4), commit. */
static void cam_give_back() {
    typedef void* (*Draw)(); void* draw = ((Draw)iba_a(0x08ae34e4UL))();
    if (!g_iba_mgr || !draw) return;
    unsigned long* vt = *(unsigned long**)g_iba_mgr; unsigned long* dvt = *(unsigned long**)draw;
    typedef int (*Begin)(void*); typedef void (*End)(void*); typedef void (*Commit)(void*);
    typedef int (*GetAlpha)(void*, unsigned, unsigned char*); typedef void (*SetAlpha)(void*, unsigned, unsigned);
    int d = ((Begin)dvt[11])(draw);
    int i = menu_find_layer(); if (i < 0) i = g_menu_idx;
    if (i >= 0) {
        unsigned char a = 0;
        if (((GetAlpha)vt[lm_slot(15)])(g_iba_mgr, (unsigned)i, &a) && a == 0)
            ((SetAlpha)vt[lm_slot(14)])(g_iba_mgr, (unsigned)i, g_menu_saved ? g_menu_saved : 255);
    }
    unsigned long* dirty = (unsigned long*)g_iba_mgr + 1;
    if (*dirty != 1) *dirty = 1;
    ((Commit)vt[lm_slot(18)])(g_iba_mgr);
    if (d == 1) ((End)dvt[9])(draw);
    if (*dirty == 1) {   /* not applied: at least menu and camera */
        LmgrShow f = lmgr_show_fn(); int cids[2] = {256, 28}; int rc = f ? f(cids, 2, 0) : -1;
        alog_val("camera guard: HmiMain did not re-apply, list {256, 28} rc", rc);
    }
    g_menu_idx = -1; g_menu_saved = 255;
}
/* HMI's list back (HmiMain's last one seen by the hook, else {256}); retried by auto_tick until accepted */
static int g_hmi_show_tries = -1;
static void hmi_show_back() {
    LmgrShow f = lmgr_show_fn();
    if (!f || g_hmi_show_tries < 0) return;
    int cids[32], n = aal1_hmi_list(cids, 32);
    if (n <= 0) { cids[0] = 256; n = 1; }
    int rc = f(cids, n, 0);
    g_hmi_show_tries++;
    if (rc == 0 || g_hmi_show_tries >= 40) {
        char b[160]; int o = 0;
        for (int i = 0; i < n && o < 140; i++) o += snprintf(b + o, sizeof b - o, "%s%d", i ? "," : "", cids[i]);
        char m[220]; snprintf(m, sizeof m, "show list back to HMI {%s} rc %d after %d tries", b, rc, g_hmi_show_tries);
        alog(m);
        g_hmi_show_tries = -1;
    }
}
static void menu_restore() {
    aal1_handback("menu back");          /* every way back to the HMI hands L1 back first (idempotent) */
    if (!g_menu_hidden) return;
    g_menu_hidden = 0;
    if (g_cam_b && g_cam_view) {         /* camera / PDC: HmiMain's own list, keeps the camera's cid 28 */
        cam_give_back();
        alog_val("HmiMain's own list re-applied, re-asserts", g_menu_reasserts);
        g_menu_reasserts = 0; g_menu_last = 0; g_menu_hold_on = 0; g_l1_listed = 0;
        return;
    }
    /* car 2026-12-15: OPTION -> main menu with HmiMain's own list re-applied stayed black; outside a camera view the
       HMI's display list {256} is set as before (menu alpha back first) */
    if (g_menu_idx >= 0 && g_iba_mgr) {
        unsigned long* vt = *(unsigned long**)g_iba_mgr;
        typedef void (*SetAlpha)(void*, unsigned, unsigned);
        ((SetAlpha)vt[lm_slot(14)])(g_iba_mgr, (unsigned)g_menu_idx, g_menu_saved); g_menu_idx = -1;
    }
    g_hmi_show_tries = 0;
    hmi_show_back();   /* car 2026-12-15: inside OPTION's setActiveApp the show is refused (rc 4): auto_tick retries */
    g_menu_reasserts = 0; g_menu_last = 0; g_menu_hold_on = 0; g_l1_listed = 0;
}
/* Camera guard (HMI thread, every auto_tick ~250 ms). Issue 47: with AA on screen the reverse
 * camera came up zoomed (geometry_hold put the AA rectangles back over the camera's), without
 * its side menus (cid 256 at alpha 0), and R -> D sometimes ended black with a frozen CIC (the
 * focus loss closed the AA display while the camera owned the sink). Issue 31: after reverse
 * the CIC stayed in its menu. The idea follows a third-party CarPlay plugin (2026.12.9), which
 * hands the picture back while HmiMain shows cid 28 for its own camera.
 * HmiMain's camera / PDC video sets the DVD sink source to something else than ours (8):
 *  - view on screen: no geometry corrections, CIC menu and layer 26 alpha back to HmiMain's,
 *    no IBA step on the sink (iba_do waits), focus events held back;
 *  - view gone, source 8 again: our geometry and the fade-in are applied again (AA picture back);
 *  - view gone, source left at 0: the display is closed normally and started again. */
static volatile int g_park_drop = 0;     /* display being stopped while hidden: forget, never re-show */
static void tui_keys_release(const char* why);
/* As the CarPlay port's camera guard (cpl_hmi.cpp cam_tick / cam_page_event): the application in front before the
 * view is remembered; the view counts as gone after 2 ticks without it; if another application is in front after
 * it (the user switched away during the view) AA is left; else AA comes back and its page is opened again (some
 * builds land on another page after reverse), with L1 taken back. */
/* Car 2026-12-22 (C1A): the CIC's main menu (application 15) was in front before the PDC view too, so MENU during the
 * view looked like its end: AA's page opened again, the view came back 0.2-0.8 s later, seven times over. MENU during
 * the view, or the main menu after a view that came right back over AA, is the user's: AA stays hidden. */
static int g_cam_app = -1, g_cam_off = 0;
static int g_cam_menu = 0, g_cam_bounced = 0;
static long g_cam_reopen_ms = 0;
static void cam_tick() {
    long now = mono_ms();
    static int last_v = -1;
    cam_arm();
    int app = cam_app();
    {   /* diagnostic: every change of the active application (which one is the telephone's?) */
        static int last_app = -2;
        if (app != last_app) { last_app = app; alog_val("active application now", app); }
    }
    int view = (app >= 11 && app <= 13) || aal1_state() == 3;   /* PDC / camera app, or L1 blocked by cid 28 */
    if (view != last_v) { last_v = view; alog_val("camera guard: view on screen", view); alog_val("  active application", app); }
    if (view) {
        g_cam_off = 0;
        if (!g_cam_view) {
            g_cam_view = 1; g_cam_gone_ms = 0; g_cam_menu = 0;
            g_cam_bounced = g_cam_reopen_ms && (unsigned long)(now - g_cam_reopen_ms) < 3000UL;
            g_cam_reopen_ms = 0;
            if (g_focus_left && !g_live_user && g_aa_polling && now - g_focus_left_ms < 3000) {
                g_cam_took_aa = 1; alog("camera guard: focus loss was the camera's, AA back after it");
            } else if (g_live_disp && g_live_user) g_cam_took_aa = 1;
            { int f = open(AAP_CAM_FLAG, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f >= 0) close(f); }
            tui_keys_release("camera view");
            menu_restore();              /* L1 back, HmiMain's own list (cid 28 kept) */
        } else aal1_handback("camera");  /* also if our list came up while the view was not known yet */
        return;
    }
    if (!g_cam_view) { g_cam_app = app; return; }
    if (g_cam_took_aa && g_cam_app >= 0 && app >= 0 && app != g_cam_app) {
        g_cam_took_aa = 0;
        alog_val("camera guard: another application after the view -> AA stays hidden, app", app);
    }
    if (++g_cam_off < 2) return;
    g_cam_view = 0; g_cam_gone_ms = now; g_cam_off = 0;
    unlink(AAP_CAM_FLAG);
    alog("camera guard: view gone");
    if (g_cam_took_aa && (g_cam_menu || (g_cam_bounced && app == 15))) {
        g_cam_took_aa = 0; g_live_user = 0; g_focus_left = 0;
        if (g_live_disp) g_park_want = 1;                      /* park_tick, in this same tick: as OPTION */
        alog_val("camera guard: left for the CIC menu -> AA stays hidden, MENU key", g_cam_menu);
    }
    g_cam_menu = 0;
    if (g_cam_took_aa) {
        g_cam_took_aa = 0;
        if (g_focus_left && !g_live_user && g_aa_polling) { g_focus_left = 0; g_live_user = 1; alog("camera guard: resume AA display"); }
        else if (g_live_disp && g_live_user && !g_parked && g_app) {
            alog("camera guard: AA page opened again after the view");
            g_cam_reopen_ms = now ? now : 1;
            g_app->triggerEvent(EVENT_OPEN_AA);
        }
    }
    if (g_l1_shown && !g_parked && !g_park_want) menu_hide_for_video();   /* L1 again: our list once a picture is on it */
    /* g_cam_resume: aa_poll_thread starts the display again once the close has finished */
}
/* AA is on screen: open its page, the iDrive keys come with it. Car 2026-12-22 (C1A): opened under the PDC view the page
 * did not come to the front; the picture came back after the view, but no key reached AA. So it is opened again then,
 * whatever application is in front; a MENU press from before AA was on screen does not count. */
static void aa_page_open(bmw::PluginApp* app) {
    if (g_cam_view) {
        g_cam_took_aa = 1; g_cam_app = -1; g_cam_menu = 0; g_cam_bounced = 0;
        alog("AA started during the camera / PDC view: its page again after it");
    }
    app->triggerEvent(EVENT_OPEN_AA);
}
/* Geometry hold + fade-in (HMI thread, every auto_tick ~250 ms while the layer is on).
 * Car finding: right after StartVideo the DVD service sets the sink rectangles back to
 * its own PAL window, sometimes several times during the first second ("full screen for
 * a moment, then the small PAL window"). So the rectangles are compared with what we saw
 * last time and our geometry is applied again whenever someone changed them. The layer
 * is made visible after 4 ticks without a correction, at the latest after 12 ticks. */
/* Fast switch (always on): leaving AA only gives Carmine L1 back (AAP_PARK_FLAG, cicaalive); IBA, cicaalive, the
 * DSP session and the decoder keep running, so coming back is immediate (no IBA start, no new DSP session, no IDR). */
/* g_park_want: defined above (key_dispatch hides AA at once) */
/* (g_parked, g_park_drop: above cam_tick) */
static void park_tick(bmw::PluginApp* app) {
    if (g_park_drop) { g_park_drop = 0; g_parked = 0; g_park_want = 0; unlink(AAP_PARK_FLAG); return; }
    page_late_tick();
    if (g_main_pending) {
        if (g_live_disp) g_main_pending = 0;                       /* AA shown again meanwhile */
        else if (!g_l1_shown && !g_cam_view && g_hmi_show_tries < 0 && !g_dsp_pid) {
            g_main_pending = 0; g_main_ms = mono_ms(); alog("AA stopped: plugin page"); app->triggerEvent(EVENT_MAIN);
        }
    }
    if (g_opt_page && g_parked && !g_live_disp) {        /* already hidden when OPTION came */
        g_opt_page = 0; g_main_ms = mono_ms(); alog("plugin page (AA hidden)"); app->triggerEvent(EVENT_MAIN);
    }
    if (g_park_want == g_parked || !g_iba_mgr) return;
    if (g_park_want) {
        if (!g_l1_shown) return;
        int fd = open(AAP_PARK_FLAG, O_WRONLY | O_CREAT | O_TRUNC, 0666); if (fd >= 0) close(fd);
        menu_restore();
        g_parked = 1; g_live_disp = 0; alog("fast switch: AA hidden, decoder keeps running");
        if (g_opt_page) { g_opt_page = 0; g_main_ms = mono_ms(); alog("KEY option: plugin page"); app->triggerEvent(EVENT_MAIN); }
    } else {
        unlink(AAP_PARK_FLAG);
        menu_hide_for_video();
        g_parked = 0; g_live_disp = 1; g_live_disp_ms = mono_ms(); g_opt_page = 0;
        alog("fast switch: AA shown again");
        aa_page_open(app);
    }
}
/* One step of the native flow (HMI thread only). */
static void iba_do(bmw::PluginApp* app, int stopping) {
    if (pthread_self() != g_iba_tid) { iba_ui(app, "Action outside the HMI thread"); return; }
    if (!g_iba.ready) { if (!stopping) iba_check(app); return; }
    if (g_iba_suspended) { iba_ui(app, "Callback outside the HMI thread"); return; }
    if (g_cam_view) return;              /* camera guard: the sink is HmiMain's until the view is gone */
    g_iba.expire(mono_ms());
    if (stopping) g_iba.stopping = 1;
    IbaOp op = g_iba.next();
    /* Stop (as the CarPlay port): screen back to the HMI first, then cicaalive reaped. No IBA connection of ours is
       left to release (audio C4 and video 8->1 are gone). */
    if (g_iba.stopping) {
        if (g_l1_shown) { menu_restore(); g_l1_shown = 0; }
        if (!live_reap()) return;
    }
    if (op >= IBA_WAIT) return;
    if (op == IBA_SHOW) {
        if (!file_exists(AAP_LIVE)) { iba_ui(app, "cicaalive missing (reinstall)"); return; }
        if (!live_prepare(app)) return;
        if (!iba_before("show (L1)")) return;
        typedef void* (*Draw)(); void* draw = ((Draw)iba_a(0x08ae34e4UL))();
        if (!draw) { g_iba.failed = 1; return; }
        unsigned long* vt = *(unsigned long**)draw;
        if (vt[20] != iba_a(kIbaLayerManagerGetter)) { g_iba.failed = 1; return; }
        typedef void* (*Manager)(void*); g_iba_mgr = ((Manager)vt[20])(draw);
        if (!g_iba_mgr) { g_iba.failed = 1; return; }
        vt = *(unsigned long**)g_iba_mgr;
        if (vt[lm_slot(14)] != iba_a(0x08af0210UL) || vt[lm_slot(15)] != iba_a(0x08af0278UL) ||
            (iba_b0909() && vt[lm_slot(18)] != 0x0882ef50UL)) { g_iba.failed = 1; return; }
        typedef int (*GetAlpha)(void*, unsigned, unsigned char*);
        g_iba.issue(op, 0, mono_ms());
        g_l1_shown = 1;
        g_iba.ack(op, 0, 1);
        menu_hide_for_video();
        return;
    }
}
static void iba_restart() {
    if (g_dsp_pid || g_l1_shown || g_iba_suspended) return;
    if (!g_iba.restart()) return;
    g_dsp_attempted = 0;
}

/* HmiMain services are per thread: every native step is queued to the HMI ProcUnit
 * of the thread that ran plugin create, through the factory executor (as IBA does). */
static void* g_iba_pu = 0;
static int g_iba_marshal_ok = 0;
static volatile int g_iba_pending = 0;
static unsigned long g_iba_queue_mtx[16];
static int g_iba_queue_ready = 0;
static unsigned long g_iba_epoch = 0;
static unsigned long g_iba_run[16];
static void iba_run_noop(void*) {}
static unsigned long g_iba_run_vt[12];
static const unsigned long kExecVptr = 0x0922d2b8UL, kExecLoop = 0x08d5fce4UL;
typedef void* (*IbaCurrentPU)();
/* Resolve once per app instance. Never follow an unverified candidate pointer. */
static unsigned g_exec_offset;
static unsigned executor_offset(void* pu, unsigned long vptr, unsigned long loop) {
    if (!pu || !vptr || !loop) return 0;
    for (unsigned i = 0xfc; i < 0x800; i += 4) {
        /* First try the common offset, then the remaining aligned slots. */
        if (i == 0x3c8) continue;
        unsigned off = i == 0xfc ? 0x3c8 : i;
        unsigned long* ex = *(unsigned long**)iba_off(pu, off);
        if ((unsigned long)ex == vptr && ex[5] == loop) return off;
    }
    return 0;
}
static void iba_capture_pu() {
    g_iba_marshal_ok = 0;
    if (!iba_profile_select()) return;
    void* pu = ((IbaCurrentPU)iba_a(0x08d5c528UL))();
    g_exec_offset = executor_offset(pu, iba_a(kExecVptr), iba_a(kExecLoop));
    if (!g_exec_offset) { alog("HMI: no verified executor, queue disabled"); return; }
    alog_val("HMI: executor offset", g_exec_offset);
    if (iba_b0909()) {
        if (g_exec_offset != 0x438) { alog("B0909: unexpected executor offset"); return; }
        g_b0909_role = *(unsigned*)iba_off(pu, 0x14c);
        alog_val("B0909: PU role", g_b0909_role);
    }
    g_iba_pu = pu; g_iba_marshal_ok = 1;
}
enum { TASK_DISPLAY = 1, TASK_AUX = 2 };
static int g_running, g_deferred;
static unsigned long g_queued_ms;
static void aux_tick();
static void executor_stats(unsigned long start, unsigned long wait, int tasks) {
    static unsigned long since, count, max_wait, max_run;
    unsigned long run = (unsigned long)mono_ms() - start;
    if (!count) since = start;
    ++count;
    if (wait > max_wait) max_wait = wait;
    if (run > max_run) max_run = run;
    if (wait >= 5000 || run >= 1000) {
        alog_val("HMI: slow tasks", tasks);
        alog_val("HMI: wait ms", wait);
        alog_val("HMI: run ms", run);
    }
    if (start - since >= 60000) {
        alog_val("HMI: jobs", count);
        alog_val("HMI: max wait ms", max_wait);
        alog_val("HMI: max run ms", max_run);
        count = max_wait = max_run = 0;
    }
}
static void iba_cb(void* epoch, int, void* runnable) {
    unsigned long start = mono_ms();
    pthread_mutex_lock(g_iba_queue_mtx);
    if ((unsigned long)epoch != g_iba_epoch || auto_is_shutdown()) { g_iba_pending = 0; pthread_mutex_unlock(g_iba_queue_mtx); return; }
    int tasks = g_running = g_iba_pending;
    unsigned long wait = start - g_queued_ms;
    pthread_mutex_unlock(g_iba_queue_mtx);
    int pu_ok = pthread_self() == g_hmi_tid && runnable == (void*)g_iba_run && ((IbaCurrentPU)iba_a(0x08d5c528UL))() == g_iba_pu;
    if (!pu_ok) { g_iba_msg = "HMI thread not verified"; auto_fail_control("CIC thread not verified."); }
    else {
        g_iba_tid = pthread_self();
        if (tasks & TASK_DISPLAY) auto_tick(g_app);
        if ((tasks & TASK_AUX) && !auto_is_shutdown()) aux_tick();
        executor_stats(start, wait, tasks);
    }
    pthread_mutex_lock(g_iba_queue_mtx); g_running = g_iba_pending = 0; pthread_mutex_unlock(g_iba_queue_mtx);
}
static int iba_queue(int task) {
    if (!g_iba_marshal_ok || !g_iba_queue_ready) return 0;
    pthread_mutex_lock(g_iba_queue_mtx);
    /* Merge queued work. The 100 ms worker picks up arrivals during dispatch
       without recycling the active runnable inside its own callback. */
    task |= g_deferred;
    if (!task) { pthread_mutex_unlock(g_iba_queue_mtx); return 1; }
    g_deferred = 0;
    if (g_iba_pending) {
        if (g_running) g_deferred = task;
        else g_iba_pending |= task;
        pthread_mutex_unlock(g_iba_queue_mtx);
        return 1;
    }
    for (unsigned i = 0; i < 16; ++i) g_iba_run[i] = 0;
    for (unsigned i = 0; i < 12; ++i) g_iba_run_vt[i] = (unsigned long)&iba_run_noop;
    g_iba_run[0] = (unsigned long)g_iba_run_vt;
    g_iba_pending = task; g_queued_ms = mono_ms();
    typedef int (*Add)(void*, void*, void*, int, void*);
    int id = ((Add)iba_a(0x08d5f9a4UL))(iba_off(g_iba_pu, g_exec_offset), (void*)g_iba_epoch, (void*)&iba_cb, 0, (void*)g_iba_run);
    if (id == -1) g_iba_pending = 0;
    pthread_mutex_unlock(g_iba_queue_mtx);
    return id != -1;
}

/* ---------------- microphone route + autoconnect (shared HMI executor) ----------------
 * A small thread (started in aap_create) watches three things every 100 ms:
 *  - AA picture on/off -> cicaa_mic_hold(): libcicaa keeps the car microphone (io-audio
 *    FACBMIC) open while AA is shown, because BMW's speech service grabs it as soon as
 *    connection 0x31 comes up and the first opener wins.
 *  - Steering PTT anticipates the mic request. The phone then selects 0x2E for
 *    listening or 0x58 for playback. Restore AA media after speech if needed.
 *  - autoconnect: wait for boot and a stable USB candidate (AutoWatch below).
 * The connection calls must run on the HMI thread: one shared runnable for display and audio. */
static bool onConnect(void* obj, const bmw::Parcel&);

static int g_speech_have = 0;
static volatile int g_aux_job_connect = 0;
/* Audio connection for each speech want level, from the CicHighEceUsaSecond connection table
 * (0x9945e80): 1 (microphone open/hold) 0x2E = eSRC_MIC -> eSNK_SDS (car microphone to the CIC);
 * 2 (AA voice: Assistant answer, navigation prompt) 0x58 = eSRC_NAV_AUTO -> speakers, the native
 * navigation prompt route (libcicaa plays on FABNavi). Neither needs BMW voice control (SVS):
 * 0x31 (eSRC_SDS) + FABSDS only reached the speakers with SVS (issues 44/31). Car OK. */
#define SPEECH_CONN_MIC   0x2E
#define SPEECH_CONN_VOICE 0x58
/* Japan/Asia CICs (CicHighAsnSecond): no AFA navigation, so nothing answers 0x58 and FABNavi
 * stays silent (issue 44). 0x33 = eSRC_TTS -> speakers, same CIC source (FBlock 0xCE) as 0x31,
 * which those cars do answer. aadsp writes the Second's path at plugin start. Untested in a car. */
#define SPEECH_CONN_VOICE_ASN 0x33
static int voice_conn() {
    static int c = 0;
    if (c) return c;
    char b[128] = {0};
    int f = open("/dev/shmem/aap_second", O_RDONLY);
    if (f < 0) return SPEECH_CONN_VOICE;              /* not known yet: ask again next time */
    int n = read(f, b, sizeof b - 1); close(f);
    if (n <= 0) return SPEECH_CONN_VOICE;
    c = SPEECH_CONN_VOICE;
    for (int i = 0; i + 2 < n; ++i)
        if (b[i] == 'A' && b[i + 1] == 's' && b[i + 2] == 'n') { c = SPEECH_CONN_VOICE_ASN; break; }
    alog_val("speech: voice connection for this CIC", c);
    return c;
}
static void dsess_rebuild(const char* why);
static int speech_conn(int want) {
    return want == 2 ? voice_conn() : want ? SPEECH_CONN_MIC : 0;
}
/* Voice/assistant connection while AA's picture is shown; in AA audio mode for the whole
 * session (navigation prompts also over the car's menus, like AA media). In BT audio mode
 * the CIC's own source is left alone outside AA. */
static int g_dra_mode;
static int speech_scope() { return g_dra_mode ? g_aa_polling : g_live_disp; }
/* Speech connections as the CarPlay port (bmw-cic-mmi cpl_hmi.cpp prompt_tick/voice_tick):
 * one request at a time, the next only after the CIC answered (audio ack/error listeners, by
 * handle) or SPEECH_ACK_MS passed (check the table before granting); refused -> retried
 * SPEECH_TRIES times SPEECH_RETRY_MS apart; kept SPEECH_HOLD_MS after the last "wanted".
 * libcicaa writes FABNavi only between cicaa_voice_connection(1) (0x58 granted) and (0) (right
 * before its release). 2026-12-16: the CIC reset at a navigation prompt right after the
 * 0x58 request while FABNavi was already being written. HMI thread only (aux_tick). */
#define SPEECH_ACK_MS   2000
#define SPEECH_HOLD_MS  300
#define SPEECH_RETRY_MS 1000
#define SPEECH_TRIES    3
enum { SP_IDLE = 0, SP_REQ, SP_ON, SP_REL };
static struct { int st, conn, tries; unsigned short h; long since, last_want, retry_at; int want_conn; } g_sp;
static fn_vint g_aa_voice_conn = 0;            /* libcicaa: cicaa_voice_connection (optional) */
static fn_vint g_aa_mic_conn = 0;              /* libcicaa: cicaa_mic_connection (optional): mic voice detection gate */
static void dsess_rebuild(const char* why);
static int speech_in_flight() { return g_sp.st == SP_REQ || g_sp.st == SP_REL; }
/* Cover phone startup only. Never displace a prompt or extend an actual mic session. */
#define SPEECH_PTT_MS 2500u
static volatile unsigned long g_ptt_at;
static int speech_target() {
    if (!speech_scope() || !g_aa_speech_want) return 0;
    int want = g_aa_speech_want();
    // ASN refuses TTS 0x33. The AA Audio writer consumes ch5 directly.
    if (want == 2 && g_dra_mode && voice_conn() == SPEECH_CONN_VOICE_ASN) return 0;
    unsigned long at = g_ptt_at;
    if (!want && at && g_live_disp && (unsigned long)mono_ms() - at < SPEECH_PTT_MS)
        return SPEECH_CONN_MIC;
    return speech_conn(want);
}
/* aux_thread: does aux_tick have speech work to do? */
static int speech_needs_tick() {
    if (speech_in_flight()) return 1;
    int t = speech_target(), held = g_sp.st == SP_ON ? g_sp.conn : 0;
    if (t == held) return 0;
    return !(t && t == g_sp.want_conn && g_sp.tries >= SPEECH_TRIES);   /* given up for this episode */
}
static void speech_voice_gate(int conn, int on) {
    if (conn == voice_conn() && g_aa_voice_conn) g_aa_voice_conn(on);
    if (conn == SPEECH_CONN_MIC && g_aa_mic_conn) g_aa_mic_conn(on);
}
static void speech_granted() {
    g_sp.st = SP_ON; g_sp.tries = 0; g_sp.last_want = mono_ms(); g_speech_have = g_sp.conn;
    alog_val("speech: granted conn", g_sp.conn);
    speech_voice_gate(g_sp.conn, 1);
}
static void speech_released(int ok) {
    int had = g_sp.conn;
    if (had == SPEECH_CONN_MIC && g_aa_mic_conn) g_aa_mic_conn(0);
    g_sp.st = SP_IDLE; g_sp.conn = 0; g_speech_have = 0;
    alog_val("speech: released conn", had); alog_val("speech: release ok", ok);
    if (!speech_target()) dsess_rebuild("dsp audio: after speech");   /* the voice connection may have suspended ours */
}
static void speech_refused(long now) {
    g_sp.st = SP_IDLE; ++g_sp.tries; g_sp.retry_at = now + SPEECH_RETRY_MS;
    alog_val("speech: refused conn", g_sp.conn); alog_val("speech: attempt", g_sp.tries);
    if (g_sp.tries >= SPEECH_TRIES) alog_val("speech: given up for this episode, conn", g_sp.conn);
    g_sp.conn = 0; g_speech_have = 0;
}
/* From the audio connection listeners: 1 if the answer was ours. */
static int speech_result(int release, unsigned short h, int ok) {
    if (!speech_in_flight() || h != g_sp.h || release != (g_sp.st == SP_REL)) return 0;
    if (pthread_self() != g_iba_tid) { g_iba_suspended = 1; return 1; }
    if (g_sp.st == SP_REQ) { if (ok) { alog_val("speech: confirmed conn", g_sp.conn); alog_val("speech: listed at ACK", audio_listed(g_sp.conn)); speech_granted(); } else speech_refused(mono_ms()); }
    else speech_released(ok);
    return 1;
}
static int speech_issue(int st, int conn) {
    typedef int (*Connection)(void*, unsigned short, unsigned short);
    if (pthread_self() != g_iba_tid) return 0;
    unsigned short h = (unsigned short)iba_handle();
    int rc = st == SP_REL ? ((Connection)iba_a(0x08b9d460UL))(iba_cm(0x760), h, (unsigned short)conn)
                          : ((Connection)iba_a(0x08b9d308UL))(iba_cm(0x6c8), h, (unsigned short)conn);
    alog_val(st == SP_REL ? "speech: release conn" : "speech: request conn", conn);
    alog_val("speech: rc", rc); alog_val("speech: handle", h);
    if (!rc) return 0;
    g_sp.st = st; g_sp.conn = conn; g_sp.h = h; g_sp.since = mono_ms();
    if (st == SP_REQ) g_speech_have = conn;          /* in flight counts as held for the music route */
    return 1;
}
static void speech_apply() {
    long now = mono_ms();
    int target = speech_target();
    if (target != g_sp.want_conn) { g_sp.want_conn = target; g_sp.tries = 0; g_sp.retry_at = 0; }
    if (speech_in_flight()) {
        if (now - g_sp.since <= SPEECH_ACK_MS) return;
        if (g_sp.st == SP_REQ) {
            int listed = audio_listed(g_sp.conn);
            alog_val("speech: no ACK, listed", listed);
            if (listed == 1) speech_granted();
            else speech_refused(now);
        }
        else {
            int listed = audio_listed(g_sp.conn);
            alog_val("speech: release timeout, listed", listed);
            speech_released(listed == 0);
        }
        return;
    }
    if (!g_iba_cm) {                                   /* MICDBG: route can never come up */
        static int warned = 0;
        if (target && !warned) { warned = 1; alog_val("speech: connection wanted but no IBA connection manager", target); }
        return;
    }
    if (g_iba_suspended) return;
    if (g_sp.st == SP_ON) {
        if (target == g_sp.conn) { g_sp.last_want = now; return; }
        if (!target && now - g_sp.last_want < SPEECH_HOLD_MS) return;
        int conn = g_sp.conn;
        speech_voice_gate(conn, 0);                    /* FABNavi stops before 0x58 goes */
        if (!speech_issue(SP_REL, conn)) { alog("speech: release not sent"); g_sp.st = SP_ON; speech_released(0); }
        return;
    }
    if (!target || g_sp.tries >= SPEECH_TRIES || now - g_sp.retry_at < 0) return;
    if (!speech_issue(SP_REQ, target)) { g_sp.conn = target; speech_refused(now); }
}
/* ---------------- AA audio: media PCM on the music DSP (dra300) ----------------
 * Audio mode "AA" (aaaudio.on): the phone sends media as PCM (aring ch0),
 * aadsp (ring mode) streams it with the system sounds mixed in to a dra300 decoder, and an
 * audio connection of the CIC's own takes that decoder to the speakers. Unlike IBA (C4) the
 * amplifier does not clamp it: volume 0 is silent, full volume is as loud as the CIC's sources.
 * Preferred path: AUX-in 0x80 + decoder 3. "aadsp aux dec2" renames the AUX-in input "AUX1" to "DEC2" in
 * CicHighEceUsaSecond first, so 0x80 plays decoder 3, which no CIC player uses (idea from a
 * third-party CarPlay plugin, 2026.12.9). The name is put back when the display stops.
 * Fallback when that fails: 0x9A (eSRC_ES_HDD_1) + decoder 1, audible in the car
 * (car test) but shared with the CIC's own HDD player.
 * Per AA session: 1) aadsp aux dec2 (own process, may take seconds: never on the HMI thread),
 * 2) writer, 3) ~1.5 s later (decoder ours) the connection; at the session end the reverse.
 * Voice (0x58) and microphone (0x2E) connections stay as they are: navigation prompts and the
 * Assistant keep going through FABNavi. */
/* g_dra_mode (aaaudio.on, set by status_line) is declared above speech_apply() */
static int g_dsess_pid = 0, g_dsess_conn = 0, g_dsess_old = 0, g_dsess_path = 0;   /* path: 0 none, 1 0x80, 2 0x9A */
static int g_dspaux_pid = 0, g_dspaux_set = 0, g_dspaux_failed = 0;   /* set: AUX1 is DEC2 now */
static char g_dspaux_mode = 0;                                         /* 'd' dec2, 'a' aux1 running */
static long g_dsess_ms = 0, g_dspaux_ms = 0;
static unsigned short g_dsess_h = 0;
/* g_dsess_conn is the requested ID, retained for cleanup even after a timeout.
 * Only a matching callback or a positive table lookup confirms a route. */
enum MediaStatus { MEDIA_IDLE, MEDIA_PENDING, MEDIA_ACK, MEDIA_LISTED, MEDIA_REFUSED, MEDIA_UNKNOWN };
static volatile MediaStatus g_media_status = MEDIA_IDLE;
static volatile unsigned long g_media_since;
static int media_result(unsigned short h, int ok) {
    if (pthread_self() != g_iba_tid || h != g_dsess_h ||
        (g_media_status != MEDIA_PENDING && g_media_status != MEDIA_UNKNOWN)) return 0;
    g_media_status = ok ? MEDIA_ACK : MEDIA_REFUSED;
    alog_val(ok ? "dsp audio: confirmed conn" : "dsp audio: refused conn", g_dsess_conn);
    return 1;
}
static int media_request(int id) {
    typedef int (*Build)(void*, unsigned short, unsigned short);
    g_dsess_h = (unsigned short)iba_handle();
    g_dsess_conn = id;
    g_media_since = mono_ms();
    g_media_status = MEDIA_PENDING;
    int rc = ((Build)iba_a(0x08b9d308UL))(iba_cm(0x6c8), g_dsess_h, (unsigned short)id);
    if (!rc) {
        g_media_status = MEDIA_REFUSED;
        alog_val("dsp audio: request not sent", id);
    }
    return rc;
}
static bool media_check_due() {
    return g_media_status == MEDIA_PENDING && (unsigned long)mono_ms() - g_media_since >= 8000UL;
}
static void media_verify() {
    if (!media_check_due()) return;
    int listed = audio_listed(g_dsess_conn);
    alog_val("dsp audio: no ACK after 8s, listed", listed);
    g_media_status = listed == 1 ? MEDIA_LISTED : MEDIA_UNKNOWN;
}
/* CIC about to sleep and woken within seconds (as the CarPlay port, issue 17 there): our connection stays
 * listed (state 1, mute 0x12 beside it, later state 0) but the head unit has dropped it as its source, so
 * the picture comes back without sound. Seen here; renewed (remove + build) once the table is quiet. */
#define AUDIO_CONN_MUTE 0x12
#define RENEW_QUIET_MS  6000
static volatile int g_renew_seen; static volatile long g_renew_at;
static void audio_table_changed(void*, void*) {
    if (pthread_self() != g_iba_tid || !g_dsess_conn) return;
    unsigned state = 0;
    if (!g_renew_seen && audio_listed(g_dsess_conn, &state) == 1 && state && audio_listed(AUDIO_CONN_MUTE) == 1) {
        g_renew_seen = 1; alog("dsp audio: the CIC was about to sleep, our connection will be renewed");
    }
    if (g_renew_seen) g_renew_at = mono_ms();
    if (g_media_status == MEDIA_UNKNOWN && audio_listed(g_dsess_conn) == 1) {
        g_media_status = MEDIA_LISTED;
        alog_val("dsp audio: listed after timeout", g_dsess_conn);
    }
}
static bool media_confirmed() {
    return g_media_status == MEDIA_ACK || g_media_status == MEDIA_LISTED;
}

#define DRA_STALL_FLAG "/dev/shmem/aadra_stall"     /* aadsp ring: DSP stopped pulling, rebuild conn */
/* For the whole AA session, not only while the picture is shown: MENU (or any other car
 * screen) hid the picture and the music stopped with it (car test). As with Bluetooth
 * audio, AA media keeps playing in the car's menus until the session ends. */
static int dsess_want() { return g_aa_polling && g_dra_mode && g_iba_cm; }
/* If music was already flowing when AUX was first connected, try the same
 * fresh handle as after speech once. There is no speaker feedback. Never
 * interrupt a prompt, or take the route again after leaving AA. */
#define DRA_SIGNAL_FLAG "/dev/shmem/aadra_signal"
static volatile unsigned long g_start_route_ms;
static bool route_due(unsigned long start, unsigned long now) {
    return start && now - start >= 600UL;
}
static bool route_allowed(unsigned long age, bool shown, bool voice, bool writer, int conn) {
    return age <= 2500UL && shown && !voice && writer && conn == 0x80;
}
static int dsess_dirty() {
    if (media_check_due() || route_due(g_start_route_ms, mono_ms())) return 1;
    if (g_renew_seen && mono_ms() - g_renew_at > RENEW_QUIET_MS) return 1;
    return dsess_want() ? (!g_dsess_conn || g_dspaux_pid || file_exists(DRA_STALL_FLAG))
                        : (g_dsess_pid || g_dsess_conn || g_dsess_old || g_dspaux_pid || g_dspaux_set);
}
static unsigned short dsess_conn_id() { return g_dsess_path == 1 ? 0x80 : 0x9A; }
/* Remove + build our connection again (HMI thread). Car test: after the Assistant voice
 * (0x58) the music DSP stopped consuming; decoder restarts alone never recovered. At most one
 * rebuild per 3 s. */
static void dsess_rebuild(const char* why) {
    static long last = 0;
    typedef int (*Connection)(void*, unsigned short, unsigned short);
    unlink(DRA_STALL_FLAG);
    if (!g_dsess_conn || !g_iba_cm || (last && mono_ms() - last < 3000)) return;
    g_start_route_ms = 0;
    last = mono_ms();
    int rc = ((Connection)iba_a(0x08b9d460UL))(iba_cm(0x760), g_dsess_h, (unsigned short)g_dsess_conn);
    alog(why); alog_val("dsp audio: rebuild remove rc", rc);
    rc = media_request(g_dsess_conn);
    alog_val("dsp audio: rebuild build rc", rc); alog_val("dsp audio: handle", g_dsess_h);
}
/* HMI thread: retain ownership until a later tick reaps the child. */
static int g_dspaux_timed_out;
static int dspaux_poll() {
    if (g_dspaux_pid <= 0) return 0;
    int st = 0, r = waitpid(g_dspaux_pid, &st, WNOHANG);
    if (r < 0 && errno == EINTR) return -1;
    if (r == 0) {
        if (!g_dspaux_timed_out && (unsigned long)mono_ms() - (unsigned long)g_dspaux_ms >= 20000UL) {
            g_dspaux_timed_out = 1;
            int rc = kill(g_dspaux_pid, 9);
            alog_val("dsp audio: aux timeout, kill rc", rc);
        }
        return -1;
    }
    if (r < 0 && errno != ECHILD) return -1;
    g_dspaux_pid = 0;
    int code = r < 0 || (st & 0x7f) ? 255 : (st >> 8) & 0xff;
    alog_val(g_dspaux_mode == 'd' ? "dsp audio: aux dec2 exit code" : "dsp audio: aux aux1 exit code", code);
    if (g_dspaux_mode == 'd') { if (code == 0) g_dspaux_set = 1; else g_dspaux_failed = 1; }
    else g_dspaux_set = 0;              /* aux1 failed (7): AUX-in stays on DEC2 until the CIC restarts; never retried in a loop */
    g_dspaux_mode = 0;
    return 0;
}
static void dspaux_start(const char* mode) {
    if (g_dspaux_pid > 0) return;
    g_dspaux_timed_out = 0;
    mkdir(AAP_LOGDIR, 0755);
    g_dspaux_pid = spawnl(P_NOWAIT, AAP_AADSP, AAP_AADSP, "aux", mode, g_logs ? AAP_LOGDIR "/aadsp.log" : "", (char*)0);
    if (g_dspaux_pid < 0) g_dspaux_pid = 0;
    g_dspaux_ms = mono_ms(); g_dspaux_mode = g_dspaux_pid ? mode[0] : 0;
    if (!g_dspaux_pid) { if (mode[0] == 'd') g_dspaux_failed = 1; else g_dspaux_set = 0; }
    alog(mode[0] == 'd' ? "dsp audio: aux dec2" : "dsp audio: aux aux1"); alog_val("dsp audio: aux pid", g_dspaux_pid);
}
static volatile int g_dsess_reclaim = 0;   /* aux_thread: AA picture back -> take the speakers again */
static void dsess_apply() {
    media_verify();
    if (g_renew_seen) {
        unsigned state = 1;
        if (!dsess_want() || !g_dsess_conn) g_renew_seen = 0;
        else if (mono_ms() - g_renew_at > RENEW_QUIET_MS && g_live_disp && !g_speech_have && !speech_in_flight() &&
                 audio_listed(g_dsess_conn, &state) == 1 && !state && audio_listed(AUDIO_CONN_MUTE) == 0) {
            g_renew_seen = 0;
            dsess_rebuild("dsp audio: renew after the CIC woke up");
        } else if (mono_ms() - g_renew_at > 60000) {
            g_renew_seen = 0; alog("dsp audio: renew not needed (table never settled as after a wake-up)");
        }
    }
    typedef int (*Connection)(void*, unsigned short, unsigned short);
    /* AA shown again: ask for our connection again WITHOUT removing it first. Remove + build
       (dsess_rebuild) cut the music for a moment every time AA came back, also when nothing
       had taken the speakers (car test 2026-12-11). Build alone: no-op while it is still
       ours, takes the speakers back from radio/CD. rc logged to check that in the car. */
    if (!g_live_disp || g_speech_have || g_dsess_reclaim) g_start_route_ms = 0;
    if (g_dsess_reclaim) {
        g_dsess_reclaim = 0;
        if (dsess_want() && g_dsess_conn && g_iba_cm) {
            int rc = media_request(g_dsess_conn);
            alog("dsp audio: AA shown again -> build conn again (no remove)"); alog_val("dsp audio: reclaim build rc", rc);
        }
    }
    if (g_dsess_old > 0) { int st = 0; if (waitpid(g_dsess_old, &st, WNOHANG) != 0) g_dsess_old = 0; }
    if (g_dsess_pid > 0) { int st = 0; if (waitpid(g_dsess_pid, &st, WNOHANG) == g_dsess_pid) { alog_val("dsp audio: writer exited", st); g_dsess_pid = 0; } }
    if (dsess_want()) {
        if (g_dsess_conn && file_exists(DRA_STALL_FLAG)) dsess_rebuild("dsp audio: writer reports stall");
        if (!g_dsess_path) {                                 /* 1) choose the path */
            if (dspaux_poll() == -1) return;                 /* dec2 (or the last display's aux1) still running */
            if (g_dspaux_set) { g_dsess_path = 1; alog("dsp audio: path 0x80 + decoder 3"); }
            else if (g_dspaux_failed) { g_dsess_path = 2; alog("dsp audio: aux dec2 failed -> path 0x9A + decoder 1 (shared with the HDD player)"); }
            else if (!file_exists(AAP_AADSP)) { g_dsess_path = 2; alog("dsp audio: aadsp missing (reinstall)"); }
            else { dspaux_start("dec2"); return; }
        }
        if (!g_dsess_pid && !g_dsess_conn) {                 /* 2) writer */
            if (g_dsess_old || (g_dsess_ms && mono_ms() - g_dsess_ms < 3000)) return;   /* old writer still closing / retry pause */
            if (!file_exists(AAP_AADSP)) return;
            mkdir(AAP_LOGDIR, 0755);
            unlink(DRA_SIGNAL_FLAG);
            g_dsess_pid = spawnl(P_NOWAIT, AAP_AADSP, AAP_AADSP, "ring", g_dsess_path == 1 ? "3" : "1",
                                 g_logs ? AAP_LOGDIR "/aadsp.log" : "",
                                 voice_conn() == SPEECH_CONN_VOICE_ASN ? "mix-voice" : "", (char*)0);
            if (g_dsess_pid < 0) g_dsess_pid = 0;
            g_dsess_ms = mono_ms(); alog_val("dsp audio: writer pid", g_dsess_pid);
            return;
        }
        if (g_dsess_pid && !g_dsess_conn && mono_ms() - g_dsess_ms >= 1500) {   /* 3) connection */
            const bool early_music = file_exists(DRA_SIGNAL_FLAG);
            int rc = media_request(dsess_conn_id());
            /* Car 2026-12-16: the first build alone left the music silent until the first
               remove + build after a navigation prompt. Always refresh once, with or
               without music yet (a refresh over silence costs nothing). */
            if (route_allowed(0, g_live_disp, g_speech_have, g_dsess_pid > 0, g_dsess_conn)) {
                g_start_route_ms = mono_ms();
                alog(early_music ? "dsp audio: signal before initial AUX connection" : "dsp audio: initial AUX connection, refresh due");
            }
            alog_val("dsp audio: build conn", g_dsess_conn); alog_val("dsp audio: build rc", rc); alog_val("dsp audio: handle", g_dsess_h);
        }
        const unsigned long now = mono_ms();
        if (route_due(g_start_route_ms, now)) {
            const unsigned long age = now - g_start_route_ms;
            g_start_route_ms = 0;
            const bool voice = g_speech_have || (g_aa_speech_want && g_aa_speech_want());
            if (route_allowed(age, g_live_disp, voice, g_dsess_pid > 0, g_dsess_conn))
                dsess_rebuild("dsp audio: startup AUX refresh");
        }
        return;
    }
    g_start_route_ms = 0;
    if (g_dsess_conn && g_iba_cm) {
        int rc = ((Connection)iba_a(0x08b9d460UL))(iba_cm(0x760), g_dsess_h, (unsigned short)g_dsess_conn);
        alog_val("dsp audio: remove conn", g_dsess_conn); alog_val("dsp audio: remove rc", rc);
    }
    g_media_status = MEDIA_IDLE; g_dsess_conn = 0; g_dsess_path = 0;
    if (g_dsess_pid > 0) { kill(g_dsess_pid, 15 /* SIGTERM */); alog_val("dsp audio: stop writer", g_dsess_pid); g_dsess_old = g_dsess_pid; }
    g_dsess_pid = 0; g_dsess_ms = 0; g_dspaux_failed = 0;
    if (dspaux_poll() == -1) return;                         /* dec2 or aux1 still running */
    if (g_dspaux_set && !g_dsess_old) dspaux_start("aux1");  /* writer gone: AUX1 back */
}
static volatile int g_aux_stop = 0;
#include "aa_autoconnect.h"
#define AA_USB_NODE "/dev/io-usb/io-usb"
#define AA_AUTO_MARK AAP_DIR "/autostart.run"
#define AA_AUTO_RETRY AAP_DIR "/autostart.retry"
typedef int (*WatchFn)(int);
static WatchFn g_watch;
static fn_int g_idle_ms;
static volatile int g_auto_session, g_auto_shown, g_auto_ended, g_auto_reset;
static volatile unsigned g_recover_since, g_job_since;
/* Boot gate also for a manual Connect: a CIC still loading starves audio and video. */
static volatile int g_manual_wait, g_manual_go;
#define AA_BOOT_MAX_MS 120000u
static int connect_ready() {
    return !g_aa_polling && !g_user_off && !g_live_disp && !g_l1_shown &&
           !auto_busy_control() && (!g_aa_busy || !g_aa_busy()) && file_exists(AAP_LIB);
}
static void auto_clear_marks() {
    unlink(AA_AUTO_MARK); unlink(AA_AUTO_RETRY);
}
static void auto_end(int shown) {
    if (g_auto_session) auto_clear_marks();
    g_auto_shown = shown;
    ++g_auto_ended;
}
static bool connect_aa(bmw::PluginApp*, int);
static void aux_tick() {
    if (g_manual_go) {
        g_manual_go = 0;
        if (g_app && connect_ready()) { alog("manual Connect: CIC ready, starting"); connect_aa(g_app, 0); }
    }
    int token = g_aux_job_connect;
    if (token) {
        if (g_app && connect_ready() && (g_recover_n || file_exists(AAP_AUTO_ON)) &&
            (unsigned)mono_ms() - g_job_since < 20000u && file_exists(AA_USB_NODE) &&
            g_watch && g_watch(2) == token) {
            g_auto_session = 1;
            put_file(AA_AUTO_MARK, "1");
            if (g_recover_n) { --g_recover_n; alog_val("AA recovery, attempts left", g_recover_n); }
            else alog("autoconnect: USB stable");
            connect_aa(g_app, 1);
            if (!g_aa_polling) auto_end(0);
        }
        g_aux_job_connect = 0;
    }
    speech_apply();
    dsess_apply();
}
/* Like CP auto-open: arm a passive watcher, settle arrivals, bound retries.
 * Only aux_thread opens/closes the watcher. HMI checks the epoch at dispatch. */
static void load_lib() {
    static void* lib = 0;
    if (lib || !file_exists(AAP_LIB)) return;
    lib = dlopen(AAP_LIB, 2);
    if (lib) {
        g_idle_ms = (fn_int)dlsym(lib, "cicaa_idle_ms");
        g_watch = (WatchFn)dlsym(lib, "cicaa_watch");
    }
}
struct AutoWatch {
    AaAuto state;
    unsigned tick, usb_since;
    int watching, usb_up, ended, reset, blocked, checked;
    void init(unsigned now) {
        state.init(now); tick = now; usb_since = 0;
        watching = usb_up = blocked = checked = 0;
        ended = g_auto_ended; reset = g_auto_reset;
    }
    void close() {
        g_aux_job_connect = 0;
        if (watching) g_watch(0);
        watching = 0; state.reset_watch();
    }
    void poll(unsigned now) {
        if (now - tick < 1000) return;
        tick = now;
        if (!state.ready) {
            load_lib();
            int idle = g_idle_ms ? g_idle_ms() : -1;
            if (state.boot(now, idle) || now - state.start >= AA_BOOT_MAX_MS) {
                state.ready = 1;
                alog(idle < 0 ? "boot gate: timer fallback" : "boot gate: CPU settled");
            }
        }
        g_boot_ready = state.ready;
        if (g_manual_wait && g_boot_ready) {
            g_manual_wait = 0; g_manual_go = 1; iba_queue(TASK_AUX);
        }
        if (reset != g_auto_reset) {
            reset = g_auto_reset; blocked = state.paused = state.failures = 0;
            state.reset_watch();
        }
        if (ended != g_auto_ended) {
            ended = g_auto_ended;
            state.ended(now, g_auto_shown, g_auto_session, g_recover_n != 0);
            if (state.paused) alog("autoconnect: waiting for unplug or manual Connect");
        }
        if (g_aa_polling || g_user_off || g_aux_stop) {
            if (watching) close();
            return;
        }
        if (g_recover_n && now - g_recover_since >= 600000u) {
            g_recover_n = g_recover_hidden = 0; alog("AA recovery window expired");
        }
        if (blocked || (!g_recover_n && !file_exists(AAP_AUTO_ON))) { close(); return; }
        if (!checked) {
            checked = 1;
            if (file_exists(AA_AUTO_MARK)) {
                if (file_exists(AA_AUTO_RETRY)) {
                    blocked = 1; alog("autoconnect paused: two interrupted starts"); return;
                }
                put_file(AA_AUTO_RETRY, "1"); unlink(AA_AUTO_MARK);
                alog("autoconnect: retry after interrupted start");
            }
        }
        if (!file_exists(AA_USB_NODE)) { usb_up = 0; close(); return; }
        if (!usb_up) { usb_since = now; usb_up = 1; }
        if (now - usb_since < 2000u || !state.can_watch(now)) return;
        if (!g_watch) {
            load_lib();
            if (!g_watch) { state.observe(now, -1, false); alog("autoconnect: USB watch unavailable"); return; }
        }
        if (!state.ready && !g_recover_n) return;
        if (!connect_ready()) return;
        int token = g_watch(1);
        if (token == -2) { watching = 1; return; }
        if (token < 0) alog("autoconnect: USB watch failed");
        else watching = 1;
        if (!state.observe(now, token, g_recover_n != 0)) { g_aux_job_connect = 0; return; }
        if (g_aux_job_connect && now - g_job_since >= 20000u) {
            g_aux_job_connect = 0; state.paused = 1; alog("autoconnect: HMI timeout"); return;
        }
        if (!g_aux_job_connect) {
            g_job_since = now; g_aux_job_connect = token; iba_queue(TASK_AUX);
        }
    }
};
static volatile int g_ptt_state = 0;

static int g_aux_tid = 0, g_aux_tid_ok = 0;
static void* aux_thread(void*) {
    struct timespec t = {0, 100000000};
    long start = mono_ms(); AutoWatch watch; watch.init((unsigned)start); int disp = 0, shown_once = 0, reclaim_armed = 0;
    int find_pid = 0, find_done = 0;
    while (!g_aux_stop && g_app) {
        nanosleep(&t, 0);
        if (g_aux_stop) break;
        /* AA audio mode: the AUX1 heap search (1-1.5 s of /proc reads, car 2026-12-16) once
           at plugin start, read-only into a cache; "aux dec2" at AA start then only checks it. */
        if (!find_done && !g_aa_polling && mono_ms() - start >= 2000 && file_exists(AAP_AAUDIO_ON) && file_exists(AAP_AADSP)) {
            find_done = 1;
            find_pid = spawnl(P_NOWAIT, AAP_AADSP, AAP_AADSP, "aux", "find", g_logs ? AAP_LOGDIR "/aadsp.log" : "", (char*)0);
            if (find_pid < 0) find_pid = 0;
            alog_val("dsp audio: aux find pid", find_pid);
        } else if (g_aa_polling) find_done = 1;
        if (find_pid > 0) { int st = 0; if (waitpid(find_pid, &st, WNOHANG) == find_pid) { alog_val("dsp audio: aux find exit code", (st >> 8) & 0xff); find_pid = 0; } }
        int d = g_live_disp;
        if (d != disp) { disp = d; g_ptt_state = 0; if (g_aa_mic_hold) g_aa_mic_hold(d); }
        int want = speech_scope() && g_aa_speech_want ? g_aa_speech_want() : 0;
        /* AA picture back (not the first one of the session) in AA audio mode: another
           source (radio, CD...) may have taken the speakers meanwhile -> connection again. */
        if (d && !shown_once) shown_once = 1;
        else if (d && reclaim_armed && g_dra_mode) { g_dsess_reclaim = 1; reclaim_armed = 0; }
        if (!d && shown_once) reclaim_armed = 1;
        if (!g_aa_polling) shown_once = reclaim_armed = 0;
        if (want || !d || !g_aa_polling) g_ptt_at = 0;
        iba_queue((g_aux_job_connect || speech_needs_tick() || dsess_dirty() || g_dsess_reclaim) ? TASK_AUX : 0);
        watch.poll((unsigned)mono_ms());
    }
    watch.close();
    if (disp && g_aa_mic_hold) g_aa_mic_hold(0);
    return 0;
}

/* ---------------- automatic flow (start -> playing -> stop) ---------------- */
#include "auto_player.h"
static unsigned long g_auto_mtx[16];
static int g_auto_ready = 0, g_auto_shutdown = 1, g_auto_worker = 0, g_auto_joinable = 0, g_auto_tid = 0;
static int g_auto_command = 0, g_auto_need_tick = 0, g_auto_abort = 0;
static int g_auto_again = 0;             /* a tick asked for while the worker ran: it may just be ending */
static char g_auto_text[160];
static AutoPlayer g_auto_player;
static int auto_is_shutdown() {
    if (!g_auto_ready) return 1;
    pthread_mutex_lock(g_auto_mtx); int v = g_auto_shutdown; pthread_mutex_unlock(g_auto_mtx); return v;
}
static int auto_busy_control() {
    if (!g_auto_ready) return 0;
    pthread_mutex_lock(g_auto_mtx); int v = g_auto_worker; pthread_mutex_unlock(g_auto_mtx); return v;
}
static void auto_publish(const char* s) {
    pthread_mutex_lock(g_auto_mtx);
    int changed = !str_eq(g_auto_text, s);
    copy_str(g_auto_text, s, sizeof g_auto_text);
    pthread_mutex_unlock(g_auto_mtx);
    if (changed) alog(s);
}
static void auto_fail_control(const char* s) {
    pthread_mutex_lock(g_auto_mtx); g_auto_abort = 1; g_auto_need_tick = 0; g_auto_command = 0; pthread_mutex_unlock(g_auto_mtx);
    auto_publish(s);
}
static int auto_pending() {
    pthread_mutex_lock(g_iba_queue_mtx); int p = (g_iba_pending | g_deferred) & TASK_DISPLAY; pthread_mutex_unlock(g_iba_queue_mtx); return p;
}
struct NativeBackend {
    bmw::PluginApp* app;
    explicit NativeBackend(bmw::PluginApp* a) : app(a) {}
    IbaState& state() { return g_iba; }
    bool held() { return g_dsp_pid || g_l1_shown; }
    bool busy() { return held() || g_iba_suspended; }
    bool unlimited() { return true; }
    bool preflight(int) { if (!file_exists(AAP_LIVE)) { message("cicaalive not installed."); return false; } return true; }
    void select(int) {}
    void prepare() { iba_check(app); }
    bool restart() { iba_restart(); return g_iba.untouched() != 0; }
    void step(int stopping, long) { iba_do(app, stopping); }
    const char* last_message() { return g_iba_msg[0] ? g_iba_msg : "Could not complete the operation."; }
    void message(const char* s) {
        /* AA video on screen -> open our TerminalUI page (iDrive keys come to us). */
        if (str_eq(s, "Player started.")) { g_live_disp = 1; g_live_disp_ms = mono_ms(); alog("display ON"); aa_page_open(app); }
        else if (g_live_disp && (str_eq(s, "Stopped.") || str_eq(s, "Error; resources released.") || str_eq(s, "Stopping and releasing resources..."))) {
            g_live_disp = 0; alog("display OFF");
            if (g_live_user || g_opt_page) g_main_pending = 1;
            g_opt_page = 0;
        }
        auto_publish(s);
    }
    int helper_status() {
        if (!g_dsp_pid) return 2;
        int st = 0; int r = waitpid(g_dsp_pid, &st, WNOHANG); int error = r < 0 ? errno : 0;
        if (r == 0) return 0;
        if (r < 0 && error != ECHILD) return 0;
        g_dsp_pid = 0; alog_val("cicaalive exit", st);
        return r < 0 || st != 0 ? 2 : 1;
    }
};
static void auto_tick(bmw::PluginApp* app) {
    pthread_mutex_lock(g_auto_mtx);
    int command = g_auto_command; g_auto_command = 0; int abort = g_auto_abort;
    pthread_mutex_unlock(g_auto_mtx);
    NativeBackend b(app); long now = mono_ms();
    if (abort) { g_auto_player.phase = AUTO_BLOCKED; auto_publish("CIC not responding; restart the CIC."); }
    else {
        if (command == 1) g_auto_player.begin(b, 0, now);
        else if (command == 4) g_auto_player.stop(b, now);
        g_auto_player.tick(b, now);
    }
    if (g_hmi_show_tries >= 0 && !g_menu_hidden) hmi_show_back();
    cam_tick();
    aal1_tick();
    menu_hold(mono_ms());
    park_tick(app);
    pthread_mutex_lock(g_auto_mtx);
    /* Also keep ticking while the camera view is on (cam_tick() watches it) and while a
       park / unpark is pending. MENU parks in the focus handler itself (key_dispatch). */
    g_auto_need_tick = !g_auto_abort && (g_auto_player.active() || g_cam_view || g_main_pending || g_park_want != g_parked || g_park_drop || g_page_late_ms);
    pthread_mutex_unlock(g_auto_mtx);
}
static void* auto_worker(void*) {
    struct timespec pause = {0, 250000000}; long waiting = 0; int queue_failed = 0;
    for (;;) {
        pthread_mutex_lock(g_auto_mtx); int shutdown = g_auto_shutdown, need = g_auto_need_tick || g_auto_command; pthread_mutex_unlock(g_auto_mtx);
        int finish = shutdown;
        if (!shutdown && !need && !auto_pending()) finish = 1;
        if (!finish && auto_pending()) {
            if (!waiting) waiting = mono_ms();
            if ((unsigned long)(mono_ms() - waiting) > 15000UL) {
                pthread_mutex_lock(g_auto_mtx); g_auto_abort = 1; g_auto_need_tick = 0; g_auto_command = 0; pthread_mutex_unlock(g_auto_mtx);
                auto_publish("CIC not responding."); finish = 1;
            }
        } else if (!finish) {
            waiting = 0;
            if (!iba_queue(TASK_DISPLAY)) { if (++queue_failed >= 4) { auto_publish("Cannot communicate with the CIC."); finish = 1; } }
            else queue_failed = 0;
        }
        if (finish) {
            pthread_mutex_lock(g_auto_mtx);
            if (!g_auto_shutdown && (g_auto_command || g_auto_again)) { g_auto_again = 0; g_auto_abort = 0; g_auto_need_tick = 1; waiting = 0; queue_failed = 0; }
            else { g_auto_worker = 0; pthread_mutex_unlock(g_auto_mtx); return 0; }
            pthread_mutex_unlock(g_auto_mtx);
        } else nanosleep(&pause, 0);
    }
}
/* command 1 = start display, 4 = stop display */
static void auto_request(int command) {
    if (!g_auto_ready || auto_is_shutdown()) return;
    int previous = 0;
    pthread_mutex_lock(g_auto_mtx);
    if (g_auto_worker) {
        if (command == 4) { g_auto_command = 4; g_auto_abort = 0; }
        else if (!command) g_auto_again = 1;
        pthread_mutex_unlock(g_auto_mtx);
        return;
    }
    if (g_auto_joinable) { previous = g_auto_tid; g_auto_joinable = 0; }
    g_auto_worker = 1; g_auto_command = command; g_auto_need_tick = 1; g_auto_abort = 0; g_auto_again = 0;
    pthread_mutex_unlock(g_auto_mtx);
    if (previous) pthread_join(previous, 0);
    pthread_mutex_lock(g_auto_mtx);
    int rc = pthread_create(&g_auto_tid, 0, &auto_worker, 0);
    if (rc) { g_auto_worker = 0; g_auto_need_tick = 0; g_auto_command = 0; }
    else g_auto_joinable = 1;
    pthread_mutex_unlock(g_auto_mtx);
}
static void auto_runtime_init() {
    if (!g_auto_ready) g_auto_ready = pthread_mutex_init(g_auto_mtx, 0) == 0;
    if (!g_iba_queue_ready) g_iba_queue_ready = pthread_mutex_init(g_iba_queue_mtx, 0) == 0;
    if (!g_auto_ready || !g_iba_queue_ready) return;
    pthread_mutex_lock(g_iba_queue_mtx); g_deferred = 0; ++g_iba_epoch; if (!g_iba_epoch) ++g_iba_epoch; pthread_mutex_unlock(g_iba_queue_mtx);
    pthread_mutex_lock(g_auto_mtx); g_auto_shutdown = 0; g_auto_worker = 0; g_auto_command = 0; g_auto_need_tick = 0; g_auto_abort = 0; g_auto_again = 0; g_auto_text[0] = 0; pthread_mutex_unlock(g_auto_mtx);
    g_auto_player.reset();
}
static void auto_runtime_shutdown() {
    if (!g_auto_ready) return;
    pthread_mutex_lock(g_auto_mtx); g_auto_shutdown = 1; int tid = g_auto_joinable ? g_auto_tid : 0; g_auto_joinable = 0; pthread_mutex_unlock(g_auto_mtx);
    if (tid && tid != pthread_self()) pthread_join(tid, 0);
}

/* ======================= AA session ======================= */
/* The loader runs in its own process. On unload stop observing it without
 * interrupting a DSP write. Never launch another loader while one is pending. */
static int g_patch_pid;
static int patch_wait(int ticks) {
    while (!g_poll_quit) {
        int st = 0;
        int r = waitpid(g_patch_pid, &st, WNOHANG);
        if (r == g_patch_pid) { g_patch_pid = 0; return st; }
        if (r < 0 && errno != EINTR) {
            if (errno == ECHILD) g_patch_pid = 0;
            return -1;
        }
        if (!ticks--) break;
        struct timespec t = {0, 50000000};
        nanosleep(&t, 0);
    }
    alog_val("DSP patch: stopped waiting for pid", g_patch_pid);
    return -1;
}
static int dsp_patch_ensure() {
    if (g_patch_pid > 0) patch_wait(0);
    if (g_poll_quit || g_patch_pid > 0) return 0;
    if (g_dsp_stale) {   /* one try per stuck exit; not linked (5): "on" below links and reboots anyway */
        g_dsp_stale = 0;
        g_patch_pid = spawnl(P_NOWAIT, AAP_DSPLOAD, AAP_DSPLOAD, "reboot", AAP_DSP_IMG, (char*)0);
        if (g_patch_pid > 0) {
            int st = patch_wait(400);
            alog_val("dsp.stuck: DSP reboot status", st);
            if (st == 0) return 1;
            if (g_poll_quit || g_patch_pid > 0) return 0;
        } else alog("dsp.stuck: reboot spawn failed");
    }
    g_patch_pid = spawnl(P_NOWAIT, AAP_DSPLOAD, AAP_DSPLOAD, "linked", AAP_DSP_IMG, (char*)0);
    if (g_patch_pid > 0 && patch_wait(40) == 0) { alog("DSP patch already linked"); return 1; }
    if (g_poll_quit || g_patch_pid > 0) return 0;
    if (!file_exists(AAP_DSP_IMG)) { alog("DSP image missing (reinstall)"); return 0; }
    g_patch_pid = spawnl(P_NOWAIT, AAP_DSPLOAD, AAP_DSPLOAD, "on", AAP_DSP_IMG, (char*)0);
    if (g_patch_pid <= 0) { alog("DSP patch: spawn failed"); return 0; }
    int st = patch_wait(400);
    alog_val("DSP patch status", st);
    return st == 0;
}
static volatile unsigned* g_ring = 0;
/* 1 when libcicaa has published SPS/PPS (cfg_len > 0) for the running session.
 * 1.0 also waited for a NEW frame after the display stop. Android Auto sends no frame
 * while the screen does not change, so after OPTION/MENU -> Connect the picture often
 * did not come back until the map moved. cicaalive asks for an IDR when it attaches
 * (want_idr), and libcicaa now answers that request at once (input_drain). */
static int live_video_ready() {
    if (!g_ring) {
        int fd = shm_open("/cicaa_live", 0 /* O_RDONLY */);
        if (fd < 0) return 0;
        void* m = mmap(0, 4096, 0x100 /* QNX PROT_READ */, 1 /* MAP_SHARED */, fd, 0);
        close(fd);
        if (m == (void*)-1) return 0;
        g_ring = (volatile unsigned*)m;
    }
    /* ring_hdr: magic[0] size[1] wpos[2] rpos[3] reader_pid[4] want_idr[5] cfg_gen[6] cfg_len[7] frames_in[8] */
    if (g_ring[0] != 0x4c495631u) return 0;
    return g_ring[7] > 0;
}
/* CarPlay or Android Screen (CPPlugin) runs: the cicaalive on its video ring, as CPPlugin looks at ours. Both would use
 * the DSP, the layer and the USB port. Opened read-only, never created. */
static int other_plugin_live() {
    int fd = shm_open("/cpl_live", 0 /* O_RDONLY */);
    if (fd < 0) return 0;
    void* m = mmap(0, 4096, 0x100 /* QNX PROT_READ */, 1 /* MAP_SHARED */, fd, 0);
    close(fd);
    if (m == (void*)-1) return 0;
    const volatile unsigned* h = (const volatile unsigned*)m;
    int pid = h[0] == 0x4c495631u ? (int)h[4] : 0;     /* reader_pid; one left by a killed process: ESRCH */
    munmap(m, 4096);
    return pid > 0 && (kill(pid, 0) == 0 || errno != 3 /* ESRCH */) ? pid : 0;
}
/* Only show milestones. The technical messages stay in the logs. */
static const char* volatile g_status_key = "";
static void show_step(bmw::PluginApp* app, const char* key) {
    if (str_eq(g_status_key, key)) return;
    g_status_key = key;
    ui(app, MODEL_STATUS, key);
}
static bool status_prefix(const char* text, const char* prefix) {
    while (*prefix) if (*text++ != *prefix++) return false;
    return true;
}
static const char* startup_step(const char* aa, bool picture, bool music, bool display) {
    if (str_eq(aa, "AA: resetting the phone's USB")) return "Reconnecting phone";
    if (picture) return "AA connected 100%";
    if (display) return "Opening AA 90%";
    if (music) return "Preparing music 70%";
    if (str_eq(aa, "AA: session active") || status_prefix(aa, "AA: video ")) return "Preparing video 50%";
    if (str_eq(aa, "starting...")) return "Starting AA 10%";
    if (str_eq(aa, "Waiting for phone on USB...") || status_prefix(aa, "AA: connect the phone ("))
        return "Waiting for phone 20%";
    return "Connecting phone 30%";
}
static void aa_poll_body();
static void* aa_poll_thread(void*) {
    if (!g_poll_quit) aa_poll_body();
    return 0;
}
static void aa_poll_body() {
    bmw::PluginApp* app = g_app;
    char st[96];
    int live_req = 0;
    g_live_user = 1; keymap_load();
    if (g_auto_session && g_recover_hidden) { g_live_user = 0; g_focus_left = 1; }   /* reconnect in the background */
    alog("=== AA session ===");
    show_step(app, "Waiting for phone 20%");
    const unsigned long initial_flips = aal1_flips(); /* cumulative across reconnects */
    const int patch_ok = dsp_patch_ensure();
    bool picture = false; unsigned picture_ms = 0;
    while (app && !g_poll_quit) {
        struct timespec delay = {0, 50000000};
        for (int i = 0; i < 20 && !g_poll_quit; ++i) nanosleep(&delay, 0);
        if (g_poll_quit) break;
        if (!g_aa_busy()) break;
        if (!picture && g_l1_shown && aal1_flips() != initial_flips) {
            picture = true; picture_ms = (unsigned)mono_ms();
        }
        if (picture && g_auto_session && picture_ms && (unsigned)mono_ms() - picture_ms >= 10000u) {
            auto_clear_marks(); picture_ms = 0;
        }
        snap(g_aa_status(), st, sizeof st);
        if (!picture && (!patch_ok || (live_req && !g_live_disp && !auto_busy_control())))
            show_step(app, "Unable to show AA");
        else show_step(app, startup_step(st, picture, live_req && dsess_want(), g_live_disp || (g_dra_mode && media_confirmed())));
        int proj = g_aa_proj ? g_aa_proj() : 1;
        if (g_cam_resume && !live_req && !g_live_disp && !g_l1_shown) {
            g_cam_resume = 0; g_live_user = 1; g_focus_left = 0; alog("camera guard: AA display started again");
        }
        int want = g_live_user && proj;
        if (want && live_req && g_park_want) {                 /* fast switch: back */
            g_park_want = 0; alog("AA video -> show again (fast switch)"); auto_request(0);
        } else if (want && !live_req && live_video_ready()) {
            live_req = 1; alog("AA video -> start display"); auto_request(1);
        } else if (!want && live_req && proj && !g_park_want && g_live_disp) {
            g_park_want = 1; alog("user left AA -> hide only (fast switch)"); auto_request(0);
        } else if (!want && live_req && (!proj || !g_park_want)) {
            live_req = 0; if (g_park_want) g_park_drop = 1; g_park_want = 0; unlink(AAP_PARK_FLAG);
            alog(proj ? "user left AA -> stop display" : "AA exit -> stop display");
            auto_request(4);
        }
    }
    if (g_poll_quit) { g_aa_polling = 0; alog("AA poll thread: plugin unloading, stopped"); return; }   /* no UI: app is going */
    if (live_req) { if (g_park_want) g_park_drop = 1; g_park_want = 0; unlink(AAP_PARK_FLAG); alog("AA ended -> stop display"); auto_request(4); }
    int lost = g_aa_lost && g_aa_lost() && !g_user_off;
    if (lost && g_auto_session && picture_ms) picture = false; /* short flaps count as failed starts */
    if (lost) {
        if (picture || !g_auto_session) {
            g_recover_n = 2; g_recover_since = (unsigned)mono_ms(); g_recover_hidden = !live_req;
        }
        alog_val("session broke -> reconnect by itself, attempts left", g_recover_n);
    } else if (picture || !g_auto_session || g_user_off) {
        g_recover_n = 0; g_recover_hidden = 0;
    }
    if (!g_recover_n) g_recover_hidden = 0;
    auto_end(picture);
    snap(g_aa_status(), st, sizeof st);
    show_step(app, g_user_off ? "AA disconnected" : g_recover_n ? "Reconnecting phone" :
                   str_eq(st, "No phone") ? "Check the phone cable" :
                   str_eq(st, "Session ended") ? "AA disconnected" : "Unable to start AA");
    g_aa_polling = 0;
    status_line(app);                  /* Disconnect hidden again */
}
static void location_activate(bmw::PluginApp* app);
static void keys_install();
static bool onConnect(void* obj, const bmw::Parcel&) {
    g_aux_job_connect = 0; g_user_off = 0; g_recover_n = g_recover_hidden = 0;
    ++g_auto_reset; auto_clear_marks();
    bmw::PluginApp* app = static_cast<bmw::PluginApp*>(obj);
    if (!g_aa_polling && !g_boot_ready && !g_manual_wait) {   /* 2nd press while waiting: start now */
        g_manual_wait = 1; alog("manual Connect: waiting for the CIC to finish loading");
        show_step(app, "Waiting for the CIC...");
        return true;
    }
    g_manual_wait = 0;
    return connect_aa(app, 0);
}
static bool connect_aa(bmw::PluginApp* app, int automatic) {
    language_activate(app);
    status_line(app);
    location_activate(app);
    keys_install();
    if (g_aa_polling) {             /* AA running in background -> bring it back */
        g_live_user = 1;
        if (g_aa_proj && !g_aa_proj() && g_aa_project) g_aa_project();
        /* Start the display right here as well: if the poll thread's earlier request was
           dropped (worker still closing after a quick OPTION -> Connect), pressing Connect
           again now always brings AA back. auto_request() ignores it while busy. */
        if (!g_live_disp && live_video_ready()) auto_request(1);
        return true;
    }
    if (auto_busy_control() || g_l1_shown) {
        show_step(app, "Closing previous video, wait a few seconds");
        return true;
    }
    if (int other = other_plugin_live()) {
        alog_val("Connect refused: CarPlay or Android Screen runs, its cicaalive pid", other);
        show_step(app, "Disconnect CarPlay / Android Screen first");
        return true;
    }
    if (!poll_join()) { show_step(app, "Unable to start AA"); return true; }
    show_step(app, "Starting AA 10%");
    if (!g_aa_start) {
        if (!file_exists(AAP_LIB)) { show_step(app, "Unable to start AA"); return true; }
        void* h = dlopen(AAP_LIB, 2 /* RTLD_NOW */);
        if (!h) { show_step(app, "Unable to start AA"); return true; }
        g_aa_start = (fn_int)dlsym(h, "cicaa_start");
        g_aa_busy = (fn_int)dlsym(h, "cicaa_busy");
        g_aa_status = (fn_str)dlsym(h, "cicaa_status");
        g_aa_result = (fn_str)dlsym(h, "cicaa_result");
        g_aa_input = (fn_input)dlsym(h, "cicaa_input");
        g_aa_proj = (fn_int)dlsym(h, "cicaa_projection");
        g_aa_project = (fn_void)dlsym(h, "cicaa_project");
        g_aa_mic_hold = (fn_vint)dlsym(h, "cicaa_mic_hold");          /* optional: microphone */
        g_aa_speech_want = (fn_int)dlsym(h, "cicaa_speech_want");
        g_aa_voice_conn = (fn_vint)dlsym(h, "cicaa_voice_connection");  /* optional: FABNavi only under 0x58 */
        if (g_aa_voice_conn) g_aa_voice_conn(0);                         /* arms the gate before the first prompt */
        g_aa_mic_conn = (fn_vint)dlsym(h, "cicaa_mic_connection");
        if (g_aa_mic_conn) g_aa_mic_conn(0);
        g_aa_lost = (fn_int)dlsym(h, "cicaa_lost");
        if (!(g_aa_start && g_aa_busy && g_aa_status && g_aa_result)) { g_aa_start = 0; show_step(app, "Unable to start AA"); return true; }
    }
    if (g_logs) mkdir(AAP_LOGDIR, 0755);
    g_auto_session = automatic;
    int rc = g_aa_start();
    if (rc != 0) { show_step(app, "Unable to start AA"); return true; }
    g_aa_polling = 1; g_poll_quit = 0;
    if (pthread_create(&g_poll_tid, 0, aa_poll_thread, 0) != 0) { g_aa_polling = 0; show_step(app, "Unable to start AA"); return true; }
    g_poll_joinable = 1;
    status_line(app);                  /* Disconnect shown */
    return true;
}
static void status_line(bmw::PluginApp* app) {
    g_dra_mode = file_exists(AAP_AAUDIO_ON);
    g_iba_keep_audio = 0;               /* IBA C4 always released: AA media plays on the music DSP */
    ui(app, MODEL_BTN_FIRST, "Connect");
    ui(app, MODEL_BTN_FIRST + 1, "Disconnect");
    ui(app, MODEL_BTN_FIRST + 3, "AA Audio");
    ui(app, MODEL_BTN_FIRST + 4, "Logging");
    ui(app, MODEL_BTN_FIRST + 5, "Autoconnect");
    {   /* Disconnect only while AA is connected. RHMI component property 3 = visible. */
        UiGuard g;
        app->updateModel(MODEL_AUDIO_ON, g_dra_mode != 0);
        app->updateModel(MODEL_LOGS_ON, g_logs != 0);
        app->updateModel(MODEL_AUTO_ON, file_exists(AAP_AUTO_ON) != 0);
        bmw::Parcel visible(g_aa_polling != 0);
        app->setProperty(BTN_DISCONNECT, 3, visible);
    }
    ui(app, MODEL_STATUS, g_status_key);
}
static void language_activate(bmw::PluginApp* app);
static bool onPageFocus(void* obj, const KeyMap&) {
    bmw::PluginApp* app = static_cast<bmw::PluginApp*>(obj);
    language_activate(app);
    status_line(app);
    return false;
}
/* Disconnect: ask libcicaa to end the AA session properly (ByeByeRequest). The phone
 * closes AA, the poll thread sees the session end and stops the display. A later
 * Connect works without re-plugging the cable (libcicaa V59/V60). */
static bool onDisconnect(void*, const bmw::Parcel&) {
    if (g_aa_busy && g_aa_busy() && g_aa_input) { g_aa_input(CICAA_IN_BYEBYE, 0, 0); alog("Disconnect pressed"); }
    return true;
}
/* The Disconnect button (not Switch Audio, which also ends the session): no autoconnect
 * until Connect is pressed again. */
static bool onDisconnectButton(void* obj, const bmw::Parcel& p) { g_user_off = 1; g_aux_job_connect = 0; g_recover_n = g_recover_hidden = 0; return onDisconnect(obj, p); }
/* Switch Audio: BT Audio <-> AA Audio (aaaudio.on: PCM on the music DSP, see dsess_apply).
 * The media channel is only announced at service discovery, so a running session is ended
 * (like Disconnect); the next Connect uses the new mode. */
static bool onSwitchAudio(void* obj, const bmw::Parcel& p) {
    if (file_exists(AAP_AAUDIO_ON)) unlink(AAP_AAUDIO_ON);
    else { int f = open(AAP_AAUDIO_ON, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f >= 0) close(f); }
    status_line(static_cast<bmw::PluginApp*>(obj));
    return onDisconnect(obj, p);
}
/* Autoconnect on/off (autoconnect.on, default off). */
static bool onAuto(void* obj, const bmw::Parcel&) {
    ++g_auto_reset; g_aux_job_connect = 0; auto_clear_marks();
    if (file_exists(AAP_AUTO_ON)) { unlink(AAP_AUTO_ON); g_recover_n = 0; }
    else { int f = open(AAP_AUTO_ON, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f >= 0) close(f); g_user_off = 0; }
    status_line(static_cast<bmw::PluginApp*>(obj));
    return true;
}
/* Logs at most ~4 MB each (as the CarPlay port): at plugin start a bigger one becomes <name>.old,
 * replacing the previous .old. One cicaalive session wrote 3.8 MB. */
static void logs_cap() {
    static const char* const kLogs[] = {AAP_LOGDIR "/plugin.log", AAP_LOGDIR "/cicaa.log",
                                        AAP_LOGDIR "/cicaalive.log", AAP_LOGDIR "/aadsp.log"};
    for (unsigned i = 0; i < sizeof kLogs / sizeof kLogs[0]; ++i) {
        int f = open(kLogs[i], O_RDONLY);
        if (f < 0) continue;
        off_t n = lseek(f, 0, SEEK_END); close(f);
        if (n <= 4L * 1024 * 1024) continue;
        char old[96]; unsigned k = put_str(old, 0, kLogs[i]); k = put_str(old, k, ".old"); old[k] = 0;
        rename(kLogs[i], old);
    }
}
static bool onLogs(void* obj, const bmw::Parcel&) {
    bmw::PluginApp* app = static_cast<bmw::PluginApp*>(obj);
    if (g_logs) { unlink(AAP_LOGS_ON); g_logs = file_exists(AAP_LOGS_ON); aal1_logs = g_logs; }
    else {
        mkdir(AAP_LOGDIR, 0755);
        int f = open(AAP_LOGS_ON, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (f >= 0) { close(f); g_logs = 1; aal1_logs = 1; alog("=== logs ON, AAPlugin " AAP_VERSION " ==="); }
    }
    status_line(app);
    return true;
}

/* ======================= CIC position -> phone ======================= */
/* AAPlugin.xml: <raDataRequestModel id="230" modelType="vehicle.location" />. The names
 * are the RHMI ones of this HmiMain (CLocationProvider; others: vehicle.speed,
 * vehicle.acceleration, vehicle.mileage_in_km, vehicle.tankrange, mmi.units, ...). The
 * value arrives as a wide string "lat,lon" in CIC units (2^32 = 360 degrees), about once
 * per second, also in an underground car park (dead reckoning), "0,0" right after a CIC
 * start. Like the Today/PIM apps: handler registered at create, the update activated
 * on Connect.
 * The PluginApp/Parcel/BasicString<ushort> functions are looked up with dlsym, exactly
 * as in the build tested in the car: if a firmware lacks one of them the plugin still
 * loads and only the position forwarding is off. */
enum { DATA_LOCATION = 230, DATA_LANGUAGE = 231 };
typedef void (*AddDataUpdateHandler)(bmw::PluginApp*, unsigned, const Handler&);
typedef void (*ActivateDataUpdate)(bmw::PluginApp*, unsigned, bool);
typedef bool (*ReadWString)(const bmw::Parcel*, void*);
typedef bool (*ReadUInt32)(const bmw::Parcel*, unsigned*);
typedef void (*WStringFn)(void*);
typedef const unsigned short* (*WStringCStr)(const void*);
static struct { ActivateDataUpdate activate; ReadWString read; WStringFn ctor, dtor; WStringCStr c_str; int ok; } g_vd;
static unsigned g_gps_n = 0;
static ReadUInt32 g_lang_u32;
static int g_lang_ok, g_lang_act;
static long g_gps_log_ms = 0;
static int parse_int(const char** p, int* v) {
    const char* s = *p; int neg = 0, any = 0; unsigned u = 0;
    if (*s == '-') { neg = 1; ++s; }
    while (*s >= '0' && *s <= '9') { u = u * 10 + (unsigned)(*s++ - '0'); any = 1; }
    *v = neg ? -(int)u : (int)u; *p = s; return any;
}
static bool onLocation(void*, const bmw::Parcel& parcel) {
    unsigned ws[4] = {0, 0, 0, 0};          /* bmw::BasicString<unsigned short> (one pointer) */
    char text[64]; unsigned n = 0;
    ++g_gps_n;
    g_vd.ctor(ws);
    const unsigned short* w = g_vd.read(&parcel, ws) ? g_vd.c_str(ws) : 0;
    for (; w && w[n] && n + 1 < sizeof text; ++n) text[n] = (char)w[n];
    text[n] = 0;
    g_vd.dtor(ws);
    if (g_logs && (unsigned long)(mono_ms() - g_gps_log_ms) >= 1000UL) {
        char b[96]; unsigned k = put_str(b, 0, "GPS n="); k = put_int(b, k, (int)g_gps_n);
        k = put_str(b, k, " "); k = put_str(b, k, w ? text : "(read failed)"); b[k] = 0;
        alog(b); g_gps_log_ms = mono_ms();
    }
    const char* p = text; int lat, lon;
    if (!w || !parse_int(&p, &lat) || *p++ != ',' || !parse_int(&p, &lon)) return true;
    if (!lat && !lon) return true;           /* no position yet (right after a CIC start) */
    if (g_aa_input && g_aa_busy && g_aa_busy()) g_aa_input(CICAA_IN_LOCATION, lat, lon);
    return true;
}
/* RHMI data model mmi.language (raDataRequestModel 231): the CIC system language, read
 * without HmiMain addresses, so it works on every profile (approach from PR #38 by 0lfu).
 * Sent as a UInt32 (a number as wide string is accepted too); see aap_lang_from_cic().
 * Activated when the page opens and on Connect; a change relabels the page. */
static bool onLanguage(void* obj, const bmw::Parcel& parcel) {
    unsigned v = 0; int ok = 0;
    if (g_lang_u32 && g_lang_u32(&parcel, &v)) ok = 1;
    else if (g_vd.ok) {
        unsigned ws[4] = {0, 0, 0, 0};
        char text[16]; unsigned n = 0;
        g_vd.ctor(ws);
        const unsigned short* w = g_vd.read(&parcel, ws) ? g_vd.c_str(ws) : 0;
        for (; w && w[n] && n + 1 < sizeof text; ++n) text[n] = (char)w[n];
        text[n] = 0;
        g_vd.dtor(ws);
        const char* p = text; int iv = 0;
        if (w && parse_int(&p, &iv) && iv > 0) { v = (unsigned)iv; ok = 1; }
    }
    if (!ok) { alog("CIC language: unreadable mmi.language update"); return true; }
    if ((int)v != g_lang_raw) {
        g_lang_raw = (int)v;
        alog_val("CIC language (mmi.language)", (int)v);
        int l = aap_lang_from_cic((int)v);
#ifdef AAP_TEXT_SIZE
        if (l != AAP_EN && !aap_load_texts()) alog("Translations unavailable, using English");
#endif
        if (l != g_lang) { g_lang = l; if (obj) status_line(static_cast<bmw::PluginApp*>(obj)); }
    }
    return true;
}
static void location_init(bmw::PluginApp* app) {
    void* self = dlopen(0, 2);
    AddDataUpdateHandler add = 0;
    if (self) {
        add = (AddDataUpdateHandler)dlsym(self, "_ZN3bmw9PluginApp20addDataUpdateHandlerEjRKNS_8DelegateIbRKNS_6ParcelEvvvEE");
        g_vd.activate = (ActivateDataUpdate)dlsym(self, "_ZN3bmw9PluginApp18activateDataUpdateEjb");
        g_vd.read = (ReadWString)dlsym(self, "_ZNK3bmw6Parcel11readWStringERNS_11BasicStringItEE");
        g_vd.ctor = (WStringFn)dlsym(self, "_ZN3bmw11BasicStringItEC1Ev");
        g_vd.dtor = (WStringFn)dlsym(self, "_ZN3bmw11BasicStringItED1Ev");
        g_vd.c_str = (WStringCStr)dlsym(self, "_ZNK3bmw11BasicStringItE5c_strEv");
        g_lang_u32 = (ReadUInt32)dlsym(self, "_ZNK3bmw6Parcel10readUInt32ERj");
    }
    if (add && g_vd.activate && g_vd.read && g_vd.ctor && g_vd.dtor && g_vd.c_str) {
        Handler h; h.object = app; h.stub = &onLocation;
        add(app, DATA_LOCATION, h);
        g_vd.ok = 1;
    }
    if (add && g_vd.activate && (g_lang_u32 || g_vd.ok)) {
        Handler hl; hl.object = app; hl.stub = &onLanguage;
        add(app, DATA_LANGUAGE, hl);
        g_lang_ok = 1;
    }
    alog_val("GPS data update", g_vd.ok);
    alog_val("CIC language data update", g_lang_ok);
}
static void location_activate(bmw::PluginApp* app) {
    if (g_vd.ok) g_vd.activate(app, DATA_LOCATION, true);
}
static void language_activate(bmw::PluginApp* app) {
    if (g_lang_ok && app && !g_lang_act) { g_lang_act = 1; g_vd.activate(app, DATA_LANGUAGE, true); }
}

/* ======================= steering-wheel / panel skip keys -> phone ======================= */
/* In AA Audio mode the music comes from the phone over USB, but the CIC sends the skip
 * keys to its own active entertainment source: they never reach the plugin (TerminalUI
 * only gets the controller). HmiMain exports the proxy classes by name, so the plugin
 * replaces one entry of their vtables (in HmiMain's writable data, no code is patched):
 *   CPxyControlElementsMFL::CSearchSwitch1   steering-wheel search keys
 *   CPxyCECenterStack::CPushButtonSkip       |<< >>| under the CD/DVD slot
 * vtable[8] is the message handler (this, msg). The hook calls the original first (the
 * CIC behaves exactly as before), then reads the key state with the class getter
 * (this, int*): 1 / 2 = pressed, 0 = released, every state arrives twice.
 * Steering wheel: 1 = next, 2 = previous. Panel: 1 = previous, 2 = next.
 * Only in AA Audio mode and while a session runs, the state goes to the phone as media
 * key 87 NEXT / 88 PREVIOUS (down, then up on release); duplicates are dropped. In BT
 * Audio mode nothing is sent: the CIC's Bluetooth source gets the keys as always.
 * Safety: installed at the first Connect (not at create, so a mistake cannot cause a
 * boot loop), only if the vtable entry and the first 12 bytes of the getter match the
 * running HmiMain (addresses written for 9283417A, translated by iba_a() for the other
 * known builds); restored in aap_destroy. */
typedef int (*MsgHandler)(void*, void*);
typedef void (*KeyGetter)(void*, int*);
static const unsigned long kKeyGetterSig[3] = {0x2f962f86UL, 0x2fe62fc6UL, 0xc70e4f22UL};
struct KeyHook {
    const char* vtable; unsigned long orig, getter; MsgHandler hook;
    unsigned long* slot; const char* tag;
};
static int key_hook_mfl(void*, void*);
static int key_hook_panel(void*, void*);
static KeyHook g_kh[2] = {
    {"_ZTVN22CPxyControlElementsMFL14CSearchSwitch1E", 0x08ba0bb0UL, 0x08ba0b60UL, &key_hook_mfl, 0, "KEY mfl"},
    {"_ZTVN17CPxyCECenterStack15CPushButtonSkipE", 0x08b935dcUL, 0x08b9358cUL, &key_hook_panel, 0, "KEY panel"},
};
static int g_keys_tried = 0, g_key_held = 0;
static void key_forward(int v) {
    if (!g_dra_mode || !g_aa_input || !g_aa_busy || !g_aa_busy()) return;
    int code = v == 1 ? 87 : v == 2 ? 88 : 0;             /* KEYCODE_MEDIA_NEXT / _PREVIOUS */
    if (!code) {                                           /* released */
        if (v == 0 && g_key_held) { g_aa_input(CICAA_IN_KEY, g_key_held, 0); g_key_held = 0; }
        return;
    }
    if (code == g_key_held) return;                        /* repeated state */
    if (g_key_held) g_aa_input(CICAA_IN_KEY, g_key_held, 0);
    g_aa_input(CICAA_IN_KEY, code, 1);
    g_key_held = code;
}
static int key_hook(int which, void* self, void* msg) {
    int rc = ((MsgHandler)g_kh[which].orig)(self, msg);   /* CIC first, unchanged */
    int v = -1;
    ((KeyGetter)g_kh[which].getter)(self, &v);
    alog_val(g_kh[which].tag, v);
    if (which == 1 && (v == 1 || v == 2)) v = 3 - v;      /* panel: 1 = previous, 2 = next */
    key_forward(v);
    return rc;
}
static int key_hook_mfl(void* self, void* msg) { return key_hook(0, self, msg); }
static int key_hook_panel(void* self, void* msg) { return key_hook(1, self, msg); }
/* Steering-wheel voice button (CPxyControlElementsMFL::CPTTButton1) -> Google Assistant
 * (AA keycode 84) while the AA picture is shown; otherwise BMW voice control as usual.
 * Its message handler (vtable slot 6) is generated code: on a status message (op 12) it
 * calls valid(this,0), decode(msg, this+124, 3), valid(this,1) and notifies two listener
 * lists. For AA we do the same but skip the notification, so BMW voice control does not
 * start. The helper addresses are read from the handler's own calls (checked by code
 * signature), so no per-build address is needed. Each press reaches three proxy instances:
 * only the first change of the value sends the key. Car test: C16A. */
typedef void (*PttValid)(void*, int);
typedef int (*PttDecode)(void*, void*, int);
static unsigned long* g_ptt_slot = 0;
static unsigned long g_ptt_orig = 0, g_ptt_valid = 0, g_ptt_dec = 0;
/* Resolve the five SH4 calls by their arguments, not a firmware-specific
 * hash or fixed literal addresses. Reject ambiguous or incomplete handlers. */
static bool ptt_resolve(const unsigned short* code, unsigned base, unsigned& valid, unsigned& decode) {
    // Build 84 loads the three large member offsets from a literal pool.
    // Check the status branch, call sites, offsets and all five destinations.
    if (base == 0x088a72bcU) {
        static const unsigned short status[] = {
            0xd11c,0x0103,0xe500,0x6483,0x912d,0x6593,0x351c,0xd11a,0x0103,0xe603,
            0x2008,0x8d1f,0xe000,0x6493,0xd117,0x0103,0xe501,0x9121,0x6493,0x341c,
            0xd115,0x0103,0x6593,0x911c,0x6493,0x341c,0xd113,0x0103,0x6593
        };
        if (code[0x3a/2] != 0x880c || code[0x3c/2] != 0x8906 ||
            code[0xb2/2] != 0x1b4 || code[0xb4/2] != 0x120 || code[0xb6/2] != 0x174) return false;
        for (unsigned j = 0; j < sizeof(status)/sizeof(status[0]); ++j)
            if (code[0x4c/2+j] != status[j]) return false;
        static const unsigned sites[] = {0x4c,0x5a,0x68,0x74,0x80};
        static const unsigned targets[] = {0x089e6890,0x088a78f4,0x089e6890,0x08863198,0x08863198};
        for (unsigned j = 0; j < 5; ++j) {
            const unsigned short* w = code + 0xc0/2 + j*2;
            if (base + sites[j] + 6 + w[0] + ((unsigned)w[1] << 16) != targets[j]) return false;
        }
        valid = targets[0]; decode = targets[1]; return true;
    }
    static const unsigned short pattern[] = {
        0xd000,0x0003,0xe500,0x6483,0x6593,0x757c,0xd000,0x0003,0xe603,
        0x2008,0x8d00,0xe000,0x6493,0xd000,0x0003,0xe501,0x6493,0x7450,
        0xd000,0x0003,0x6593,0x6493,0x7470,0xd000,0x0003,0x6593
    };
    unsigned status_target = 0; bool found = false;
    for (unsigned i = 0; i + 26 <= 128; ++i) {
        if (code[i] == 0x880c && (code[i+1] & 0xff00) == 0x8900 &&
            i + 3 + (signed char)code[i+1] < 128) {
            status_target = i + 3 + (signed char)code[i+1];
            continue;
        }
        if (!status_target || i != status_target || (code[i] >> 12) != 13) continue;
        unsigned targets[5], n = 0, j;
        for (j = 0; j < 26; ++j) {
            unsigned op = code[i+j];
            if (pattern[j] == 0xd000) {
                if ((op >> 12) != 13 || code[i+j+1] != (3 | (op & 0xf00))) break;
                unsigned pc = base + 2*(i+j);
                unsigned lit = ((pc + 4) & ~3u) + 4*(op & 255);
                if (lit < base + 2*(i+26) || lit - base > 508) break;
                const unsigned short* w = code + (lit-base)/2;
                unsigned dest = pc + 6 + w[0] + ((unsigned)w[1] << 16);
                if ((dest & 1) || dest < 0x08040000u || dest >= 0x09200000u) break;
                targets[n++] = dest;
                ++j;
            } else if (j == 10 ? (op & 0xff00) != 0x8d00 : op != pattern[j]) break;
        }
        if (j != 26 || n != 5 || targets[0] != targets[2] || targets[3] != targets[4] ||
            targets[0] == targets[1] || targets[0] == targets[3] || targets[1] == targets[3]) continue;
        if (found) return false;
        valid = targets[0]; decode = targets[1]; found = true;
    }
    return found;
}
static int ptt_hook(void* self, void* msg) {
    if (((unsigned char*)msg)[8] != 12 || !g_live_disp || !g_aa_input || !g_aa_busy || !g_aa_busy())
        return ((MsgHandler)g_ptt_orig)(self, msg);
    ((PttValid)g_ptt_valid)(self, 0);
    char* value = (char*)self + (g_ptt_orig == 0x088a72bcUL ? 0x1b4 : 124);
    if (!((PttDecode)g_ptt_dec)(msg, value, 3)) return 0;
    ((PttValid)g_ptt_valid)(self, 1);
    int v = *(int*)value, prev = g_ptt_state;
    g_ptt_state = v;
    if (v == 1 && prev != 1) {                         /* 1 = pressed, 0 = released */
        if (g_aa_speech_want && !g_aa_speech_want()) {
            g_ptt_at = (unsigned long)mono_ms();
            iba_queue(TASK_AUX);
            alog("speech: PTT early mic 0x2E");
        }
        g_aa_input(CICAA_IN_KEY, 84, 1); g_aa_input(CICAA_IN_KEY, 84, 0);
        alog("PTT -> Google Assistant");
    }
    return 1;
}
static void ptt_install(void* self) {
    unsigned long* vt = self ? (unsigned long*)dlsym(self, "_ZTVN22CPxyControlElementsMFL11CPTTButton1E") : 0;
    unsigned long* slot = vt ? vt + 8 : 0;
    unsigned long fn = slot ? *slot : 0;
    unsigned valid = 0, dec = 0;
    int ok = fn >= 0x08040000UL && fn <= 0x091ffe00UL && !(fn & 1) &&
             (iba_b0909() == (fn == 0x088a72bcUL)) &&
             ptt_resolve((const unsigned short*)fn, fn, valid, dec);
    if (ok) { g_ptt_orig = fn; g_ptt_valid = valid; g_ptt_dec = dec; g_ptt_slot = slot; *slot = (unsigned long)&ptt_hook; }
    alog_val("keys voice button hook", ok);
}

/* ---- TerminalUI hardkeys, as the CarPlay port's (cpl_hmi.cpp + tui_key_scan.h, with its author's agreement):
 *      MENU -> AA Home, OPTION -> plugin page (AA hidden), NAV -> AA Maps, CD/MEDIA -> AA media, TEL -> AA phone ----
 * Resolved at run time with no per-build address table: _ZTV23CTerminalUIInputHandler word 5 is
 * CTerminalUIInputHandler::handleKeyCode(this, key, pressed, long, steps), checked by its code shape;
 * CHmiApplicationManager::getInstance() is found in CHmiMainMenuL6::controllerEvent. If the handler check fails
 * nothing is hooked; without the application manager MENU and OPTION stay stock (never stranded without a CIC
 * Home). Only while AA is on screen and no camera view: otherwise every key goes to HmiMain. RADIO stays stock. */
#include "tui_key_scan.h"
static const char kTuiKeyVtable[] = "_ZTV23CTerminalUIInputHandler";
static const char kMainMenuCtrlEv[] = "_ZN14CHmiMainMenuL615controllerEventEPK9CHmiEvent";
static const char kAppMgrVtable[] = "_ZTV22CHmiApplicationManager";
enum { CIC_KEY_MENU = 1, CIC_KEY_OPTION = 3, CIC_KEY_MEDIA = 4, CIC_KEY_TEL = 6, CIC_KEY_NAV = 7, CIC_APP_MAINMENU = 15 };
enum { AA_KEY_HOME = 3, AA_KEY_CALL = 5, AA_KEY_MEDIA = 65537, AA_KEY_NAVIGATION = 65538 };
typedef int (*HkKeyFn)(void*, unsigned, int, int, int*);
static unsigned long g_tk_orig = 0, * g_tk_slot = 0, g_tk_get_appmgr = 0, g_tk_appmgr_vptr = 0;
static int g_tk_appmgr_ok = 0, g_home_held = 0, g_menu_swallowed = 0, g_opt_held = 0;
static unsigned g_ui_key_held = 0;       /* held: 1 NAV, 2 MEDIA, 4 TEL */
static int tui_code_ptr(unsigned long a) {
#ifdef __SH__
    if (a & 1UL) return 0;
#endif
    return a >= 0x08000000UL && a < 0x0a000000UL;
}
static int aa_key(int code, int down) {
    if (!g_aa_input || !g_aa_busy || !g_aa_busy()) return -1;
    return g_aa_input(CICAA_IN_KEY, code, down);
}
static void tui_keys_release(const char* why) {
    if (g_home_held) { g_home_held = 0; aa_key(AA_KEY_HOME, 0); alog(why); }
    if (g_ui_key_held & 1u) aa_key(AA_KEY_NAVIGATION, 0);
    if (g_ui_key_held & 2u) aa_key(AA_KEY_MEDIA, 0);
    if (g_ui_key_held & 4u) aa_key(AA_KEY_CALL, 0);
    g_menu_swallowed = 0; g_opt_held = 0; g_ui_key_held = 0;
}
static int hk_key_hook(void* self, unsigned key, int pressed, int is_long, int* steps) {
    unsigned k = key & 0xffffu;
    int active = g_live_disp && !g_cam_view;
    if (k == CIC_KEY_MENU && pressed && g_cam_view && !g_cam_menu) { g_cam_menu = 1; alog("KEY menu during the camera / PDC view"); }
    if (k == CIC_KEY_MENU && g_tk_appmgr_ok) {
        if (pressed) {
            if (active) {
                g_menu_swallowed = 1;
                if (!g_home_held) {
                    int rc = aa_key(AA_KEY_HOME, 1);
                    if (rc == 0) { g_home_held = 1; alog("KEY menu -> AA Home down"); } else alog_val("KEY menu down not taken, rc", rc);
                }
                return 1;
            }
        } else if (g_home_held || g_menu_swallowed) {
            int was = g_home_held;
            g_home_held = 0; g_menu_swallowed = 0;
            if (was) alog_val("KEY menu -> AA Home up, rc", aa_key(AA_KEY_HOME, 0));
            return 1;
        }
    } else if (k == CIC_KEY_OPTION) {
        /* OPTION: back to the plugin's own page (user 2026-12-16), not the CIC main menu: the picture is only hidden
           (fast switch, as when the user leaves AA), the session, decoder and audio go on, and the page's button
           shows AA again at once. From that page MENU / OPTION are HmiMain's as usual. */
        if (pressed) {
            if (active) { if (!g_opt_held) { g_opt_held = 1; alog("KEY option down (AA page on release)"); } return 1; }
        } else if (g_opt_held) {
            g_opt_held = 0;
            tui_keys_release("KEY option");
            g_live_user = 0; g_opt_page = 1;
            alog("KEY option -> AA page (picture hidden, AA keeps running)");
            return 1;
        }
    } else if (k == CIC_KEY_NAV || k == CIC_KEY_MEDIA || k == CIC_KEY_TEL) {
        unsigned bit = k == CIC_KEY_NAV ? 1u : k == CIC_KEY_MEDIA ? 2u : 4u;
        int code = k == CIC_KEY_NAV ? AA_KEY_NAVIGATION : k == CIC_KEY_MEDIA ? AA_KEY_MEDIA : AA_KEY_CALL;
        if (pressed) {
            if (active) {
                if (!(g_ui_key_held & bit)) {
                    g_ui_key_held |= bit;
                    alog_val(k == CIC_KEY_NAV ? "KEY nav -> AA Maps, rc" : k == CIC_KEY_MEDIA ? "KEY media -> AA media, rc" : "KEY tel -> AA phone, rc",
                             aa_key(code, 1));
                }
                return 1;
            }
        } else if (g_ui_key_held & bit) {
            g_ui_key_held &= ~bit;
            aa_key(code, 0);
            return 1;
        }
    }
    return ((HkKeyFn)g_tk_orig)(self, key, pressed, is_long, steps);
}
static void tui_key_install(void* self) {
    if (g_tk_slot) return;
    unsigned long* vt = self ? (unsigned long*)dlsym(self, kTuiKeyVtable) : 0;
    unsigned long* slot = vt ? vt + 5 : 0;                 /* _ZTV23CTerminalUIInputHandler + 0x14 */
    unsigned long h = slot ? *slot : 0;
    if (!tui_code_ptr(h)) { alog("tui key hook disabled: no handler"); return; }
    int hrc = tui_key_check_handler((const unsigned char*)h, TUI_HANDLER_SCAN_BYTES);
    if (hrc != TUI_SCAN_OK) { alog_val("tui key hook disabled: handler check rc", hrc); return; }
    unsigned long get_inst = 0, appmgr_vptr = 0; int appmgr_ok = 0;
    void* ctrl_ev = dlsym(self, kMainMenuCtrlEv);
    unsigned long* appvt = (unsigned long*)dlsym(self, kAppMgrVtable);
    unsigned long ce = (unsigned long)ctrl_ev;
    if (tui_code_ptr(ce) && appvt && !((unsigned long)appvt & 3UL)) {
        /* CHmiApplicationManager vptr words setActiveApp / getActiveApp: 5 / 6, but 7 / 8 on B0909-500-0920E
           (two virtuals more before them, as the CarPlay port's kLayout0920E). */
        const char* pn = g_iba_profile ? g_iba_profile->name : "";
        const int b0909 = pn[0] == 'B' && pn[1] == '0' && pn[2] == '9' && pn[3] == '0' && pn[4] == '9';
        const unsigned set_word = b0909 ? 7u : 5u, get_word = b0909 ? 8u : 6u;
        int arc = tui_key_scan_appmgr_at((const unsigned char*)ce, TUI_APPMGR_SCAN_BYTES, ce, &get_inst, 4u * get_word);
        if (arc == TUI_SCAN_OK && tui_code_ptr(get_inst)) {
            typedef void* (*GetAppMgr)();
            void* mgr = ((GetAppMgr)get_inst)();
            appmgr_vptr = (unsigned long)(appvt + 2);
            unsigned long set_fn = mgr && *(unsigned long*)mgr == appmgr_vptr ? appvt[2 + set_word] : 0;
            if (tui_code_ptr(set_fn)) appmgr_ok = 1;
            else alog("tui key hook: MENU/OPTION stay stock (application manager not verified)");
        } else alog_val("tui key hook: MENU/OPTION stay stock, appmgr scan rc", arc);
    } else alog("tui key hook: MENU/OPTION stay stock (no controllerEvent / appmgr vtable)");
    g_tk_orig = h; g_tk_get_appmgr = get_inst; g_tk_appmgr_vptr = appmgr_vptr; g_tk_appmgr_ok = appmgr_ok;
    g_tk_slot = slot; *slot = (unsigned long)&hk_key_hook;   /* one aligned store */
    alog_val("tui key hook installed, menu/option", appmgr_ok);
}
static void tui_key_restore() {
    if (g_tk_slot) {
        if (*g_tk_slot == (unsigned long)&hk_key_hook) *g_tk_slot = g_tk_orig;
        g_tk_slot = 0;
    }
    tui_keys_release("session end");
}
/* ---- F-series steering wheel scroll wheel (CPxyControlElementsMFL::CRotarySteps / ::CRotaryPress), as the CarPlay
 *      port's (mfl_roller.h): turn = next / previous track, short push = play / pause. Like the search keys: HmiMain's
 *      handler runs first and unchanged, then, in AA Audio mode while a session runs, the phone gets the media key.
 *      No per-build address: the handler is the vtable's entry 8 (dlsym) and must be the code mfl_roller.h checks. ---- */
#include "mfl_roller.h"
static const char* const kRollerVtable[2] = {"_ZTVN22CPxyControlElementsMFL12CRotaryStepsE",
                                             "_ZTVN22CPxyControlElementsMFL12CRotaryPressE"};
static unsigned long* g_rol_slot[2] = {0, 0};
static unsigned long g_rol_orig[2] = {0, 0};
static Roller g_rol;
static int roller_hook(int push, void* self, void* msg) {
    int op = *((const unsigned char*)msg + 8);             /* 12: status message */
    int rc = ((MsgHandler)g_rol_orig[push])(self, msg);    /* CIC first, unchanged */
    if (op != 12 || rc != 1) return rc;
    const char* val = (const char*)self + 124;
    int raw = push ? *(const int*)val : (int)*(const unsigned char*)val;
    unsigned long now = (unsigned long)mono_ms();
    int act = push ? roller_push(&g_rol, self, raw, now) : roller_turn(&g_rol, self, (unsigned)raw, now);
    if (!act || !g_dra_mode || !g_aa_input || !g_aa_busy || !g_aa_busy()) return rc;
    int code = act == ROLLER_NEXT ? 87 : act == ROLLER_PREVIOUS ? 88 : 85;   /* MEDIA_NEXT / _PREVIOUS / PLAY_PAUSE */
    g_aa_input(CICAA_IN_KEY, code, 1); g_aa_input(CICAA_IN_KEY, code, 0);
    alog_val(push ? "KEY roller push -> AA" : "KEY roller turn -> AA", code);
    return rc;
}
static int roller_hook_turn(void* self, void* msg) { return roller_hook(0, self, msg); }
static int roller_hook_push(void* self, void* msg) { return roller_hook(1, self, msg); }
static void roller_install(void* self) {
    for (int k = 0; k < 2; ++k) {
        unsigned long* vt = self ? (unsigned long*)dlsym(self, kRollerVtable[k]) : 0;
        unsigned long* slot = vt ? vt + 8 : 0;             /* vtable symbol + 32 bytes */
        unsigned long h = slot ? *slot : 0;
        int ok = h >= 0x08040000UL + ROLLER_GETTER_BYTES && h < 0x0a000000UL && !(h & 1) &&
                 roller_code_ok((const unsigned short*)h, k);
        if (ok) { g_rol_orig[k] = h; g_rol_slot[k] = slot; *slot = (unsigned long)(k ? &roller_hook_push : &roller_hook_turn); }
        alog_val(k ? "keys roller push hook" : "keys roller turn hook", ok ? 1 : vt ? (int)h : 0);
    }
}
static void roller_restore() {
    for (int k = 0; k < 2; ++k) {
        if (g_rol_slot[k] && *g_rol_slot[k] == (unsigned long)(k ? &roller_hook_push : &roller_hook_turn)) *g_rol_slot[k] = g_rol_orig[k];
        g_rol_slot[k] = 0;
    }
    g_rol.down = 0;
}
static void keys_install() {
    if (g_keys_tried) return;
    g_keys_tried = 1;
    iba_profile_select();                                  /* iba_a() needs the build profile */
    void* self = dlopen(0, 2);
    for (int k = 0; k < 2; ++k) {
        KeyHook& h = g_kh[k];
        unsigned long* vt = self ? (unsigned long*)dlsym(self, h.vtable) : 0;
        unsigned long* slot = vt ? vt + 8 : 0;             /* vtable symbol + 32 bytes */
        h.orig = iba_a(h.orig); h.getter = iba_a(h.getter);  /* this HmiMain build */
        const unsigned long* g = (const unsigned long*)h.getter;
        int ok = slot && *slot == h.orig && g[0] == kKeyGetterSig[0] && g[1] == kKeyGetterSig[1] && g[2] == kKeyGetterSig[2];
        if (ok) { h.slot = slot; *slot = (unsigned long)h.hook; }   /* one aligned store */
        alog_val(k ? "keys panel hook" : "keys mfl hook", ok ? 1 : slot ? (int)*slot : 0);
    }
    ptt_install(self);
    roller_install(self);
    tui_key_install(self);
}
static void keys_restore() {
    for (int k = 0; k < 2; ++k) if (g_kh[k].slot) { *g_kh[k].slot = g_kh[k].orig; g_kh[k].slot = 0; }
    if (g_ptt_slot) { *g_ptt_slot = g_ptt_orig; g_ptt_slot = 0; }
    roller_restore();
    tui_key_restore();
}

/* bmw::PluginApp::addHandlerWithMap exists from the 2011 framework on (E9x 9283417A, E60,
 * F30). The 2010 one (E90 C13, B1009-500-1019C) has only the Parcel handlers, and its
 * HmiMain has no CTerminalUIApp, so the terminalUI key/focus maps are never sent there.
 * Linking the symbol would stop the plugin from loading on C13: it is looked up instead.
 * Without it the page event is taken through the Parcel handler (same ids) and the
 * terminalUI ids only log what arrives, for a first car test. Keys still work through
 * the panel / steering-wheel hooks (keys_install). */
typedef void (*AddMap1)(bmw::PluginApp*, unsigned, const KeyHandler&);
typedef void (*AddMap2)(bmw::PluginApp*, unsigned, unsigned, const KeyHandler&);
static bool onPageParcel(void* obj, const bmw::Parcel&) { status_line(static_cast<bmw::PluginApp*>(obj)); return false; }
static unsigned long* g_tui_slot = 0;  /* C13 direct key path, installed after map_handlers_init */

/* Legacy TerminalUI format observed by Pandza on 0947B (#42). Read without
 * advancing the shared Parcel cursor. Select by capabilities and wire format. */
typedef unsigned (*ParcelSize)(const bmw::Parcel*);
typedef const unsigned char* (*ParcelRaw)(const bmw::Parcel*);
static ParcelSize parcel_size = 0;
static ParcelRaw parcel_raw = 0;
static void parcel_reader_init() {
    if (parcel_size && parcel_raw) return;
    for (int i = 0; i < 2; ++i) {
        void* h = dlopen(i ? "libCoreFramework.A.so" : 0, 2);
        if (!h) continue;
        parcel_size = (ParcelSize)dlsym(h, "_ZNK3bmw6Parcel4sizeEv");
        parcel_raw = (ParcelRaw)dlsym(h, "_ZNK3bmw6Parcel10getRawDataEv");
        if (parcel_size && parcel_raw) { alog("TerminalUI parcel reader ready"); return; }
    }
    alog("TerminalUI parcel reader unavailable");
}
static bool onLegacyParcel(const bmw::Parcel& p, bool focus) {
    if (!parcel_size || !parcel_raw) return false;
    if (!focus && (g_tui_slot || g_cam_view)) return false;
    const unsigned len = parcel_size(&p);
    unsigned key = 0;
    if (!focus && len == 4u) {
        /* B0909-500-0920E and some B1003-500-0947B: the key alone, a 4-byte big-endian uint32. Rotary 13/14 once
           per detent; buttons and tilts {2, 8..12} once, on release or long press, with no press of their own;
           71..75 are skip events (not ours: the panel / steering wheel hooks have them). */
        const unsigned char* r = parcel_raw(&p);
        if (!r) return false;
        key = (unsigned)r[0] << 24 | (unsigned)r[1] << 16 | (unsigned)r[2] << 8 | r[3];
    } else {
        const unsigned char* b = len == (focus ? 5u : 6u) ? parcel_raw(&p) : 0;
        if (!b || b[0] || b[1] != (focus ? AA_SCREEN : AA_KEYS) || b[2] ||
            b[3] != (focus ? 1 : 0) || (b[4] && !(focus && b[4] == 255))) {
            alog_val("TerminalUI ignored parcel, length", len);
            return false;
        }
        if (focus) {
            unsigned v[16] = {0};
            /* key_dispatch toggles visibility. Ignore repeated focus notifications. */
            if ((!b[4] && g_live_disp && g_live_user) ||
                (b[4] && !g_live_disp && g_focus_left && !g_live_user))
                key_dispatch(1, v, 0);
            else if (b[4]) page_back();
            return false;
        }
        key = b[5];
    }
    if (key != 2 && (key < 8 || key > 14)) { alog_val("TerminalUI ignored key", key); return false; }
    const unsigned valid = (1u << 11) | (1u << 12);
    unsigned v[16] = {0};
    v[11] = key; v[12] = 1;
    /* The first action after losing focus only restores the display. */
    if (g_focus_left && !g_live_user) { key_dispatch(0, v, valid); return false; }
    if (page_back()) return false;
    if (!g_live_disp || !g_live_user) return false;
    key_dispatch(0, v, valid);
    if (key < 13) { v[12] = 0; key_dispatch(0, v, valid); }
    return false;
}
static bool onLegacyAction(void*, const bmw::Parcel& p) { return onLegacyParcel(p, false); }
static bool onLegacyFocus(void*, const bmw::Parcel& p) { return onLegacyParcel(p, true); }
static void add2(bmw::PluginApp* app, unsigned id, unsigned sub, bool (*stub)(void*, const bmw::Parcel&)) {
    Handler h; h.object = app; h.stub = stub; app->addHandler(id, sub, h);
}
static void map_handlers_init(bmw::PluginApp* app, const KeyHandler& keys, const KeyHandler& focus, const KeyHandler& page) {
    AddMap1 m1 = 0; AddMap2 m2 = 0;
    /* Global scope first (HmiMain exports its own PluginApp, which is what a direct link
       bound to), then the library by name. */
    const char* kM1 = "_ZN3bmw9PluginApp17addHandlerWithMapEjRKNS_8DelegateIbRKNS_3MapIjNS_7VariantEEEvvvEE";
    const char* kM2 = "_ZN3bmw9PluginApp17addHandlerWithMapEjjRKNS_8DelegateIbRKNS_3MapIjNS_7VariantEEEvvvEE";
    void* hs[2] = {dlopen(0, 2 /* RTLD_NOW */), 0};
    for (int i = 0; i < 2 && !(m1 && m2); ++i) {
        if (i == 1) hs[1] = dlopen("libAppFramework.A.so", 2);
        if (!hs[i]) continue;
        m1 = (AddMap1)dlsym(hs[i], kM1);
        m2 = (AddMap2)dlsym(hs[i], kM2);
    }
    if (m1 && m2) {
        m1(app, AA_KEYS, keys);
        m2(app, AA_SCREEN, 1, focus);
        { KeyHandler vis = {app, &onVisible}; m2(app, AA_SCREEN, AA_EVENT_VISIBLE, vis); }
        m2(app, PAGE_MAIN, 1, page);          /* page opened -> fresh status line */
        m2(app, PAGE_MAIN_FIRST, 1, page);
        return;
    }
    alog("no addHandlerWithMap (2010 framework): parcel handlers");
    parcel_reader_init();
    add(app, AA_KEYS, &onLegacyAction);
    add2(app, AA_SCREEN, 1, &onLegacyFocus);
    add2(app, PAGE_MAIN, 1, &onPageParcel);
    add2(app, PAGE_MAIN_FIRST, 1, &onPageParcel);
}

/* E90 C13 (B1009) iDrive keys. Its HmiMain has no CTerminalUIApp, so the terminalUI key
 * map never reaches the plugin. CTerminalUIState::onKeyInputEvent(component, key, f12, f13)
 * (0x08ced5bc) builds exactly that map (fields 11, 12, 13, as on E9x) and is bound as a
 * signal slot through its GOT entry 0x08f857d0 (R_SH_GLOB_DAT). The entry is replaced
 * before the AA terminalUI state is created, so the state connects our function; it
 * calls the original first and then feeds the same values to key_dispatch(). Only with
 * the C13 profile and only if the GOT entry and the first 32 bytes of the function
 * match; otherwise nothing is touched. */
typedef void (*TuiKeyFn)(void*, void*, int, int, int);
static unsigned long g_tui_orig = 0;
static const unsigned char kTuiKeySig[32] = {
    0x86,0x2f,0x96,0x2f,0xa6,0x2f,0xb6,0x2f,0xc6,0x2f,0xd6,0x2f,0xe6,0x2f,0xcb,0xff,
    0x22,0x4f,0x52,0xc7,0x51,0xdc,0x0c,0x3c,0xa8,0x7f,0xa8,0x7f,0xf3,0x6e,0x43,0x6b};
static void tui_key_hook(void* self, void* component, int key, int f12, int f13) {
    ((TuiKeyFn)g_tui_orig)(self, component, key, f12, f13);   /* CIC first, unchanged */
    unsigned v[16];
    for (int i = 0; i < 16; ++i) v[i] = 0;
    v[11] = (unsigned)key; v[12] = (unsigned)(f12 & 0xff); v[13] = (unsigned)(f13 & 0xff);
    key_dispatch(0, v, (1u << 11) | (1u << 12) | (1u << 13));
}
static void tui_hook_install() {
    const IbaProfile* p = iba_profile_select();
    if (!p || p->xlat != kXlatC13) return;
    unsigned long* slot = (unsigned long*)0x08f857d0UL;
    const unsigned char* code = (const unsigned char*)0x08ced5bcUL;
    int ok = *slot == 0x08ced5bcUL;
    for (int i = 0; ok && i < 32; ++i) ok = code[i] == kTuiKeySig[i];
    if (ok) { g_tui_orig = *slot; g_tui_slot = slot; *slot = (unsigned long)&tui_key_hook; }   /* one aligned store */
    alog_val("tui key hook", ok ? 1 : (int)*slot);
}
static void tui_hook_restore() {
    if (g_tui_slot) { *g_tui_slot = g_tui_orig; g_tui_slot = 0; }
}

static void hmi_start(bmw::PluginApp* app) {
    put_file(AAP_LOADED, AAP_VERSION "\n");   /* always, logging or not: the installer reads it (MOST connector id) */
    g_logs = file_exists(AAP_LOGS_ON); aal1_logs = g_logs;
    logs_cap();
    KeyHandler keys = {app, &onKeys}, focus = {app, &onFocus}, page = {app, &onPageFocus};
    map_handlers_init(app, keys, focus, page);
    tui_hook_install();                                  /* E90 C13 only */
    location_init(app);
    u16_init();
    g_hmi_tid = pthread_self();
    g_ui_ready = (pthread_mutex_init(g_ui_mtx, 0) == 0);
    g_app = app;
    auto_runtime_init();
    iba_capture_pu();     /* HMI ProcUnit of the loading thread, for native calls */
    unlink(AAP_DIR "/full_video.txt"); unlink(AAP_DIR "/full_geom.txt");   /* leftovers of the old screen modes */
    g_aux_stop = 0;
    if (!g_aux_tid_ok) g_aux_tid_ok = pthread_create(&g_aux_tid, 0, &aux_thread, 0) == 0;   /* microphone route, autoconnect */
    /* No updateModel here: the adapter is not started yet (XML text= is the prefix). */
}

static bool hmi_stop(void* app) {
    g_poll_quit = 1;
    g_aux_stop = 1;
    if (g_aux_tid_ok) { pthread_join(g_aux_tid, 0); g_aux_tid_ok = 0; }
    if (!poll_join()) return false;
    keys_restore();
    tui_hook_restore();
    auto_runtime_shutdown();
    if (g_iba_target_live && pthread_self() == g_iba_tid) {
        typedef void (*Dtor)(void*); ((Dtor)iba_a(0x08d6ed6cUL))(g_iba_target); g_iba_target_live = 0;
    }
    g_app = 0;
    return true;
}

static bool hmi_action(unsigned id, void* app, const bmw::Parcel& p) {
    switch (id) {
    case ACTION_CONNECT: return onConnect(app, p);
    case ACTION_DISCONNECT: return onDisconnectButton(app, p);
    case ACTION_AUDIO: return onSwitchAudio(app, p);
    case ACTION_LOGS: return onLogs(app, p);
    case ACTION_AUTO: return onAuto(app, p);
    default: return false;
    }
}
/* The loader's retry thread: the HDD was not there at create. One job at a time, on the executor of the ProcUnit the
 * loader captured on the HMI thread, verified here like iba_capture_pu does (build profile, executor vptr + loop). */
static unsigned long g_ldr_run[16], g_ldr_run_vt[12];
static void (*g_ldr_fn)(void*);
static void* g_ldr_arg;
static void ldr_cb(void*, int, void* runnable) {
    void (*fn)(void*) = g_ldr_fn; void* arg = g_ldr_arg;
    g_ldr_fn = 0;
    if (fn && runnable == (void*)g_ldr_run) fn(arg);
}
static int hmi_run(void (*fn)(void*), void* arg, void* pu) {
    if (!fn || !pu || g_ldr_fn || !iba_profile_select()) return 0;
    unsigned off = executor_offset(pu, iba_a(kExecVptr), iba_a(kExecLoop));
    if (!off) return 0;
    for (unsigned i = 0; i < 16; ++i) g_ldr_run[i] = 0;
    for (unsigned i = 0; i < 12; ++i) g_ldr_run_vt[i] = (unsigned long)&iba_run_noop;
    g_ldr_run[0] = (unsigned long)g_ldr_run_vt;
    g_ldr_fn = fn; g_ldr_arg = arg;
    typedef int (*Add)(void*, void*, void*, int, void*);
    int id = ((Add)iba_a(0x08d5f9a4UL))(iba_off(pu, off), 0, (void*)&ldr_cb, 0, (void*)g_ldr_run);
    if (id == -1) { g_ldr_fn = 0; return 0; }
    return 1;
}
extern "C" const AapHmi* aap_hmi_v2() {
    static const AapHmi api = {hmi_start, hmi_stop, hmi_action, hmi_run};
    return &api;
}
