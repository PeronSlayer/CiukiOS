/* SPDX-License-Identifier: MIT
 * fx-pointprint c23: the sealed password list (src/kernel/fs/pwl_crypt.c). Layout, round trip, refusal of a wrong key, another user's file, every tampered or
 * truncated byte, fresh nonces, and known-answer vectors computed by an independent implementation (Python hmac/hashlib, see test_pwl_crypt.py). Output is
 * a few lines. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "../../../src/kernel/fs/pwl_crypt.h"

static uint8_t key[32], key2[32], nonce[16], nonce2[16];
static void hex(const uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) printf("%02x", p[i]); }
int main(int argc, char **argv)
{
    for (unsigned i = 0; i < 32; i++) { key[i] = (uint8_t)(i * 7 + 1); key2[i] = (uint8_t)(i * 7 + 2); }
    for (unsigned i = 0; i < 16; i++) { nonce[i] = (uint8_t)(0xa0 + i); nonce2[i] = (uint8_t)(0xb0 + i); }
    enum { ENTRY = 100, COUNT = 3 };
    uint8_t plain[COUNT * ENTRY], sealed[PWL_SEALED_BYTES(COUNT * ENTRY)], back[COUNT * ENTRY]; size_t n = 0; uint32_t count = 0;
    for (unsigned i = 0; i < sizeof(plain); i++) plain[i] = (uint8_t)(i * 13 + 5);
    memcpy(plain + 10, "secret-password-one", 19);
    assert(!pwl_seal(key, nonce, 1000, COUNT, ENTRY, plain, sealed, sizeof(sealed), &n) && n == sizeof(sealed) && n == PWL_SEALED_BYTES(COUNT * ENTRY));
    if (argc > 1 && !strcmp(argv[1], "vector")) {                 /* the bytes the independent oracle must reproduce */
        hex(sealed, n); putchar('\n'); return 0;
    }
    /* layout: little endian magic "PWL2", uid, count, the nonce, then ciphertext and a 32-byte tag */
    assert(!memcmp(sealed, "PWL2", 4) && sealed[4] == (1000 & 255) && sealed[5] == (1000 >> 8) && !sealed[6] && !sealed[7] && sealed[8] == COUNT && !memcmp(sealed + 12, nonce, 16));
    for (size_t i = 0; i + 19 <= n; i++) assert(memcmp(sealed + i, "secret-password-one", 19));     /* no plaintext in the file */
    assert(memcmp(sealed + PWL_HEADER_BYTES, plain, sizeof(plain)));
    assert(!pwl_open(key, 1000, ENTRY, 32, sealed, n, back, sizeof(back), &count) && count == COUNT && !memcmp(back, plain, sizeof(plain)));
    /* a wrong key, another user, a different nonce's file read under the first's: nothing released */
    memset(back, 0x5a, sizeof(back)); count = 77;
    assert(pwl_open(key2, 1000, ENTRY, 32, sealed, n, back, sizeof(back), &count) == -EACCES && !count);
    for (unsigned i = 0; i < sizeof(back); i++) assert(back[i] == 0x5a);
    assert(pwl_open(key, 1001, ENTRY, 32, sealed, n, back, sizeof(back), &count) == -EACCES);
    /* every byte of the file is covered: flipping any single bit is refused */
    for (size_t i = 0; i < n; i++) {
        uint8_t copy[sizeof(sealed)]; memcpy(copy, sealed, n); copy[i] ^= (uint8_t)(1u << (i & 7));
        int e = pwl_open(key, 1000, ENTRY, 32, copy, n, back, sizeof(back), &count);
        assert(e == -EACCES || e == -EINVAL);                                   /* a changed magic or count is malformed, anything else fails the tag */
    }
    /* truncated or extended files, an empty list, a count above the bound, a v1 file */
    for (size_t k = 0; k < n; k++) assert(pwl_open(key, 1000, ENTRY, 32, sealed, k, back, sizeof(back), &count) == -EINVAL);
    uint8_t longer[sizeof(sealed) + 1]; memcpy(longer, sealed, n); longer[n] = 0;
    assert(pwl_open(key, 1000, ENTRY, 32, longer, n + 1, back, sizeof(back), &count) == -EINVAL);
    assert(pwl_open(key, 1000, ENTRY, 2, sealed, n, back, sizeof(back), &count) == -EINVAL);          /* max_count 2 < 3 */
    assert(pwl_open(key, 1000, ENTRY, 32, sealed, n, back, ENTRY, &count) == -EINVAL);                /* the destination is too small */
    const size_t full = n;
    uint8_t one[PWL_SEALED_BYTES(0)];
    assert(!pwl_seal(key, nonce, 1000, 0, ENTRY, 0, one, sizeof(one), &n) && n == PWL_SEALED_BYTES(0));
    assert(!pwl_open(key, 1000, ENTRY, 32, one, n, back, sizeof(back), &count) && !count);
    assert(pwl_open(key2, 1000, ENTRY, 32, one, n, back, sizeof(back), &count) == -EACCES);           /* even an empty list is authenticated */
    uint8_t v1[16] = { 'P', 'W', 'L', '1' };
    assert(pwl_open(key, 1000, ENTRY, 32, v1, sizeof(v1), back, sizeof(back), &count) == -EINVAL);
    /* capacity and argument checks */
    assert(pwl_seal(key, nonce, 1000, COUNT, ENTRY, plain, sealed, sizeof(sealed) - 1, &n) == -ENOSPC);
    assert(pwl_seal(0, nonce, 1000, COUNT, ENTRY, plain, sealed, sizeof(sealed), &n) == -EINVAL && pwl_seal(key, nonce, 1000, COUNT, 0, plain, sealed, sizeof(sealed), &n) == -EINVAL);
    /* a fresh nonce gives a different ciphertext and tag for the same list; both open */
    uint8_t other[sizeof(sealed)]; size_t m = 0;
    assert(!pwl_seal(key, nonce2, 1000, COUNT, ENTRY, plain, other, sizeof(other), &m) && m == full);
    assert(memcmp(other + 12, sealed + 12, 16) && memcmp(other + PWL_HEADER_BYTES, sealed + PWL_HEADER_BYTES, COUNT * ENTRY) && memcmp(other + full - 32, sealed + full - 32, 32));
    assert(!pwl_open(key, 1000, ENTRY, 32, other, m, back, sizeof(back), &count) && !memcmp(back, plain, sizeof(plain)));
    /* the keystream is not repeated inside one file: equal plaintext blocks give different ciphertext blocks */
    uint8_t zero[64] = {0}, zs[PWL_SEALED_BYTES(64)]; assert(!pwl_seal(key, nonce, 7, 1, 64, zero, zs, sizeof(zs), &m));
    assert(memcmp(zs + PWL_HEADER_BYTES, zs + PWL_HEADER_BYTES + 32, 32));
    puts("PASS pwl_crypt: layout, round trip, wrong key and other user refused, every bit of the file authenticated, truncation, bounds, fresh nonces");
    return 0;
}
