"""Host tests for the plugin. Optional arguments are extracted SH4 HmiMain ELF files."""
from pathlib import Path
import subprocess
import sys
import tempfile
import struct

src = (Path(__file__).resolve().parents[1] / 'src/plugin/AAPlugin.cpp').read_text()
def section(start, end):
    return src[src.index(start):src.index(end, src.index(start))]

def handler(path):
    data = path.read_bytes()
    def word(off):
        return struct.unpack_from('<I', data, off)[0]
    segments = [struct.unpack_from('<8I', data, word(28)+32*i)
                for i in range(struct.unpack_from('<H', data, 44)[0])]
    def offset(addr):
        return next(o+addr-v for t,o,v,_,size,*_ in segments if t==1 and v<=addr<v+size)
    _,dyn,_,_,size,*_ = next(row for row in segments if row[0]==2)
    tags = dict(struct.iter_unpack('<II', data[dyn:dyn+size]))
    sym,strings = offset(tags[6]),offset(tags[5])
    wanted = b'_ZTVN22CPxyControlElementsMFL11CPTTButton1E\0'
    vt = next(word(i+4) for i in range(sym, sym+16*word(offset(tags[4])+4), 16)
              if data.startswith(wanted,strings+word(i)))
    base = word(offset(vt)+32)
    return base,data[offset(base):offset(base)+512]

code = r"""
#include <cassert>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
static unsigned char table[160], rows[16];
static unsigned long now;
static int g_iba_tid=1, g_iba_cm=1, g_dsess_conn, rc=1;
static unsigned short g_dsess_h;
static unsigned long mono_ms(){return now;}
static int pthread_self(){return 1;}
static void* iba_cm(int){return table;}
static void alog(const char*){}
static void alog_val(const char*,int){}
static int build(void*,unsigned short,unsigned short){return rc;}
static unsigned long iba_a(unsigned){return (unsigned long)build;}
static unsigned iba_handle(){return 22;}
""" + section('static unsigned long g_audio_table_vptr', 'static void audio_table_changed') + section(
    'enum MediaStatus', 'static bool media_confirmed()') + section(
    'static bool media_confirmed()', '\n}') + '\n}\n' + section(
    'static bool ptt_resolve', 'static int ptt_hook') + r"""
int main(int argc,char** argv){
    assert(audio_listed(128)==-1);
    g_audio_table_vptr=123;
    *(unsigned long*)table=123;
    *(unsigned*)(table+100)=1;
    assert(audio_listed(128)==0);
    table[116]=2;
    assert(audio_listed(128)==-1);
    unsigned char* ptr=rows;
    memcpy(table+132,&ptr,sizeof ptr);
    rows[0]=46;rows[8]=88;
    assert(audio_listed(46)==1 && audio_listed(88)==1 && audio_listed(128)==0);
    media_request(128);
    assert(!media_result(21,1) && !media_confirmed());
    now=7999; media_verify(); assert(g_media_status==MEDIA_PENDING);
    now=8000; media_verify(); assert(!media_confirmed());
    rows[0]=128; audio_table_changed(0,0); assert(media_confirmed());
    media_request(128); now+=8000; media_verify(); assert(media_confirmed());
    media_request(128); assert(media_result(22,0) && !media_confirmed());
    media_request(128); assert(media_result(22,1) && media_confirmed());
    rc=0; media_request(128); assert(!media_confirmed() && g_media_status==MEDIA_REFUSED);
    unsigned short buf[256]={};
    unsigned valid=0,decode=0;
    assert(!ptt_resolve(buf,0x8100000,valid,decode));
    if(argc==3){
        FILE* f=fopen(argv[1],"rb"); assert(f && fread(buf,1,512,f)==512); fclose(f);
        unsigned base=strtoul(argv[2],0,10);
        assert(ptt_resolve(buf,base,valid,decode));
        printf("valid=%x decode=%x\n",valid,decode);
        buf[0]^=1; assert(ptt_resolve(buf,base,valid,decode));
        if(base==0x088a72bc){
            assert(valid==0x089e6890 && decode==0x088a78f4);
            buf[0xc0/2]^=2;
            assert(!ptt_resolve(buf,base,valid,decode));
            buf[0xc0/2]^=2;
            buf[0xb2/2]=0x7c;
        }else for(unsigned i=0;i<128;++i) if(buf[i]==0x757c) buf[i]=0x7578;
        assert(!ptt_resolve(buf,base,valid,decode));
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/'test.exe'
    subprocess.run(['g++','-std=c++11','-x','c++','-','-o',str(exe)],
                   input=code.replace('unsigned long','uintptr_t'),text=True,check=True)
    subprocess.run([exe],check=True)
    for path in map(Path,sys.argv[1:]):
        base,data=handler(path)
        fixture=Path(tmp)/'handler.bin'
        fixture.write_bytes(data)
        print(path.name,flush=True)
        subprocess.run([exe,fixture,str(base)],check=True)
print('PASS audio confirmation and PTT validation')
