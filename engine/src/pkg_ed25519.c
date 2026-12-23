/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 John Knipper
 *
 * Field elements are sixteen 16-bit limbs held in int64_t, as in TweetNaCl,
 * or five 51-bit limbs where the compiler multiplies to 128 bits.
 */

#include "pkg_ed25519.h"
#include "pkg_sha512.h"

#include <stdint.h>
#include <string.h>

typedef unsigned char u8;
/* PKG_ED25519_PORTABLE selects the plain form also where 128-bit products
 * exist: the tests hold the two against each other. */
#if defined(__SIZEOF_INT128__) && !defined(PKG_ED25519_PORTABLE)
#define FIELD_51
#endif

#ifdef FIELD_51
/* Field elements are five 51-bit limbs, multiplied with 128-bit products:
 * the same arithmetic modulo 2^255 - 19 as the portable form below, about
 * ten times as fast. Between multiplications a limb stays below 2^54. */
typedef uint64_t gf[5];
typedef unsigned __int128 u128;
#define MASK51 0x7ffffffffffffULL

static const gf gf0 = {0};
static const gf gf1 = {1};
static const gf D = {
    0x34dca135978a3ULL, 0x1a8283b156ebdULL, 0x5e7a26001c029ULL, 0x739c663a03cbbULL, 0x52036cee2b6ffULL };
static const gf D2 = {
    0x69b9426b2f159ULL, 0x35050762add7aULL, 0x3cf44c0038052ULL, 0x6738cc7407977ULL, 0x2406d9dc56dffULL };
static const gf X = {
    0x62d608f25d51aULL, 0x412a4b4f6592aULL, 0x75b7171a4b31dULL, 0x1ff60527118feULL, 0x216936d3cd6e5ULL };
static const gf Y = {
    0x6666666666658ULL, 0x4ccccccccccccULL, 0x1999999999999ULL, 0x3333333333333ULL, 0x6666666666666ULL };
static const gf I = {
    0x61b274a0ea0b0ULL, 0xd5a5fc8f189dULL, 0x7ef5e9cbd0c60ULL, 0x78595a6804c9eULL, 0x2b8324804fc1dULL };
#else
typedef int64_t gf[16];

static const gf gf0 = {0};
static const gf gf1 = {1};
static const gf D = {
    0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070,
    0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203 };
static const gf D2 = {
    0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0,
    0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406 };
static const gf X = {
    0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c,
    0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169 };
static const gf Y = {
    0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666,
    0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666 };
static const gf I = {
    0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43,
    0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83 };
#endif
/* The group order, little-endian. */
static const int64_t L[32] = {
    0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58,
    0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10 };

#ifdef FIELD_51
static void set25519(gf r, const gf a)
{
    int i;
    for (i = 0; i < 5; i++) r[i] = a[i];
}

static void car25519(gf o)
{
    int i;
    for (i = 0; i < 4; i++) {
        o[i + 1] += o[i] >> 51;
        o[i] &= MASK51;
    }
    o[0] += 19 * (o[4] >> 51);
    o[4] &= MASK51;
}

