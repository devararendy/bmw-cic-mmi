"""Camera guard against MENU during the PDC view: the car's loop of 2026-12-22 replayed through the real cam_tick()."""
from pathlib import Path
import subprocess
import tempfile

src = (Path(__file__).resolve().parents[1] / "src/plugin/AAPlugin.cpp").read_text()
start = src.index("static int g_cam_app = -1, g_cam_off = 0;")
guard = src[start:src.index("/* Geometry hold + fade-in", start)]
code = r"""
#include <cassert>
enum { O_WRONLY=1, O_CREAT=2, O_TRUNC=4, EVENT_OPEN_AA=1 };
#define AAP_CAM_FLAG "x"
namespace bmw { struct PluginApp { int opened; void triggerEvent(int){ ++opened; } }; }
static bmw::PluginApp the_app, *g_app=&the_app;
static long now_ms=1000; static long mono_ms(){return now_ms;}
static int front=15; static int cam_app(){return front;}
static void cam_arm(){} static int aal1_state(){return 0;}
static void alog(const char*){} static void alog_val(const char*,int){}
static int open(const char*,int,int){return -1;} static void close(int){} static void unlink(const char*){}
static void tui_keys_release(const char*){} static void menu_restore(){} static void aal1_handback(const char*){}
static int hides; static void menu_hide_for_video(){++hides;}
static int g_cam_view,g_live_disp=1,g_live_user=1,g_focus_left,g_aa_polling=1,g_cam_took_aa,g_parked,g_park_want,g_l1_shown=1;
static long g_cam_gone_ms,g_focus_left_ms;
""" + guard + r"""
static void run(int app,int ms){ front=app; for(;ms>0;ms-=250){ now_ms+=250; cam_tick(); } }
static void reset(){ g_live_disp=g_live_user=1; g_park_want=g_parked=g_focus_left=0; the_app.opened=hides=0; run(15,5000); }
int main(){
    /* plain reverse: AA comes back, also when the main menu is the application before and after */
    reset(); run(11,8000); run(15,1000);
    assert(the_app.opened==1 && g_live_user && !g_park_want && hides==1);
    /* the car's loop: reopened, the view back at once, the menu again -> no second reopening */
    run(11,1000); run(15,1000);
    assert(the_app.opened==1 && !g_live_user && g_park_want && hides==1);
    run(11,1000); run(15,1000); assert(the_app.opened==1);
    /* MENU seen during the view: hidden at the first end */
    reset(); run(11,2000); g_cam_menu=1; run(15,1000);
    assert(!the_app.opened && !g_live_user && g_park_want && !hides);
    /* a second manoeuvre later is a normal one again */
    reset(); run(11,2000); run(15,5000); run(11,2000); run(15,1000);
    assert(the_app.opened==2 && g_live_user && !g_park_want);
    /* view back at once, but not the main menu after it: AA comes back */
    reset(); run(9,1000); run(11,2000); run(9,1000); run(11,1000); run(9,1000);
    assert(the_app.opened==2 && g_live_user);
    /* AA started under the view (the car's first start): its page again after it, whatever application follows */
    reset(); g_live_disp=0; run(11,1000); g_live_disp=1; aa_page_open(&the_app); assert(the_app.opened==1);
    run(11,1000); run(9,1000); assert(the_app.opened==2 && g_live_user && !g_park_want && hides==1);
    run(9,5000); assert(the_app.opened==2);
    /* MENU before AA was on screen does not hide it, MENU after it does */
    reset(); g_live_disp=0; run(11,1000); g_cam_menu=1; g_live_disp=1; aa_page_open(&the_app); run(15,1000);
    assert(the_app.opened==2 && g_live_user);
    reset(); g_live_disp=0; run(11,1000); g_live_disp=1; aa_page_open(&the_app); g_cam_menu=1; run(15,1000);
    assert(the_app.opened==1 && !g_live_user && g_park_want);
    /* no view: opened once */
    reset(); aa_page_open(&the_app); run(9,2000); assert(the_app.opened==1);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / "cam.cpp"
    path.write_text(code)
    exe = path.with_suffix(".exe")
    subprocess.run(["g++", "-std=c++98", str(path), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("PASS camera guard: reverse, MENU during the view, bounced view, later view, other application, AA started under the view")
