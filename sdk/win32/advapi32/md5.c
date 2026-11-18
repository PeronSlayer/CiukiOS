/* fx-inst-msi: ADVAPI32 MD5Init/MD5Update/MD5Final, the message digest of
 * RFC 1321 (https://www.rfc-editor.org/rfc/rfc1321) over the context layout
 * that NT's ADVAPI32 (forwarded to NTDLL) exports and Wine 10.0
 * dlls/msi/msi.c declares as struct md5_ctx: i[2] the message length in
 * bits (low, high), buf[4] the state A..D, in[64] the pending block,
 * digest[16] the result written by MD5Final. Wine 10.0's MSI hashes
 * unversioned files with it (MsiGetFileHash, the MsiFileHash table).
 * Freestanding: no C runtime.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#include "internal.h"

struct md5_ctx {
    uint32_t i[2];
    uint32_t buf[4];
    uint8_t in[64];
    uint8_t digest[16];
};
#if UINTPTR_MAX == 0xffffffffu
_Static_assert(sizeof(struct md5_ctx) == 104, "MD5_CTX i386 layout");
#endif

static uint32_t rotate(uint32_t x, unsigned n) { return x << n | x >> (32 - n); }
static uint32_t get32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
/* RFC 1321 section 3.4: the per-round shifts and T[i] = floor(2^32 |sin(i+1)|). */
static const uint8_t shifts[64] = {
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
    5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
    6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
static const uint32_t table[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
    0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
    0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};

static void transform(uint32_t state[4], const uint8_t block[64])
{
    uint32_t x[16], a = state[0], b = state[1], c = state[2], d = state[3];
    for (unsigned k = 0; k < 16; k++)
        x[k] = get32(block + 4 * k);
    for (unsigned k = 0; k < 64; k++) {
        uint32_t f;
        unsigned g;
        if (k < 16) {
            f = (b & c) | (~b & d);
            g = k;
        } else if (k < 32) {
            f = (b & d) | (c & ~d);
            g = (5 * k + 1) & 15;
        } else if (k < 48) {
            f = b ^ c ^ d;
            g = (3 * k + 5) & 15;
        } else {
            f = c ^ (b | ~d);
            g = (7 * k) & 15;
        }
        uint32_t next = d;
        d = c;
        c = b;
        b = b + rotate(a + f + table[k] + x[g], shifts[k]);
        a = next;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

void W32API MD5Init(struct md5_ctx *ctx)
{
    ctx->i[0] = ctx->i[1] = 0;
    ctx->buf[0] = 0x67452301;
    ctx->buf[1] = 0xefcdab89;
    ctx->buf[2] = 0x98badcfe;
    ctx->buf[3] = 0x10325476;
}

void W32API MD5Update(struct md5_ctx *ctx, const uint8_t *data, uint32_t length)
{
    uint32_t used = (ctx->i[0] >> 3) & 63;
    uint32_t low = ctx->i[0] + (length << 3);
    if (low < ctx->i[0])
        ctx->i[1]++;
    ctx->i[1] += length >> 29;
    ctx->i[0] = low;
    while (length) {
        uint32_t take = 64 - used < length ? 64 - used : length;
        for (uint32_t k = 0; k < take; k++)
            ctx->in[used + k] = data[k];
        data += take;
        length -= take;
        used += take;
        if (used == 64) {
            transform(ctx->buf, ctx->in);
            used = 0;
        }
    }
}

void W32API MD5Final(struct md5_ctx *ctx)
{
    uint8_t bits[8];
    for (unsigned k = 0; k < 4; k++) {
        bits[k] = (uint8_t)(ctx->i[0] >> (8 * k));
        bits[4 + k] = (uint8_t)(ctx->i[1] >> (8 * k));
    }
    static const uint8_t pad[64] = {0x80};
    uint32_t used = (ctx->i[0] >> 3) & 63;
    MD5Update(ctx, pad, used < 56 ? 56 - used : 120 - used);
    MD5Update(ctx, bits, 8);
    for (unsigned k = 0; k < 16; k++)
        ctx->digest[k] = (uint8_t)(ctx->buf[k / 4] >> (8 * (k % 4)));
}
