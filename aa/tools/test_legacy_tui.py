"""Replay the Build 51 trace from #42 through the real legacy and key handlers."""
from pathlib import Path
import subprocess
import tempfile

src = (Path(__file__).resolve().parents[1] / "src/plugin/AAPlugin.cpp").read_text()
def section(start, end):
    return src[src.index(start):src.index(end, src.index(start))]

code = r"""
#include <cassert>
namespace bmw { struct Parcel { unsigned n; unsigned char* data; }; }
enum { AA_SCREEN=210, AA_KEYS=211, CICAA_IN_REL=1, CICAA_IN_KEY=2 };
static int g_live_disp=1,g_live_user=1,g_aa_polling=1,g_logs,g_cam_view,g_focus_left,g_park_want;
static int g_boot_ready,g_main_pending,g_opt_page,g_parked,proj=1,requested;
static int proj_fn(){return proj;}
static int (*g_aa_proj)()=proj_fn;
static void auto_request(int c){assert(c==0);++requested;}
static long g_cam_gone_ms,g_live_disp_ms,g_focus_left_ms;
static long mono_ms(){ return 5000; }
static void alog(const char*){}
static void alog_val(const char*,unsigned){}
static unsigned put_str(char*,unsigned,const char*){return 0;}
static unsigned put_int(char*,unsigned,int){return 0;}
static int g_keymap[64],calls,expected;
static void g_aa_input(int type,int code,int val){
    if(expected>=13) assert(type==1 && code==65536 && val==(expected==13?1:-1));
    else assert(type==2 && code==100+expected && val==1-(calls%2));
    ++calls;
}
static unsigned sizeOf(const bmw::Parcel* p){return p->n;}
static const unsigned char* raw(const bmw::Parcel* p){return p->data;}
""" + section("static void aa_forward_key(", "typedef bmw::Map<unsigned") + section(
    "static long g_main_ms = 0;", "static bool onKeys("
) + section("static unsigned long* g_tui_slot", "static void parcel_reader_init") + section("static bool onLegacyParcel(", "static void add2(") + r"""
int main(){
    unsigned char b[]={0,211,0,0,0,8};
    bmw::Parcel p={6,b};
    onLegacyAction(0,p); assert(!calls);
    parcel_size=sizeOf; parcel_raw=raw;
    const unsigned char trace[]={14,13,9,10,14,14,14,8,8,13,13,13,13,14,14,14,14,14,14,14,14,14,12,11,9,14,14,14,13,13,13,13,14,14,14,13,13,13,13,14,14,14,11,11,12,11,12,11,14,14,14,14,14,13,13,13,13,13,13,13,14,14,14,14,14,14,9,8,8,8,8,10};
    int total=0;
    for(unsigned i=0;i<sizeof trace;i++){
        expected=b[5]=trace[i]; g_keymap[expected]=100+expected;
        calls=0; onLegacyAction(0,p);
        assert(calls==(expected>=13?1:2)); total+=calls;
    }
    assert(sizeof trace==72 && total==91);
    expected=b[5]=2; g_keymap[2]=102; calls=0;
    onLegacyAction(0,p); assert(calls==2); calls=0;
    for(int i=0;i<5;i++){ b[i]^=1; onLegacyAction(0,p); b[i]^=1; }
    p.n=5; onLegacyAction(0,p); p.n=6;
    p.data=0; onLegacyAction(0,p); p.data=b;
    b[5]=15; onLegacyAction(0,p); b[5]=2;
    unsigned long slot=1; g_tui_slot=&slot; onLegacyAction(0,p); g_tui_slot=0;
    g_aa_polling=0; onLegacyAction(0,p); assert(!requested && !g_main_pending); calls=0; g_aa_polling=1;
    g_cam_view=1; onLegacyAction(0,p);
    unsigned char f[]={0,210,0,1,0}; bmw::Parcel focus={5,f};
    onLegacyFocus(0,focus); assert(g_live_user); g_cam_view=0;
    f[4]=1; onLegacyFocus(0,focus); assert(g_live_user);
    f[4]=0; onLegacyFocus(0,focus); assert(!g_live_user && g_focus_left);
    g_live_disp=0; f[4]=255; onLegacyFocus(0,focus); assert(g_live_user && !g_focus_left);
    g_live_user=0; g_focus_left=1; onLegacyAction(0,p);
    assert(g_live_user && !g_focus_left && !calls);
    /* B0909 / some B1003: the key alone as a 4-byte big-endian uint32 */
    g_live_disp=1; g_live_user=1; g_focus_left=0;
    unsigned char k4[]={0,0,0,14}; bmw::Parcel p4={4,k4};
    expected=14; calls=0; onLegacyAction(0,p4); assert(calls==1);
    expected=13; k4[3]=13; calls=0; onLegacyAction(0,p4); assert(calls==1);
    expected=10; k4[3]=10; g_keymap[10]=110; calls=0; onLegacyAction(0,p4); assert(calls==2);
    k4[3]=72; calls=0; onLegacyAction(0,p4); assert(!calls);            /* skip event: not ours */
    k4[2]=1; k4[3]=10; calls=0; onLegacyAction(0,p4); assert(!calls);   /* 0x10a: out of range */
    bmw::Parcel f4={4,k4}; calls=0; onLegacyFocus(0,f4); assert(!calls); /* a 4-byte focus parcel is no key */
    /* the CIC returns to the AA page with nothing on it: the plugin page, never AA by itself */
    g_live_disp=0; g_live_user=1; g_focus_left=0; proj=0; f[4]=255; g_boot_ready=1;       /* phone's Exit */
    g_main_pending=1; onLegacyFocus(0,focus); assert(!requested); g_main_pending=0;   /* plugin page still opening */
    g_main_ms=4000; onLegacyFocus(0,focus); assert(!requested);                       /* our own page change */
    g_main_ms=3000; f[4]=0; onLegacyFocus(0,focus); assert(!requested);               /* focus loss */
    f[4]=255; onLegacyFocus(0,focus); assert(requested==1 && g_main_pending && !g_opt_page);
    onLegacyFocus(0,focus); assert(requested==1);
    g_main_pending=0; k4[2]=0; k4[3]=13; onLegacyAction(0,p4); assert(requested==2 && !calls);
    g_main_pending=0; { unsigned v[16]={0}; v[11]=13; key_dispatch(0,v,1u<<11); assert(requested==3 && !calls); }   /* C13 key hook */
    g_main_pending=0; proj=1; onLegacyFocus(0,focus); assert(requested==3);           /* display on its way */
    g_live_user=0; g_parked=1; onLegacyFocus(0,focus);                                /* OPTION: hidden, decoder on */
    assert(requested==4 && g_opt_page && !g_main_pending && !g_live_user);
    g_opt_page=0; g_parked=0; g_aa_polling=0; g_boot_ready=0;
    onLegacyFocus(0,focus); assert(requested==4);                                     /* CIC still loading */
    g_boot_ready=1; onLegacyFocus(0,focus); assert(requested==5 && g_main_pending);   /* no session */
}
"""
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / "legacy.cpp"
    path.write_text(code)
    exe = path.with_suffix(".exe")
    subprocess.run(["g++", "-std=c++98", str(path), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("Legacy TerminalUI: 72 actions, 91 inputs, BACK, focus and guard checks passed")
