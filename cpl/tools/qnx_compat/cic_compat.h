/* What CarPlay 2026.12.19 uses and the self-built toolchain's headers lack (build_gcc14.sh includes it first).
 * Every value and offset is the one in that release's own libcicplay.so, read from its calls: shm_open(.., 0x502, ..),
 * spawn flags 0xa400 / 0x2400, TimerTimeout(2, 0x50, ..), open(.., 0x80). */
#ifndef CIC_COMPAT_H
#define CIC_COMPAT_H
#ifndef __ASSEMBLER__
#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/mman.h>
#include <time.h>
#ifndef ENOTTY
#define ENOTTY 25
#endif
#ifndef O_EXCL
#define O_EXCL 0x400
#endif
#ifndef O_NONBLOCK
#define O_NONBLOCK 0x80
#endif
#ifndef PROT_EXEC          /* auxsrc: mmap64(.., 0x700, ..), msync(.., 0x1000006), msync(.., 0x1000004) */
#define PROT_EXEC 0x400
#endif
#ifndef MS_SYNC
#define MS_SYNC 2
#define MS_INVALIDATE 4
#define MS_INVALIDATE_ICACHE 0x1000000
#endif
#ifndef SPAWN_HOLD
#define SPAWN_HOLD 0x8000
#endif
#ifndef _NTO_TIMEOUT_SEND
#define _NTO_TIMEOUT_SEND 0x10
#define _NTO_TIMEOUT_REPLY 0x40
#endif
typedef uint64_t _Uint64t;
struct sigevent;
struct usbd_pipe;
int TimerTimeout(clockid_t, int, const struct sigevent *, const uint64_t *, uint64_t *);
int dup2(int, int);
int msync(void *, size_t, int);
int strncasecmp(const char *, const char *, size_t);
int shm_unlink(const char *);
int rmdir(const char *);
int usbd_reset_pipe(struct usbd_pipe *);
#endif
#endif
