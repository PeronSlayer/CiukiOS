/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 21 (lead decision 5): the getentropy of sdk/mesa-historical/pe_runtime.c, the system random source of the
 * Expat inside ciukigl-s3v.dll (Expat's own provider random_getentropy.c calls it). It is built exactly as the module
 * builds it (the i386 unit itself, #included), over a model of msvcrt's rand_s: what it returns is rand_s's bytes in
 * order, a word at a time, little endian, never more than asked, nothing when the count is over 256 (the POSIX 2024 and
 * Linux getentropy(3) limit, EINVAL) or when rand_s fails (EIO). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define __cdecl __attribute__((cdecl))
#include "../../sdk/mesa-historical/pe_runtime.c"

static unsigned calls, fail_at;
static unsigned next_word = 0x04030201u;
static int err;
int *__cdecl _errno(void) { return &err; }
int __cdecl rand_s(unsigned int *out)
{
    if (++calls == fail_at) return 22;
    *out = next_word;
    next_word += 0x04040404u;
    return 0;
}

int main(void)
{
    unsigned char b[300];
    memset(b, 0xee, sizeof b);
    calls = 0; err = 0;
    assert(getentropy(b, 0) == 0 && calls == 0 && b[0] == 0xee);              /* nothing asked, nothing drawn */
    assert(getentropy(b, 1) == 0 && b[0] == 0x01 && b[1] == 0xee && calls == 1);
    assert(getentropy(b, 6) == 0 && calls == 3 && b[0] == 0x05 && b[1] == 0x06 && b[2] == 0x07 && b[3] == 0x08 &&
           b[4] == 0x09 && b[5] == 0x0a && b[6] == 0xee);                       /* little endian words, the second one cut at 2 bytes */
    memset(b, 0xee, sizeof b);
    const unsigned first = next_word;
    assert(getentropy(b, 256) == 0 && calls == 3 + 64 && b[256] == 0xee);
    for (unsigned i = 0; i < 256; ++i)                                         /* the words follow one another, in order */
        assert(b[i] == (unsigned char)((first + 0x04040404u * (i / 4u)) >> (8u * (i % 4u))));
    err = 0;
    assert(getentropy(b, 257) == -1 && err == 22 && calls == 3 + 64);          /* over the limit: EINVAL, rand_s not asked */
    err = 0;
    assert(getentropy(0, 4) == -1 && err == 22 && calls == 3 + 64);            /* no buffer */
    err = 0;
    calls = 0; fail_at = 2;
    assert(getentropy(b, 12) == -1 && err == 5);                               /* rand_s failed on the second word: EIO */
    fail_at = 0;
    puts("pe_getentropy_test PASS");
    return 0;
}
