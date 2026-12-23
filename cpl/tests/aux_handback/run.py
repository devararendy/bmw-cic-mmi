#!/usr/bin/env python3
"""AuxIn's input name between CarPlay's auxsrc and Android Auto's aadsp, on one piece of fake memory with both programs'
own checks; then aux_back() against a session that starts at any moment. Host test, needs a C++ compiler."""
import os, re, subprocess, tempfile
from pathlib import Path
R = Path(__file__).resolve().parents[3]
hmi = (R / 'cpl/src/plugin/cpl_hmi.cpp').read_text(encoding='utf8')
aa = (R / 'aa/src/aadsp/aadsp.c').read_text(encoding='utf8')
def cut(s, a, b): i = s.index(a); return s[i:s.index(b, i)]
back = cut(hmi, 'static volatile int g_aux_undo', 'static void aux_start() {\n    for')
wait = cut(hmi, '    for (int i = 0; g_aux_backing', '\n    clog(')
le32 = re.search(r'static unsigned le32\([^\n]*\n?(?:\{.*?\n\}|[^\n]*)', aa, re.S)[0]
code = r'''
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "auxsrc_core.h"
''' + le32 + '\n' + cut(aa, 'static int body_ok(', '\n/* End of') + r'''
static unsigned char mem[256]; static int saved;
static int rd(void*,u32 a,void*b,u32 n){ if(a+n>sizeof mem) return -1; memcpy(b,mem+a,n); return (int)n; }
static int wr(void*,u32 a,const void*b,u32 n){ if(a+n>sizeof mem) return -1; memcpy(mem+a,b,n); return (int)n; }
static void ps(void*,int){} static void say(void*,const char*,u32,u32){}
static int save(void*,const u32*,int n){ saved=n; return 1; }
static int g_aux_pid, g_ao_ahead, g_ao_running, left; static volatile int g_cp_polling;
static int close_left(){ return left; } static int (*g_cp_busy)();
static volatile int running, runs, clash;
#define P_NOWAIT 1
#define WNOHANG 1
#define CPL_AUXSRC "x"
static long t_end; static long ms(){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec*1000+t.tv_nsec/1000000; }
static int spawnl(int,const char*,const char*,const char* m,char*){ assert(!strcmp(m,"aux1")); running=1; ++runs; t_end=ms()+60; return 7; }
static int waitpid(int,int* st,int){ if(ms()<t_end) return 0; running=0; *st=0; return 7; }
static void clog_val(const char*,int v){ assert(v==0); }
''' + back + 'static void start_wait(){\n' + wait + r'''
}
static volatile int delay_us; static void* session(void*){ usleep(delay_us); g_cp_polling=1; start_wait(); if(running) ++clash; return 0; }
int main(){
    ax_io io={0,rd,wr,ps,say}; u32 at=32; unsigned char* h=mem+at;
    ax_put(h,5); ax_put(h+4,4); ax_put(h+8,4); ax_put(h+12,4); strcpy((char*)h+17,"AUX1");
    assert(body_ok(h,"AUX1",2));
    for(int k=0;k<3;++k){
        assert(!ax_set_all(&io,&at,1,AX_AUX1,"DEC2")); saved=1;
        assert(!body_ok(h,"AUX1",2));                             /* the fault: Android Auto finds nothing */
        assert(!ax_state_apply(&io,save,0,AX_AUX1,&at,1) && !saved);
        assert(body_ok(h,"AUX1",2));                              /* now it does */
        memcpy(h+17,"DEC2",4); memcpy(h+17,"AUX1",4);             /* Android Auto's session, and back */
    }
    aux_back(); assert(!runs);                                    /* no session yet */
    g_aux_undo=1; left=1; aux_back(); assert(!runs && g_aux_undo); /* display still closing: later */
    left=0; g_aux_pid=3; aux_back(); assert(!runs); g_aux_pid=0;
    g_cp_polling=1; aux_back(); assert(!runs && g_aux_undo); g_cp_polling=0;
    aux_back(); assert(runs==1 && !g_aux_undo); aux_back(); assert(runs==1);
    for(int i=0;i<60;++i){ pthread_t t; g_aux_undo=1; g_cp_polling=0; delay_us=i*2000; pthread_create(&t,0,session,0); usleep(20000); aux_back(); pthread_join(t,0); }
    assert(!clash); puts("PASS AUX1 handed back for Android Auto; never while a session, a display or auxsrc runs");
}
'''
with tempfile.TemporaryDirectory() as d:
    (Path(d) / 't.cpp').write_text(code, encoding='utf8')
    subprocess.run([os.environ.get('CXX', 'c++'), '-w', '-I', R / 'cpl/src/auxsrc', Path(d) / 't.cpp', '-o', Path(d) / 't', '-lpthread'], check=True)
    subprocess.run([Path(d) / 't'], check=True)
