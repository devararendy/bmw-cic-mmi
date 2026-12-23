"""Compare start codes and test the production AVC ring across its cached NAL limit."""
from pathlib import Path
import subprocess
import tempfile

src = Path(__file__).resolve().parents[1] / 'src/libcicaa'
code = r"""
#include <assert.h>
#include <stdint.h>
#include <string.h>
#define CICAA_HOST_TEST
#include "aa_video.c"
#include "aa_video_native.c"
static size_t ref(const unsigned char *p,size_t n,size_t i,size_t *prefix) {
 for(;i+2<n;i++) if(p[i]==0 && p[i+1]==0) {
  if(p[i+2]==1) {*prefix=3;return i;}
  if(i+3<n && p[i+2]==0 && p[i+3]==1) {*prefix=4;return i;}
 }
 *prefix=0;return n;
}
int main(void) {
 static unsigned char data[262144];
 unsigned char cfg[]={0,0,0,1,0x67,66,2,31,0,0,1,0x68,1};
 ring_hdr *r=calloc(1,RING_BYTES);
 unsigned char *base=(unsigned char *)(r+1);
 assert(r); n.r=r; r->size=RING_DATA;r->reader_pid=1;
 ring_rec pkt;
 for (int m=0;m<65536;m++) {
  for(int i=0;i<8;i++) data[i]=(m>>(2*i))&3;
  for(int i=0;i<8;i++) {
   size_t a,b; assert(startcode(data,8,i,&a)==ref(data,8,i,&b) && a==b);
  }
 }
 assert(!av_open(NULL,1280,720));
 assert(!av_push(1,cfg,sizeof cfg) && r->cfg_gen==1 && r->cfg_len==17);
 for(int count=1;count<=65;count++) {
  unsigned n=8;
  memset(data,0,8);
  for(int j=0;j<count;j++){
   if(j==3) {memcpy(data+n,cfg,sizeof cfg); n+=sizeof cfg;}
   if(j%2) data[n++]=0;
   data[n++]=0;data[n++]=0;data[n++]=1;
   data[n++]=j?0x41:0x65;
   memset(data+n,0x51,1023);n+=1023;
  }
  assert(!av_push(0,data,n) && av_native_backlog()==1);
  if(r->wpos<r->rpos) {uint32_t m;memcpy(&m,base+r->rpos,4);assert(m==REC_WRAP);r->rpos=0;}
  memcpy(&pkt,base+r->rpos,sizeof pkt);
  assert(pkt.kind==REC_FRAME && pkt.idr && pkt.len==1028u*count);
  for(int j=0;j<count;j++){
   unsigned char *p=base+r->rpos+sizeof pkt+j*1028;
   assert(!p[0] && !p[1] && p[2]==4 && !p[3] && p[4]==(j?0x41:0x65));
   for(int k=5;k<1028;k++) assert(p[k]==0x51);
  }
  r->rpos=r->wpos;r->frames_done++;
 }
 data[11]=0x81;
 assert(av_push(0,data,16)==-2 && r->wpos==r->rpos);
 r->wpos=0;r->rpos=32;
 assert(!av_native_begin(8,1,1) && !r->wpos && r->frames_drop==1);
 r->rpos=36;
 assert(!av_native_begin(8,0,1));
 unsigned char *dst=av_native_begin(8,1,123);
 assert(dst && !r->wpos && !av_native_backlog());
 memset(dst,99,8);av_native_commit();
 assert(r->wpos==32 && av_native_backlog()==1);
 memcpy(&pkt,base,sizeof pkt);assert(pkt.pts_us==123 && dst[7]==99);
 r->reader_pid=0;
 assert(!av_native_begin(8,1,1) && av_native_backlog()==-1);
 r->reader_pid=1;r->rpos=32;
 assert(!av_native_begin(8,0,1));
 r->wpos=r->size-32;r->rpos=64;
 assert(av_native_begin(8,1,1));av_native_commit();assert(!r->wpos);
 av_close();free(r);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'video.exe'
    subprocess.run(['gcc','-O2','-pthread','-I',src,'-x','c','-','-o',exe],cwd=tmp,input=code.encode(),check=True)
    subprocess.run([exe],check=True)
print("PASS 524288 start-code comparisons and 1..65 NALs including SPS/PPS and IDR")
