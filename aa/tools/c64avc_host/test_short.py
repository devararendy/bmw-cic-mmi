"""Compare the CAVLC short codes with the full decoder at all reservoir offsets."""
from pathlib import Path
import subprocess
import tempfile

src = Path(__file__).resolve().parents[2] / "src/c64avc/src"
test = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "c64avc_cabac.c"
/* Compare the production P16 predictor against the general grid before
 * testing coefficient codes. Include intra, absent and cross-slice edges. */
static void check_p16(void) {
    static c64avc_dec_t dec;
    c64avc_mb_t mb;
    mvp_grid_t grid;
    unsigned mask, i, j;
    int ref;
    dec.cur_mb_w=3; dec.cur_slice_id=1;
    for(mask=0;mask<1296;++mask) {
        unsigned digits=mask;
        const c64avc_mb_nb_t *a, *b;
        for(i=0;i<4;++i) {
            c64avc_mb_nb_t *n=i ? &dec.top_mb[i-1] : &dec.left_mb;
            int r=(int)(digits%6)-2;
            digits/=6; n->slice_id=(r!=-2);
            for(j=0;j<4;++j) {
                n->ref_l0[j]=(int8_t)r;
                n->mv_l0[j][0]=(int16_t)(100*i+j+1);
                n->mv_l0[j][1]=(int16_t)(-32*(int)i-(int)j);
            }
        }
        a=dec.left_mb.slice_id ? &dec.left_mb : NULL;
        b=dec.top_mb[1].slice_id ? &dec.top_mb[1] : NULL;
        mvp_grid_init(&dec,1,1,a,b,&grid);
        for(ref=0;ref<4;++ref) {
            uint32_t v=cv_mvp16(&dec,1,1,a,b,ref,0);
            assert(v==mvp_partition(&grid,MB_P_16x16,0,4,ref));
            memset(&mb,0x55,sizeof mb);
            mb_reset(&mb);
            cv_set16(&mb,ref,3-ref,v);
            for(i=0;i<16;++i) {
                assert(LD_MV(mb.mv_l0[i])==v && mb.ref_l0[i]==ref && mb.dpb_slot[i]==3-ref);
                assert(!mb.mvd_abs[i][0] && !mb.mvd_abs[i][1]);
            }
        }
    }
}
/* Every code of up to 25 bits at every reservoir depth. Truncation
 * must fall back without touching the read position. */
static void check_ue(void) {
    unsigned char data[8]={0};
    unsigned k;
    for(k=0;k<8191;++k) {
        int bits, z=0, len;
        uint32_t t=k+1;
        while(t >>= 1) ++z;
        len=2*z+1;
        for(bits=0;bits<=32;++bits) {
            c64avc_cabac_t c={0};
            c.ptr=c.end=data+4;
            c.low=((k+1)<<(32-len)) | (0x55555555u>>len);
            if(bits<32) c.low&=bits ? ~0u<<(32-bits) : 0u;
            c.bits_left=bits;
            t=c.low;
            if(bits>=len) {
                assert(cv_ue_cached(&c)==(int)k);
                assert(c.low==(t<<len) && c.bits_left==bits-len);
            } else {
                assert(cv_ue_cached(&c)<0 && c.low==t && c.bits_left==bits);
            }
            assert(c.ptr==c.end && !c.overflow);
        }
    }
    puts("PASS 270303 cached Exp-Golomb cases");
}
int main(void) {
    unsigned char data[80]={0};
    unsigned hits=0, checks=0, fixed=0, sparse=0;
    int nc, bits, prefix, start;
    check_p16();
    check_ue();
    for(nc=0;nc<=16;++nc) for(bits=0;bits<=32;++bits)
    for(prefix=0;prefix<256;++prefix) for(start=0;start<=1;++start) {
        c64avc_cabac_t a={0}, b;
        int16_t x[16],y[16];
        int n,ref;
        memset(x,0x55,sizeof x); memcpy(y,x,sizeof x);
        a.ptr=data+4; a.end=data+sizeof data;
        a.bits_left=bits; a.low=((uint32_t)prefix<<24);
        if(bits<8) a.low&=bits ? ~0u<<(32-bits) : 0;
        b=a;
        n=cv_short_block(&a,nc,start,x);
        ++checks;
        if(n<0) {
            assert(a.low==b.low && a.bits_left==b.bits_left && a.ptr==b.ptr && !memcmp(x,y,sizeof x));
            continue;
        }
        ++hits;
        if(nc>=8 && !n) ++fixed;
        if(n && !x[start]) ++sparse;
        ref=cv_block_c(&b,nc,16-start,start,c64avc_zigzag_4x4,y,16);
        assert(ref==n && !memcmp(x,y,sizeof x));
        assert((a.ptr-b.ptr)*8==a.bits_left-b.bits_left);
        assert(cv_peek(&a,16)==cv_peek(&b,16));
    }
    /* Six-bit empty token in all nine fixed nC contexts. */
    assert(fixed==9*27*4*2);
    assert(sparse>0);
    {
        c64avc_cabac_t c={0};
        int16_t dst[16]={0};
        c.low=3u<<26; c.bits_left=6; c.end=data+4; c.ptr=data+5;
        assert(cv_short_block(&c,8,0,dst)<0 && c.bits_left==6);
        c.ptr=c.end; c.overflow=1;
        assert(cv_short_block(&c,8,0,dst)<0 && c.bits_left==6);
    }
    printf("PASS %u checks, %u direct decodes\n", checks,hits);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "short.exe"
    sources = [str(f) for f in src.glob("*.c") if f.name != "c64avc_cabac.c"]
    subprocess.run(["gcc", "-std=gnu99", "-O2", "-I", str(src), "-o", exe, *sources, "-x", "c", "-"],
                   input=test.encode(), check=True)
    subprocess.run([exe], check=True)
