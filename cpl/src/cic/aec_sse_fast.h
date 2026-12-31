/* The car's libsse.so with its transform, fused filter and deferred weight adaptation, peak tracker, and hot scalar
 * routines done by aec_fast.c, aec_sse_fuse.c, and aec_sse_lib.c for identical echo cancellation output at lower CPU
 * and cache cost. The CIC's own file is not touched: a copy of it is changed and loaded instead. */
#ifndef CIC_AEC_SSE_FAST_H
#define CIC_AEC_SSE_FAST_H

#include <stddef.h>
#include <stdint.h>

#define AEC_SSE_PROCESS 0xc0c0             /* sseProcess in the library, to find where it was loaded */

/* Changes the library's bytes, read from its file. 0, or -1: not the version known here, nothing changed. */
int aec_sse_fast_patch(uint8_t *file, size_t size);
/* The changed library, loaded at base: gives it our functions. 0; -1: not the changed one, or no memory. Before its first use. */
int aec_sse_fast_bind(uint8_t *base);
/* 1: the library asked for a transform of another size than aec_fast.c's, and what it got is zeros. */
int aec_sse_fast_failed(void);
/* Drops any pending deferred weight adaptation without applying it; call around library instance teardown/creation. */
void aec_sse_fast_forget(void);

#endif
