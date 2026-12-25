/* The generator of tls/random_drbg.c over a collector this test controls. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mbedtls/ctr_drbg.h>
#include "random_drbg.h"
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static int calls, fails, shortread;
int mbedtls_hardware_poll(void *data, unsigned char *out, size_t len, size_t *olen);
int mbedtls_hardware_poll(void *data, unsigned char *out, size_t len, size_t *olen)
{
    size_t i;
    (void)data;
    calls++;
    *olen = 0;
    if (fails) return -0x003C;
    for (i = 0; i < len; i++) out[i] = (unsigned char)(calls * 37 + i);
    *olen = shortread ? len - 1 : len;
    return 0;
}

int main(void)
{
    unsigned char a[16], b[16], zero[3000] = {0}, big[3000];
    int i, seed;

    /* No source: nothing is given out, and the buffer holds nothing. */
    fails = 1; memset(a, 0xaa, sizeof a);
    CHECK(aros_random(a, sizeof a) == -1 && !memcmp(a, zero, sizeof a));
    CHECK(aros_random(a, sizeof a) == -1);
    /* A source that gives less than asked for is a failure too. */
    fails = 0; shortread = 1;
    CHECK(aros_random(a, sizeof a) == -1 && !memcmp(a, zero, sizeof a));
    /* It answers now: the next request succeeds. */
    shortread = 0; calls = 0;
    CHECK(aros_random(a, sizeof a) == 0 && aros_random(b, sizeof b) == 0 && memcmp(a, b, sizeof a));
    seed = calls;
    CHECK(seed >= 1 && seed <= 2);
    /* An installation's worth of requests asks the collector nothing. */
    for (i = 0; i < 200; i++) CHECK(aros_random(a, 16) == 0);
    CHECK(calls == seed);
    /* More than one request's worth of bytes. */
    CHECK(aros_random(big, sizeof big) == 0 && memcmp(big + 2900, zero, 100));
    /* The standard reseed, and one that fails until the source is back. */
    for (i = 0; i < MBEDTLS_CTR_DRBG_RESEED_INTERVAL; i++) CHECK(aros_random(a, 16) == 0);
    CHECK(calls == seed + 1);
    fails = 1;
    for (i = 0; i <= MBEDTLS_CTR_DRBG_RESEED_INTERVAL && aros_random(a, 16) == 0; i++) ;
    CHECK(i <= MBEDTLS_CTR_DRBG_RESEED_INTERVAL && !memcmp(a, zero, sizeof a));
    CHECK(aros_random(a, 16) == -1);
    fails = 0;
    CHECK(aros_random(a, 16) == 0);
    /* After the end a new generator is seeded. */
    calls = 0; aros_random_shutdown(); aros_random_shutdown();
    CHECK(aros_random(a, 16) == 0 && calls == seed);
    puts("ok");
    return 0;
}
