/* Host test: the semaphore of random_drbg.c, counted. */
#include <assert.h>
struct SignalSemaphore { int held; };