static void sel25519(gf p, gf q, int b)
{
    uint64_t t, c = (uint64_t)0 - (uint64_t)b;
    int i;
    for (i = 0; i < 5; i++) {
        t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

static void pack25519(u8 *o, const gf n)
{
    gf t;
    uint64_t q, w;
    int i, bit = 0, k = 0;
    set25519(t, n);
    car25519(t); car25519(t); car25519(t);
    /* q = 1 when t is not below the prime; then t + 19q loses bit 255. */
    q = (t[0] + 19) >> 51;
    for (i = 1; i < 5; i++) q = (t[i] + q) >> 51;
    t[0] += 19 * q;
    for (i = 0; i < 4; i++) {
        t[i + 1] += t[i] >> 51;
        t[i] &= MASK51;
    }
    t[4] &= MASK51;
    for (i = 0; i < 32; i++) o[i] = 0;
    for (i = 0; i < 5; i++)
        for (w = t[i], bit = 0; bit < 51; bit++, k++)
            o[k >> 3] |= (u8)(((w >> bit) & 1) << (k & 7));
}

static uint64_t load64(const u8 *n)
{
    uint64_t v = 0;
    int i;
    for (i = 7; i >= 0; i--) v = v << 8 | n[i];
    return v;
}

static void unpack25519(gf o, const u8 *n)
{
    o[0] = load64(n) & MASK51;
    o[1] = (load64(n + 6) >> 3) & MASK51;
    o[2] = (load64(n + 12) >> 6) & MASK51;
    o[3] = (load64(n + 19) >> 1) & MASK51;
    o[4] = (load64(n + 24) >> 12) & MASK51;
}

static void A(gf o, const gf a, const gf b) { int i; for (i = 0; i < 5; i++) o[i] = a[i] + b[i]; }

/* Eight times the prime is added first, so no limb goes below zero. */
static void Z(gf o, const gf a, const gf b)
{
    int i;
    o[0] = a[0] + 0x3fffffffffff68ULL - b[0];
    for (i = 1; i < 5; i++) o[i] = a[i] + 0x3ffffffffffff8ULL - b[i];
    car25519(o);
}

static void M(gf o, const gf a, const gf b)
{
    uint64_t b1 = 19 * b[1], b2 = 19 * b[2], b3 = 19 * b[3], b4 = 19 * b[4], c;
    u128 t0 = (u128)a[0] * b[0] + (u128)a[1] * b4 + (u128)a[2] * b3 + (u128)a[3] * b2 + (u128)a[4] * b1;
    u128 t1 = (u128)a[0] * b[1] + (u128)a[1] * b[0] + (u128)a[2] * b4 + (u128)a[3] * b3 + (u128)a[4] * b2;
    u128 t2 = (u128)a[0] * b[2] + (u128)a[1] * b[1] + (u128)a[2] * b[0] + (u128)a[3] * b4 + (u128)a[4] * b3;
    u128 t3 = (u128)a[0] * b[3] + (u128)a[1] * b[2] + (u128)a[2] * b[1] + (u128)a[3] * b[0] + (u128)a[4] * b4;
    u128 t4 = (u128)a[0] * b[4] + (u128)a[1] * b[3] + (u128)a[2] * b[2] + (u128)a[3] * b[1] + (u128)a[4] * b[0];
    t1 += (uint64_t)(t0 >> 51); o[0] = (uint64_t)t0 & MASK51;
    t2 += (uint64_t)(t1 >> 51); o[1] = (uint64_t)t1 & MASK51;
    t3 += (uint64_t)(t2 >> 51); o[2] = (uint64_t)t2 & MASK51;
    t4 += (uint64_t)(t3 >> 51); o[3] = (uint64_t)t3 & MASK51;
    c = (uint64_t)(t4 >> 51);   o[4] = (uint64_t)t4 & MASK51;
    /* c is below 2^64 / 19: a limb of an input is below 2^54. */
    o[0] += 19 * c;
    o[1] += o[0] >> 51;
    o[0] &= MASK51;
}

#else
static void set25519(gf r, const gf a)
{
    int i;
    for (i = 0; i < 16; i++) r[i] = a[i];
}

static void car25519(gf o)
{
    int i;
    int64_t c;
    for (i = 0; i < 16; i++) {
        o[i] += 65536;
        c = o[i] >> 16;
        if (i < 15)
            o[i + 1] += c - 1;
        else
            o[0] += 38 * (c - 1);
        o[i] -= c * 65536;
    }
}

static void sel25519(gf p, gf q, int b)
{
    int64_t t, c = ~((int64_t)b - 1);
    int i;
    for (i = 0; i < 16; i++) {
        t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

static void pack25519(u8 *o, const gf n)
{
    int i, j, b;
    gf m, t;
    set25519(t, n);
    car25519(t); car25519(t); car25519(t);
    for (j = 0; j < 2; j++) {
        m[0] = t[0] - 0xffed;
        for (i = 1; i < 15; i++) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        b = (int)((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        sel25519(t, m, 1 - b);
    }
    for (i = 0; i < 16; i++) {
        o[2 * i] = (u8)(t[i] & 0xff);
        o[2 * i + 1] = (u8)((t[i] >> 8) & 0xff);
    }
}

static void unpack25519(gf o, const u8 *n)
{
    int i;
    for (i = 0; i < 16; i++) o[i] = (int64_t)n[2 * i] + ((int64_t)n[2 * i + 1] * 256);
    o[15] &= 0x7fff;
}

static void A(gf o, const gf a, const gf b) { int i; for (i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void Z(gf o, const gf a, const gf b) { int i; for (i = 0; i < 16; i++) o[i] = a[i] - b[i]; }

static void M(gf o, const gf a, const gf b)
{
    int64_t t[31];
    int i, j;
    for (i = 0; i < 31; i++) t[i] = 0;
    for (i = 0; i < 16; i++)
        for (j = 0; j < 16; j++)
            t[i + j] += a[i] * b[j];
    for (i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
    for (i = 0; i < 16; i++) o[i] = t[i];
    car25519(o);
    car25519(o);
}
#endif

static int vn32(const u8 *x, const u8 *y)
{
    unsigned d = 0;
    int i;
    for (i = 0; i < 32; i++) d |= (unsigned)(x[i] ^ y[i]);
    return (int)((1u & ((d - 1u) >> 8)) - 1u);   /* 0 equal, -1 differ */
}

static int neq25519(const gf a, const gf b)
{
    u8 c[32], d[32];
    pack25519(c, a);
    pack25519(d, b);
    return vn32(c, d);
}

static u8 par25519(const gf a)
{
    u8 d[32];
    pack25519(d, a);
    return (u8)(d[0] & 1);
}

static void S(gf o, const gf a) { M(o, a, a); }

static void inv25519(gf o, const gf in)
{
    gf c;
    int a;
    set25519(c, in);
    for (a = 253; a >= 0; a--) {
        S(c, c);
        if (a != 2 && a != 4) M(c, c, in);
    }
    set25519(o, c);
}

static void pow2523(gf o, const gf in)
{
    gf c;
    int a;
    set25519(c, in);
    for (a = 250; a >= 0; a--) {
        S(c, c);
        if (a != 1) M(c, c, in);
    }
    set25519(o, c);
}

static void add(gf p[4], gf q[4])
{
    gf a, b, c, d, t, e, f, g, h;
    Z(a, p[1], p[0]);
    Z(t, q[1], q[0]);
    M(a, a, t);
    A(b, p[0], p[1]);
    A(t, q[0], q[1]);
    M(b, b, t);
    M(c, p[3], q[3]);
    M(c, c, D2);
    M(d, p[2], q[2]);
    A(d, d, d);
    Z(e, b, a);
    Z(f, d, c);
    A(g, d, c);
    A(h, b, a);
    M(p[0], e, f);
    M(p[1], h, g);
    M(p[2], g, f);
    M(p[3], e, h);
}

static void cswap(gf p[4], gf q[4], u8 b)
{
    int i;
    for (i = 0; i < 4; i++) sel25519(p[i], q[i], b);
}

static void pack(u8 *r, gf p[4])
{
    gf tx, ty, zi;
    inv25519(zi, p[2]);
    M(tx, p[0], zi);
    M(ty, p[1], zi);
    pack25519(r, ty);
    r[31] ^= (u8)(par25519(tx) << 7);
}

static void scalarmult(gf p[4], gf q[4], const u8 *s)
{
    int i;
    set25519(p[0], gf0);
    set25519(p[1], gf1);
    set25519(p[2], gf1);
    set25519(p[3], gf0);
    for (i = 255; i >= 0; --i) {
        u8 b = (u8)((s[i / 8] >> (i & 7)) & 1);
        cswap(p, q, b);
        add(q, p);
        add(p, p);
        cswap(p, q, b);
    }
}

static void dbl(gf p[4])
{
    gf a, b, c, e, f, g, h;
    S(a, p[0]);
    S(b, p[1]);
    S(c, p[2]);
    A(c, c, c);
    A(h, a, b);
    A(e, p[0], p[1]);
    S(e, e);
    Z(e, h, e);
    Z(g, a, b);
    A(f, c, g);
    M(p[0], e, f);
    M(p[1], g, h);
    M(p[2], f, g);
    M(p[3], e, h);
}

/* The same product four bits at a time. Its time depends on the scalar, so
 * it is for verification only, where nothing is secret. */
static void scalarmult_public(gf p[4], gf q[4], const u8 *s)
{
    gf t[16][4];
    int i, j;
    for (j = 0; j < 4; j++) {
        set25519(t[0][j], j == 1 || j == 2 ? gf1 : gf0);
        set25519(t[1][j], q[j]);
    }
    for (i = 2; i < 16; i++) {
        for (j = 0; j < 4; j++) set25519(t[i][j], t[i - 1][j]);
        add(t[i], t[1]);
    }
    for (j = 0; j < 4; j++) set25519(p[j], t[0][j]);
    for (i = 63; i >= 0; i--) {
        int n = (s[i / 2] >> (i & 1 ? 4 : 0)) & 15;
        if (i != 63) { dbl(p); dbl(p); dbl(p); dbl(p); }
        if (n) add(p, t[n]);
    }
}

static void base_point(gf q[4])
{
    set25519(q[0], X);
    set25519(q[1], Y);
    set25519(q[2], gf1);
    M(q[3], X, Y);
}

static void scalarbase(gf p[4], const u8 *s)
{
    gf q[4];
    base_point(q);
    scalarmult(p, q, s);
}

static void modL(u8 *r, int64_t x[64])
{
    int64_t carry;
    int i, j;
    for (i = 63; i >= 32; --i) {
        carry = 0;
        for (j = i - 32; j < i - 12; ++j) {
            x[j] += carry - 16 * x[i] * L[j - (i - 32)];
            carry = (x[j] + 128) >> 8;
            x[j] -= carry * 256;
        }
        x[j] += carry;
        x[i] = 0;
    }
    carry = 0;
    for (j = 0; j < 32; j++) {
        x[j] += carry - (x[31] >> 4) * L[j];
        carry = x[j] >> 8;
        x[j] &= 255;
    }
    for (j = 0; j < 32; j++) x[j] -= carry * L[j];
    for (i = 0; i < 32; i++) {
        x[i + 1] += x[i] >> 8;
        r[i] = (u8)(x[i] & 255);
    }
}

static void reduce(u8 *r)
{
    int64_t x[64];
    int i;
    for (i = 0; i < 64; i++) x[i] = (int64_t)r[i];
    for (i = 0; i < 64; i++) r[i] = 0;
    modL(r, x);
}

static void expand(u8 d[64], const u8 *seed)
{
    pkg_sha512(d, seed, 32);
    d[0] &= 248;
    d[31] &= 127;
    d[31] |= 64;
}

void pkg_ed25519_keypair(unsigned char pk[32], unsigned char sk[64],
                         const unsigned char seed[32])
{
    u8 d[64];
    gf p[4];
    expand(d, seed);
    scalarbase(p, d);
    pack(pk, p);
    memcpy(sk, seed, 32);
    memcpy(sk + 32, pk, 32);
}

void pkg_ed25519_sign(unsigned char sig[64], const unsigned char *msg, size_t len,
                      const unsigned char sk[64])
{
    u8 d[64], h[64], r[64];
    int64_t x[64];
    gf p[4];
    struct pkg_sha512 c;
    int i, j;

    expand(d, sk);

    pkg_sha512_init(&c);
    pkg_sha512_update(&c, d + 32, 32);
    pkg_sha512_update(&c, msg, len);
    pkg_sha512_final(&c, r);
    reduce(r);
    scalarbase(p, r);
    pack(sig, p);

    pkg_sha512_init(&c);
    pkg_sha512_update(&c, sig, 32);
    pkg_sha512_update(&c, sk + 32, 32);
    pkg_sha512_update(&c, msg, len);
    pkg_sha512_final(&c, h);
    reduce(h);

    for (i = 0; i < 64; i++) x[i] = 0;
    for (i = 0; i < 32; i++) x[i] = (int64_t)r[i];
    for (i = 0; i < 32; i++)
        for (j = 0; j < 32; j++)
            x[i + j] += (int64_t)h[i] * (int64_t)d[j];
    modL(sig + 32, x);
}

static int unpackneg(gf r[4], const u8 p[32])
{
    gf t, chk, num, den, den2, den4, den6;
    set25519(r[2], gf1);
    unpack25519(r[1], p);
    S(num, r[1]);
    M(den, num, D);
    Z(num, num, r[2]);
    A(den, r[2], den);
    S(den2, den);
    S(den4, den2);
    M(den6, den4, den2);
    M(t, den6, num);
    M(t, t, den);
    pow2523(t, t);
    M(t, t, num);
    M(t, t, den);
    M(t, t, den);
    M(r[0], t, den);
    S(chk, r[0]);
    M(chk, chk, den);
    if (neq25519(chk, num)) M(r[0], r[0], I);
    S(chk, r[0]);
    M(chk, chk, den);
    if (neq25519(chk, num)) return -1;
    if (par25519(r[0]) == (p[31] >> 7)) Z(r[0], gf0, r[0]);
    M(r[3], r[0], r[1]);
    return 0;
}

/* Canonical encoding and prime-order subgroup membership. unpackneg accepts
 * y values reduced modulo p, and a small-order public key can otherwise
 * verify a signature without anyone knowing a signing secret. */
static int valid_point(gf out[4], const u8 encoded[32], int public_key)
{
    static const u8 prime[32] = {
        0xed, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f };
    static const u8 identity[32] = {1};
    u8 order[32], packed[32];
    gf q[4], product[4];
    int i;

    for (i = 31; i >= 0; i--) {
        u8 y = i == 31 ? (u8)(encoded[i] & 0x7f) : encoded[i];
        if (y < prime[i]) break;
        if (y > prime[i]) return -1;
    }
    if (i < 0 || unpackneg(out, encoded)) return -1;
    /* Zero x has only the even encoding. */
    if ((encoded[31] & 0x80) && !neq25519(out[0], gf0)) return -1;
    pack(packed, out);
    if (public_key && !vn32(packed, identity)) return -1;
    for (i = 0; i < 32; i++) order[i] = (u8)L[i];
    for (i = 0; i < 4; i++) set25519(q[i], out[i]);
    scalarmult_public(product, q, order);
    pack(packed, product);
    return vn32(packed, identity) ? -1 : 0;
}

/* S must be canonical: strictly below L. */
static int s_below_L(const u8 *s)
{
    int i;
    for (i = 31; i >= 0; i--) {
        if ((int64_t)s[i] < L[i]) return 1;
        if ((int64_t)s[i] > L[i]) return 0;
    }
    return 0;   /* equal to L */
}

int pkg_ed25519_verify(const unsigned char sig[64], const unsigned char *msg,
                       size_t len, const unsigned char pk[32])
{
    u8 t[32], h[64];
    gf p[4], q[4], b[4];
    struct pkg_sha512 c;

    if (!s_below_L(sig + 32)) return -1;
    if (valid_point(q, pk, 1)) return -1;
    if (valid_point(p, sig, 0)) return -1;

    pkg_sha512_init(&c);
    pkg_sha512_update(&c, sig, 32);
    pkg_sha512_update(&c, pk, 32);
    pkg_sha512_update(&c, msg, len);
    pkg_sha512_final(&c, h);
    reduce(h);
    scalarmult_public(p, q, h);
    base_point(b);
    scalarmult_public(q, b, sig + 32);
    add(p, q);
    pack(t, p);
    return vn32(sig, t) ? -1 : 0;
}
