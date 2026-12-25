/* Random bytes for the engine on AROS systems without a system source
 * (PKG_ENTROPY_JENT: the ABIv11 distributions): Mbed TLS's CTR_DRBG, seeded
 * and reseeded from the jitterentropy collector (entropy_jent.c).
 *
 * The collector takes about a tenth of a second for each read, however short,
 * and an installation asks about a hundred times for a few bytes (names of
 * temporary files, operation ids). The generator asks the collector for a
 * seed once, and again after every MBEDTLS_CTR_DRBG_RESEED_INTERVAL requests.
 *
 *   - Nothing is given out before a seed: a collector that fails its start-up
 *     or health test is a failure here, with no weaker source instead. The
 *     next request tries again.
 *   - A failed reseed is a failure too; the generator gives nothing more
 *     until a reseed succeeds.
 *   - One generator per process, used under a semaphore: PkgManager's tasks
 *     ask for bytes as well.
 *   - Its state is wiped at the end of the program.
 *
 * TLS does not use it: its connections keep generators of their own. */
#include <exec/semaphores.h>
#include <proto/exec.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/platform_util.h>
#include <stdlib.h>
#include "random_drbg.h"

int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen);

static struct SignalSemaphore lock;
static volatile int lock_ready;
static mbedtls_ctr_drbg_context drbg;
static int seeded, at_exit;

static void take(void)
{
    Forbid();
    if (!lock_ready) { InitSemaphore(&lock); lock_ready = 1; }
    Permit();
    ObtainSemaphore(&lock);
}

static int collect(void *data, unsigned char *out, size_t len)
{
    size_t got = 0;
    int rc = mbedtls_hardware_poll(data, out, len, &got);
    if (rc == 0 && got != len)
        rc = MBEDTLS_ERR_CTR_DRBG_ENTROPY_SOURCE_FAILED;
    return rc;
}

void aros_random_shutdown(void)
{
    take();
    if (seeded) { mbedtls_ctr_drbg_free(&drbg); seeded = 0; }
    ReleaseSemaphore(&lock);
}

int aros_random(void *buf, size_t len)
{
    static const unsigned char pers[] = "arospkg engine";
    unsigned char *p = buf;
    size_t left = len;
    int rc = 0;

    take();
    if (!seeded) {
        mbedtls_ctr_drbg_init(&drbg);
        rc = mbedtls_ctr_drbg_seed(&drbg, collect, NULL, pers, sizeof pers - 1);
        if (rc) {
            mbedtls_ctr_drbg_free(&drbg);
        } else {
            seeded = 1;
            if (!at_exit && atexit(aros_random_shutdown) == 0)
                at_exit = 1;
        }
    }
    while (!rc && left > 0) {
        size_t k = left > MBEDTLS_CTR_DRBG_MAX_REQUEST ? MBEDTLS_CTR_DRBG_MAX_REQUEST : left;
        rc = mbedtls_ctr_drbg_random(&drbg, p, k);
        p += k;
        left -= k;
    }
    ReleaseSemaphore(&lock);
    if (rc) {
        mbedtls_platform_zeroize(buf, len);
        return -1;
    }
    return 0;
}
