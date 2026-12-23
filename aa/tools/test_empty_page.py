"""The empty AA page after a session: the car's BACK presses of 2026-12-23 through the real page_back() / page_late_tick()."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

src = (Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "src/plugin/AAPlugin.cpp").read_text()
start = src.index("static long g_main_ms = 0;")
page = src[start:src.index("static void key_dispatch(int focus, const unsigned* values, unsigned valid) {", start)]
# the tick runs only while the plugin's worker has a reason to: its own condition, no session (as after Disconnect)
need = re.search(r"g_auto_need_tick = (!g_auto_abort && .*);", src)[1].replace("g_auto_player.active()", "0")
code = r"""
#include <cassert>
static long now_ms=100000; static long mono_ms(){return now_ms;}
static void alog(const char*){} static int worker; static void auto_request(int){worker=1;}
static int g_live_disp,g_cam_view,g_main_pending,g_opt_page,g_aa_polling,g_boot_ready=1,g_focus_left,g_live_user,g_parked;
static int g_auto_abort,g_park_want,g_park_drop;
static int (*g_aa_proj)()=0;
""" + page + r"""
static int opened, vis;
static void tick(){ now_ms+=250; if(!worker) return; page_late_tick(); if(g_main_pending){ g_main_pending=0; g_main_ms=mono_ms(); ++opened; vis=0; page_shown(0);} worker=""" + need + r"""; }
static void run(int ms){ for(;ms>0;ms-=250) tick(); }
static void back(){ vis=1; page_shown(1); }          /* BACK on the plugin page: the empty AA page in front */
int main(){
    back(); run(1000); assert(opened==1 && !vis);
    back(); run(1000); assert(opened==2 && !vis);      /* second BACK inside the 1.5 s: was black until a key */
    run(20000); assert(opened==2);
    back(); run(3000); assert(opened==3 && !vis);      /* later: at once */
    /* our own page change passing by (in front, then gone) opens nothing */
    run(250); g_main_ms=mono_ms(); page_shown(1); run(250); page_shown(0); run(3000); assert(opened==3);
    /* AA wanted again meanwhile: left alone */
    g_main_ms=mono_ms(); page_shown(1); g_live_disp=1; run(3000); assert(opened==3); g_live_disp=0;
    /* BACK again and again, 0.3 s after each plugin page: never black for longer than 2.5 s */
    run(5000); for(int i=0;i<12;++i){ back(); run(2500); assert(!vis); }
    /* HmiMain insists on the page: not faster than every 2 s after a few times */
    run(5000); opened=0; for(int i=0;i<100;++i){ if(!vis) back(); tick(); }
    assert(opened>=4 && opened<=16);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / "page.cpp"
    path.write_text(code)
    exe = path.with_suffix(".exe")
    subprocess.run(["g++", "-std=c++98", "-w", str(path), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("PASS empty AA page: BACK, a second one at once, a later one, passing by, AA wanted, a page that insists")
