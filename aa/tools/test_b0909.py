"""Run the actual profile selector on Build 84. Pass the original HmiMain ELF as argv[1]."""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

plugin = Path(__file__).resolve().parents[1] / "src/plugin"
src = (plugin / "AAPlugin.cpp").read_text()
def section(start, end):
    return src[src.index(start):src.index(end, src.index(start))]

if len(sys.argv) != 2:
    print("SKIP Build 84 requires an extracted HmiMain ELF as argument")
    sys.exit(0)
image = Path(sys.argv[1]).read_bytes()
assert hashlib.sha256(image).hexdigest() == "d8608ee305e0f421507622f95846c6f319f7555079c6e7e4995a4268cf88645a"
base = 0x08040000
mem = bytearray(0x1000000)
ph = struct.unpack_from("<I", image, 28)[0]
for i in range(struct.unpack_from("<H", image, 44)[0]):
    kind, off, addr, _, size, _, _, _ = struct.unpack_from("<8I", image, ph + i*32)
    if kind == 1:
        assert base <= addr <= base + len(mem) - size
        mem[addr-base:addr-base+size] = image[off:off+size]
code = r"""
#include <cassert>
#include <cstdio>
#include <cstring>
#include "iba_firmware.h"
#include "iba_marshal.h"
#include "iba_profiles.h"
static unsigned char image[0x1000000];
static unsigned char* ptr(unsigned addr) {
    assert(addr >= 0x08040000 && addr <= 0x09040000-32);
    return image + addr - 0x08040000;
}
static unsigned word(unsigned addr) {
    unsigned v; memcpy(&v, ptr(addr),4); return v;
}
#define AAP_HMI_PROFILE ""
static void put_file(const char*,const char*) {}
""" + section("static const IbaProfile* g_iba_profile =", "static int auto_busy_control();").replace(
    "(const unsigned char*)iba_xlat(p, a)", "ptr(iba_xlat(p, a))") + section(
    "static bool iba_b0909()", "static void* iba_cm(") + r"""
int main(int argc, char** argv) {
    FILE* f=fopen(argv[1],"rb"); assert(f && fread(image,1,sizeof image,f)==sizeof image); fclose(f);
    assert(iba_profile_select() && iba_b0909());
    assert(cm_offset(0x6c8)==0x145c && cm_offset(0x760)==0x162c);
    assert(cm_offset(0x754)==0x15ec && cm_offset(0x6f4)==0x14bc);
    assert(cm_offset(0x7ec)==0x17bc && cm_offset(0x78c)==0x168c);
    assert(word(iba_a(0x0922d2b8)+20)==iba_a(0x08d5fce4));
    assert(word(0x08c58b3c+20*4)==iba_a(kIbaLayerManagerGetter));
    assert(word(0x08c58c30+lm_slot(14)*4)==iba_a(0x08af0210));
    assert(word(0x08c58c30+lm_slot(15)*4)==iba_a(0x08af0278));
    assert(word(0x08c58c30+lm_slot(18)*4)==0x0882ef50);
    assert(word(0x08c609ac+32)==iba_a(0x08ba0bb0));
    assert(word(0x08c5f614+32)==iba_a(0x08b935dc));
    for(unsigned i=0;i<IBA_N(kSigFixB0909);++i){
        unsigned char* p=ptr(iba_xlat(g_iba_profile,kSigFixB0909[i].from));
        *p ^= 1; g_iba_profile_done=0; g_iba_profile=0;
        assert(!iba_profile_select());
        *p ^= 1; g_iba_profile_done=0;
        assert(iba_profile_select() && iba_b0909());
    }
    g_iba_profile=&kIbaProfiles[0];
    assert(cm_offset(0x6c8)==0x6c8 && lm_slot(14)==14);
    for(unsigned i=0;i<IBA_N(kIbaProfiles);++i) if(kIbaProfiles[i].xlat==kXlat0947B){
        g_iba_profile=&kIbaProfiles[i];
        assert(cm_offset(0x6c8)==0x6c0 && lm_slot(14)==13);
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/"profile.exe"
    data = Path(tmp)/"image.bin"
    data.write_bytes(mem)
    subprocess.run(["g++", "-std=c++98", "-I", str(plugin), "-x","c++","-","-o",str(exe)],
                   input=code, text=True, check=True)
    subprocess.run([exe, data], check=True)
print("PASS B0909 selection, 24 negative controls, executor, layers, keys and offsets")
