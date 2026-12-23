/* The session packs validated NALs directly in the single-producer ring.
 * Only commit publishes them to cicaalive. Never wait for the reader. */
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <pthread.h>
#include <fcntl.h>
#include <time.h>
#ifndef CICAA_HOST_TEST
#include <sys/mman.h>
#endif
#include "aa_video.h"
#include "aa_ring.h"
#include <unistd.h>
static struct {
    uint32_t next_wpos; int live; aa_log_fn log; ring_hdr *r; int need_idr;
    unsigned long logged_drop;
} n;
static uint64_t now_us(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64_t)t.tv_sec*1000000u+(uint64_t)t.tv_nsec/1000u;
}
void av_native_config(const unsigned char *data,size_t size)
{
    ring_hdr *r=n.r;
    memcpy(r->cfg,data,size);
    r->cfg_len=(uint32_t)size;
    __asm__ __volatile__("" ::: "memory");
    r->cfg_gen++;
    n.need_idr=1;
    if(n.log)n.log("V47 ring: avcC %u bytes gen=%u",(unsigned)size,(unsigned)r->cfg_gen);
}
/* av_push holds the producer lock through commit. Keep a four-byte gap
 * so that empty and full cannot have the same indices. */
unsigned char *av_native_begin(size_t size,int idr,uint64_t received_us)
{
    ring_hdr *r=n.r;
    ring_rec h;
    uint32_t need=(uint32_t)((sizeof h+size+3)&~3u), w=r->wpos, rd=r->rpos;
    unsigned char *data=(unsigned char *)(r+1);
    if((n.need_idr && !idr) || !r->reader_pid || need>r->size/2) goto drop;
    if(w>=rd) {
        if(need+(rd==0?4u:0u)>r->size-w) {
            uint32_t m=REC_WRAP;
            if(need+4>rd) goto drop;
            memcpy(data+w,&m,4);w=0;
        }
    } else if(need+4>rd-w) goto drop;
    memset(&h,0,sizeof h);h.kind=REC_FRAME;h.len=(uint32_t)size;h.idr=idr;
    h.pts_us=received_us ? received_us : now_us();
    memcpy(data+w,&h,sizeof h);
    n.next_wpos=w+need==r->size ? 0 : w+need;
    return data+w+sizeof h;
drop:
    r->frames_drop++;r->frames_in++;n.need_idr=1;
    if(r->reader_pid && r->frames_drop-n.logged_drop>=30 && n.log){
        n.logged_drop=r->frames_drop;
        n.log("V47 ring: drops=%u",(unsigned)r->frames_drop);
    }
    return NULL;
}
void av_native_commit(void)
{
    __asm__ __volatile__("" ::: "memory");
    n.r->wpos=n.next_wpos;
    n.r->frames_in++;
    n.need_idr=0;
}
#ifndef CICAA_HOST_TEST
int av_native_start(aa_log_fn log,unsigned w,unsigned h)
{
    int fd; void *m;
    if(n.live) return -1;
    n.log=log;
    if(!n.r) {
        fd=shm_open(RING_NAME,O_RDWR|O_CREAT,0666);
        if(fd<0){log("V47 ring shm_open failed");return -1;}
        if(ftruncate(fd,(long)RING_BYTES)){log("V47 ring ftruncate failed");close(fd);return -1;}
        m=mmap(0,RING_BYTES,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);close(fd);
        if(m==MAP_FAILED){log("V47 ring mmap failed");return -1;}
        n.r=m;
        if(n.r->magic!=RING_MAGIC){memset(n.r,0,sizeof *n.r);n.r->size=RING_DATA;n.r->magic=RING_MAGIC;}
    }
    n.r->width=w;n.r->height=h;n.r->cfg_len=0;n.need_idr=1;n.logged_drop=0;
    n.live=1;
    log("V47 LIVE1 ring %s %ux%u ready (reader pid=%u)",RING_NAME,w,h,(unsigned)n.r->reader_pid);
    return 0;
}
int av_native_stop(void)
{
    if(!n.live) return 0;
    n.live=0;
    if(n.r){n.r->cfg_len=0;n.r->cfg_gen++;}
    return 0;
}
#endif
/* AA video pacing: pictures received but not yet decoded by the DSP.
   -1 = no reader (ack at once). */
int av_native_backlog(void)
{
    if(!n.r || !n.r->reader_pid) return -1;
    return (int)(n.r->frames_in - n.r->frames_drop - n.r->frames_done);
}
/* aa_core asks: should we poke the phone for a new IDR (reader attached late)? */
int av_native_want_idr(void)
{
    if(!n.r || !n.r->want_idr) return 0;
    n.r->want_idr=0;return 1;
}
