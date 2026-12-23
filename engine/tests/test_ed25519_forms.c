/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak
 *
 * The fast and the portable form of pkg_ed25519.c give the same bytes and
 * the same verdicts: for random keys and messages, for one changed bit
 * anywhere, and for encodings chosen to be difficult (small order, not
 * canonical, just below and above the prime). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "pkg_ed25519.h"
#define pkg_ed25519_keypair plain_keypair
#define pkg_ed25519_sign plain_sign
#define pkg_ed25519_verify plain_verify
#define PKG_ED25519_PORTABLE
#undef PKG_ED25519_H
#include "../src/pkg_ed25519.c"
#undef pkg_ed25519_keypair
#undef pkg_ed25519_sign
#undef pkg_ed25519_verify

static uint64_t seed_ = 0x9e3779b97f4a7c15u;
static void fill(unsigned char *p, size_t n)
{
    while (n--) {
        seed_ ^= seed_ << 13; seed_ ^= seed_ >> 7; seed_ ^= seed_ << 17;
        *p++ = (unsigned char)(seed_ >> 24);
    }
}
static int bad;
static void same(const char *what, int ok) { if (!ok) { printf("FAIL %s\n", what); bad++; } }

int main(void)
{
    static const unsigned char odd[][32] = {
        {0}, {1}, {2}, {0xec,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,0x7f},
        {0xed,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,0x7f},
        {0xee,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,0x7f},
        {255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255},
        {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0x80},
        {0x26,0xe8,0x95,0x8f,0xc2,0xb2,0x27,0xb0,0x45,0xc3,0xf4,0x89,0xf2,0xef,0x98,0xf0,0xd5,0xdf,0xac,0x05,0xd3,0xc6,0x33,0x39,0xb1,0x38,0x02,0x88,0x6d,0x53,0xfc,0x05},
        {0xc7,0x17,0x6a,0x70,0x3d,0x4d,0xd8,0x4f,0xba,0x3c,0x0b,0x76,0x0d,0x10,0x67,0x0f,0x2a,0x20,0x53,0xfa,0x2c,0x39,0xcc,0xc6,0x4e,0xc7,0xfd,0x77,0x92,0xac,0x03,0x7a}};
    unsigned char seed[32], pk[32], sk[64], pk2[32], sk2[64], sig[64], sig2[64], msg[96];
    int i, k;
    for (i = 0; i < 300; i++) {
        size_t n = (size_t)(i % 96);
        fill(seed, 32); fill(msg, sizeof msg);
        pkg_ed25519_keypair(pk, sk, seed); plain_keypair(pk2, sk2, seed);
        same("key", !memcmp(pk, pk2, 32) && !memcmp(sk, sk2, 64));
        pkg_ed25519_sign(sig, msg, n, sk); plain_sign(sig2, msg, n, sk);
        same("signature", !memcmp(sig, sig2, 64));
        same("own", !pkg_ed25519_verify(sig, msg, n, pk) && !plain_verify(sig, msg, n, pk));
        sig[i % 64] ^= (unsigned char)(1 << (i & 7));
        same("changed", pkg_ed25519_verify(sig, msg, n, pk) && plain_verify(sig, msg, n, pk));
        /* A random point is on the curve half of the time. */
        fill(pk, 32); fill(sig, 63); sig[63] = 0;
        same("random", pkg_ed25519_verify(sig, msg, n, pk) == plain_verify(sig, msg, n, pk));
    }
    for (i = 0; i < (int)(sizeof odd / 32); i++)
        for (k = 0; k < (int)(sizeof odd / 32); k++) {
            int a, b;
            memset(sig, 0, 64); memcpy(sig, odd[k], 32);
            a = pkg_ed25519_verify(sig, msg, 8, odd[i]); b = plain_verify(sig, msg, 8, odd[i]);
            same("difficult", a == b && a != 0);
        }
    printf(bad ? "%d differences\n" : "ed25519 forms agree\n", bad);
    return bad != 0;
}
