/* Validate Annex-B before reserving shared ring space. */
#include "aa_ring.h"
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#ifndef CICAA_HOST_TEST
int access(const char *,int); /* unistd.h clashes with static lock */
#define F_OK 0
#endif
#include "aa_video.h"
#ifndef CICAA_HOST_TEST
#include "aa_baseline.h"
#include "aap_paths.h"
#include <stdio.h>
#include <time.h>
#endif
#define AV_LIMIT 262144
#define AV_PARAM 4096
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static unsigned width,height;
static int opened,error,need_idr,native_live;
static unsigned char sps[AV_PARAM],pps[AV_PARAM];
static size_t nsps,npps;
static aa_log_fn logger;
/* why the last av_push failed (static strings; read on the session thread right after) */
static const char *rej="";
const char *av_reject_reason(void) { return rej; }
void av_fail(const char *why) {
 pthread_mutex_lock(&lock); error=1; pthread_mutex_unlock(&lock);
 if(logger) logger("V13 ADAPTER_ERROR %s",why);
}
static size_t startcode(const unsigned char *p,size_t n,size_t i,size_t *prefix) {
 /* Both prefixes start with two zero bytes. A nonzero middle byte
    rules out two starts. Preserve the earliest possible 4-byte prefix. */
 while(i+2<n) {
  if(p[i+1]) {i+=2;continue;}
  if(!p[i]) {
   if(p[i+2]==1) {*prefix=3;return i;}
   if(i+3<n && p[i+2]==0 && p[i+3]==1) {*prefix=4;return i;}
  }
  ++i;
 }
 *prefix=0;return n;
}
int av_open(aa_log_fn log,unsigned w,unsigned h) {
 pthread_mutex_lock(&lock);
 if(opened || native_live || !w || !h || w>4096 || h>2160) {pthread_mutex_unlock(&lock);return -1;}
 logger=log; width=w; height=h; nsps=npps=0; error=0; need_idr=1; opened=1;
 pthread_mutex_unlock(&lock);
#ifndef CICAA_HOST_TEST
  if(av_native_start(log,width,height)) {av_fail("native start unavailable");av_close();return -1;}
  native_live=1;
#endif
 if(log)log("V13 adapter OPEN %ux%u: Annex-B -> avcC / length4, direct ring",w,h);
 return 0;
}
int av_push(int id,const unsigned char *in,size_t n) {
 /* Cache validated payload offsets. Very fragmented pictures still use
    the original bounded second pass, with no change to the NAL limit. */
 struct { size_t begin,len; } nal[32];
 unsigned nn=0;
 unsigned char tsps[AV_PARAM],tpps[AV_PARAM]; size_t sn,pn,off,prefix,pos,next,np,len,total=0;
 uint64_t received_us=0; int changed=0,saw_params=0,vcl=0,idr=0,rc=-1;
 unsigned char *dst;
#ifndef CICAA_HOST_TEST
 struct timespec arrival;
 if(!clock_gettime(CLOCK_MONOTONIC,&arrival))
  received_us=(uint64_t)arrival.tv_sec*1000000u+(uint64_t)arrival.tv_nsec/1000u;
#endif
 if(!in || (id!=0 && id!=1) || n>AV_LIMIT) return -1;
 off=id==0?8:0;if(n<=off)return -1;
 in+=off;n-=off;
 pthread_mutex_lock(&lock);
 if(!opened || error){rej="closed";rc=-1;goto done;};
 sn=nsps;pn=npps;memcpy(tsps,sps,sn);memcpy(tpps,pps,pn);
 pos=startcode(in,n,0,&prefix);if(pos==n){rej="no start code";rc=-2;goto done;};
 {size_t j;for(j=0;j<pos;j++)if(in[j]){rej="junk before start code";rc=-2;goto done;};}
 /* Validate whole message and stage parameter changes before touching queue. */
 while(pos<n) {
  size_t begin=pos+prefix;unsigned type;
  next=startcode(in,n,begin,&np);len=next-begin;
  while(len && in[begin+len-1]==0)len--;
  if(!len || (in[begin]&0x80)){rej="bad NAL header";rc=-2;goto done;};
  type=in[begin]&31;if(!type || type>23){rej="bad NAL type";rc=-2;goto done;};
  if(type==7 || type==8) {
   saw_params=1;
   if(len>AV_PARAM || len<(type==7?4u:2u)){rej="bad SPS/PPS size";rc=-2;goto done;};
   if(type==7) {if(sn!=len || memcmp(tsps,in+begin,len))changed=1;memcpy(tsps,in+begin,len);sn=len;}
   else {if(pn!=len || memcmp(tpps,in+begin,len))changed=1;memcpy(tpps,in+begin,len);pn=len;}
  } else {
   if(len>AV_LIMIT-4 || total>AV_LIMIT-4-len){rej="too big";rc=-2;goto done;};
   if(nn<32) {nal[nn].begin=begin;nal[nn].len=len;}
   ++nn;
   total+=4+len;
   if(type>=1 && type<=5)vcl=1;
   if(type==5)idr=1;
  }
  pos=next;prefix=np;
 }
 if(!vcl && (total || !saw_params)){rej="no picture (SEI/AUD only)";rc=-3;goto done;}; /* never ACK and discard a standalone SEI/AUD */
 if(vcl && (!sn || !pn || ((need_idr || changed) && !idr))){rej="P frame while IDR needed";rc=-2;goto done;};
 if(id==1 && vcl){rej="untimestamped picture";rc=-2;goto done;}; /* untimestamped media cannot acquire an invented PTS */
 if(changed && sn && pn) {
#ifndef CICAA_HOST_TEST
  {
   aa_sps v={0};
   int ok=aa_baseline(tsps,sn,tpps,pn,&v);
   if(logger)logger("AA SPS profile=%u level=%u %ux%u refs=%u baseline_ok=%d",
                    (unsigned)tsps[1],v.level,v.w,v.h,v.refs,ok);
   if(width==1280 && (!ok || v.w!=width || v.h!=height || sn+pn+8>110)) {
    FILE *f=fopen(AAP_SD_ONLY,"w"); if(f)fclose(f);
    if(logger)logger("AA unsupported HD parameters, SD on reconnect");
    {rej="unsupported HD SPS";rc=-1;goto done;};
   }
  }
#endif
  {
   unsigned char cfg[RING_CFGMAX];
   if(11+sn+pn>sizeof cfg){rej="avcC too big";goto done;}
   cfg[0]=1;memcpy(cfg+1,tsps+1,3);cfg[4]=0xff;cfg[5]=0xe1;
   cfg[6]=(unsigned char)(sn>>8);cfg[7]=(unsigned char)sn;memcpy(cfg+8,tsps,sn);
   cfg[8+sn]=1;cfg[9+sn]=(unsigned char)(pn>>8);cfg[10+sn]=(unsigned char)pn;
   memcpy(cfg+11+sn,tpps,pn);
   av_native_config(cfg,11+sn+pn);
  }
 }
 if(changed) {
  memcpy(sps,tsps,sn);nsps=sn;memcpy(pps,tpps,pn);npps=pn;need_idr=1;
 }
 if(vcl)need_idr=0; /* backend separately gates recovery after a ring drop */
 if(vcl && (dst=av_native_begin(total,idr,received_us))!=NULL) {
  size_t used=0;
  if(nn>32) pos=startcode(in,n,0,&prefix);
  {
   unsigned j=0;
   while(j<nn) {
    size_t begin;
    if(nn<=32) {begin=nal[j].begin;len=nal[j].len;}
    else {
     unsigned type;
     begin=pos+prefix;type=in[begin]&31;
     next=startcode(in,n,begin,&np);len=next-begin;while(len && in[begin+len-1]==0)len--;
     pos=next;prefix=np;
     if(type==7 || type==8) continue;
    }
    dst[used++]=(unsigned char)(len>>24);dst[used++]=(unsigned char)(len>>16);
    dst[used++]=(unsigned char)(len>>8);dst[used++]=(unsigned char)len;
    memcpy(dst+used,in+begin,len);used+=len;
    ++j;
   }
  }
  av_native_commit();
 }
 rc=0;
done:
 if(rc==-2)need_idr=1;
 pthread_mutex_unlock(&lock);return rc;
}
int av_failed(void) {
 int failed;pthread_mutex_lock(&lock);failed=opened && error;pthread_mutex_unlock(&lock);return failed;
}
void av_close(void) {
 pthread_mutex_lock(&lock);opened=0;pthread_mutex_unlock(&lock);
#ifndef CICAA_HOST_TEST
 if(native_live) {if(av_native_stop()) {av_fail("native stop did not finish; resources retained");return;}native_live=0;}
#endif
 pthread_mutex_lock(&lock);
 nsps=npps=0;pthread_mutex_unlock(&lock);
}
