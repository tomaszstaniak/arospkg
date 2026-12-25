#ifndef AROS_RANDOM_DRBG_H
#define AROS_RANDOM_DRBG_H
#include <stddef.h>
/* 0 and len random bytes in buf, or -1 and buf wiped. */
int aros_random(void *buf, size_t len);
/* Wipes the generator; the next aros_random() seeds a new one. */
void aros_random_shutdown(void);
#endif
