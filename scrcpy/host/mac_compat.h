/* Forced into every file of cic_test: macOS has no condition variables on CLOCK_MONOTONIC. */
#include <pthread.h>
#include <time.h>
#ifdef __APPLE__
#undef CLOCK_MONOTONIC
#define CLOCK_MONOTONIC CLOCK_REALTIME
#define pthread_condattr_setclock(a, c) ((void)(a), (void)(c), 0)
#endif
