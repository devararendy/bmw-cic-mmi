"""Run the plugin executor and queue against a mock HMI, without a car."""
from pathlib import Path
import subprocess
import tempfile

src = (Path(__file__).resolve().parents[1] / "src/plugin/AAPlugin.cpp").read_text()
def section(start, end):
    return src[src.index(start):src.index(end, src.index(start))]

code = r"""
#include <cassert>
#include <cstring>
#include <cstdint>
static char pu[0x808];
static void* iba_off(void* p, unsigned n) { return (char*)p+n; }
static void* current() { return pu; }
typedef void* (*IbaCurrentPU)();
static int g_hmi_tid=1, g_iba_tid, g_app, calls, display, audio, fail, slow;
static const char* g_iba_msg;
static int pthread_self() { return 1; }
static void pthread_mutex_lock(void*) {}
static void pthread_mutex_unlock(void*) {}
static unsigned long now;
static unsigned long mono_ms() { return now; }
static int auto_is_shutdown() { return 0; }
static void auto_fail_control(const char*) { assert(false); }
static void alog_val(const char* tag, int) { if (!strcmp(tag,"HMI: slow tasks")) ++slow; }
static int add(void* ex,void*,void*,int,void*) {
    assert(ex == pu+0x3b8);
    ++calls;
    return fail ? -1 : 1;
}
static unsigned long iba_a(unsigned long a) {
    return a==0x08d5c528 ? (unsigned long)current : (unsigned long)add;
}
static void auto_tick(int);
""" + section("static void* g_iba_pu =", "static const unsigned long kExecVptr") + section(
    "static unsigned g_exec_offset;", "static void iba_capture_pu()"
) + section("enum { TASK_DISPLAY", "/* ---------------- microphone route") + r"""
static void auto_tick(int) { ++display; iba_queue(TASK_AUX); }
static void aux_tick() { ++audio; }
int main() {
    unsigned long vt[6]={};
    unsigned long v=(unsigned long)vt;
    memcpy(pu+0x3b8,&v,sizeof v);
    assert(!executor_offset(pu,v,123));
    vt[5]=123;
    assert(executor_offset(pu,v,123)==0x3b8);
    memcpy(pu+0x3c8,&v,sizeof v);
    assert(executor_offset(pu,v,123)==0x3c8);
    memset(pu,0,sizeof pu);
    memcpy(pu+0x454,&v,sizeof v);
    assert(executor_offset(pu,v,123)==0x454);
    assert(!iba_queue(TASK_DISPLAY));
    g_exec_offset=0x3b8; g_iba_pu=pu; g_iba_queue_ready=g_iba_marshal_ok=1;
    iba_queue(TASK_AUX); iba_queue(TASK_DISPLAY);
    assert(calls==1);
    now=5100;
    iba_cb(0,0,g_iba_run);
    assert(slow==1 && display==1 && audio==1 && calls==1);
    iba_queue(0);
    assert(calls==2);
    iba_cb(0,0,g_iba_run);
    assert(display==1 && audio==2);
    fail=1;
    assert(!iba_queue(TASK_AUX) && !g_iba_pending);
    fail=0;
    assert(iba_queue(TASK_DISPLAY));
    ++g_iba_epoch;
    iba_cb(0,0,g_iba_run);
    assert(!g_iba_pending && display==1);
}
"""
# QNX SH4 uses pointer-sized unsigned long. Windows x64 uses LLP64.
code = code.replace("unsigned long", "uintptr_t")
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "executor.exe"
    subprocess.run(["g++", "-std=c++11", "-x", "c++", "-", "-o", str(exe)], input=code, text=True, check=True)
    subprocess.run([str(exe)], check=True)
print("PASS executor validation, queue merge, deferred audio, timing, rejection and stale callbacks")
