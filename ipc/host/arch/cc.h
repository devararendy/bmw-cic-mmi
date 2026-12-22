/* lwIP platform glue for the host bench (macOS / Linux, little-endian). */
#ifndef IPC_HOST_ARCH_CC_H
#define IPC_HOST_ARCH_CC_H

#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>

#define LWIP_TIMEVAL_PRIVATE 0
#define LWIP_ERRNO_STDINCLUDE 1
#ifndef BYTE_ORDER
#define BYTE_ORDER LITTLE_ENDIAN
#endif
#define LWIP_PLATFORM_DIAG(x) do { printf x; } while (0)
#define LWIP_PLATFORM_ASSERT(x) do { fprintf(stderr, "lwIP assert: %s (%s:%d)\n", (x), __FILE__, __LINE__); abort(); } while (0)
#define LWIP_RAND() ((unsigned int)arc4random())

#endif
