#ifndef AA_VIDEO_H
#define AA_VIDEO_H
#include <stddef.h>
#include <stdint.h>
#include "aa_core.h"
int av_open(aa_log_fn log,unsigned width,unsigned height);
/* 0 ok; -2 this message dropped (bad/unwanted content; next picture must be
   an IDR), -3 harmless message dropped (SEI/AUD alone), -1 adapter closed or failed. av_reject_reason() says why. */
int av_push(int id,const unsigned char *data,size_t size);
const char *av_reject_reason(void);
void av_native_config(const unsigned char *data,size_t size);
unsigned char *av_native_begin(size_t size,int idr,uint64_t received_us);
void av_native_commit(void);
void av_close(void);
int av_failed(void);
void av_fail(const char *reason);
int av_native_start(aa_log_fn log,unsigned width,unsigned height);
int av_native_stop(void);
int av_native_want_idr(void);
int av_native_backlog(void);
#endif
