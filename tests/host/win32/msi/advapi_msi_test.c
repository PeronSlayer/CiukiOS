/* fx-inst-msi: the production ADVAPI32 MD5 (RFC 1321) and SID-string code
 * (md5.c, sidstring.c) and NTDLL RtlComputeCrc32 on the host model.
 * Vectors: RFC 1321 appendix A.5; CRC-32 check value of "123456789"
 * (0xCBF43926, ITU-T V.42 / ISO 3309); SID forms of Microsoft "Well-known
 * SIDs" and "SID Components".
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct md5_ctx { uint32_t i[2]; uint32_t buf[4]; uint8_t in[64]; uint8_t digest[16]; };
void MD5Init(struct md5_ctx *);
void MD5Update(struct md5_ctx *, const uint8_t *, uint32_t);
void MD5Final(struct md5_ctx *);
int ConvertSidToStringSidA(const void *, char **);
int ConvertSidToStringSidW(const void *, uint16_t **);
uint32_t RtlComputeCrc32(uint32_t, const uint8_t *, int);

static uint32_t last_error;
void w32r_last_error(uint32_t e) { last_error = e; }
static unsigned live;
void *LocalAlloc(uint32_t flags, uint32_t bytes) { assert(flags == 0); live++; return malloc(bytes); }
static void local_free(void *p) { live--; free(p); }

static void md5(const char *text, const char *want)
{
    struct md5_ctx c;
    MD5Init(&c);
    /* Feed in uneven pieces so the block carry is exercised. */
    uint32_t n = (uint32_t)strlen(text), at = 0, step = 1;
    while (at < n) { uint32_t k = n - at < step ? n - at : step; MD5Update(&c, (const uint8_t *)text + at, k); at += k; step = step * 3 + 1; }
    MD5Final(&c);
    char hex[33];
    for (unsigned i = 0; i < 16; i++) snprintf(hex + 2 * i, 3, "%02x", c.digest[i]);
    if (strcmp(hex, want)) { printf("FAIL md5 \"%s\" %s != %s\n", text, hex, want); exit(1); }
}
static void sid(const uint8_t *s, const char *want)
{
    char *a = 0; uint16_t *w = 0;
    assert(ConvertSidToStringSidA(s, &a) && !strcmp(a, want));
    assert(ConvertSidToStringSidW(s, &w));
    for (unsigned i = 0;; i++) { assert(w[i] == (uint8_t)want[i]); if (!want[i]) break; }
    local_free(a); local_free(w);
}
int main(void)
{
    md5("", "d41d8cd98f00b204e9800998ecf8427e");
    md5("a", "0cc175b9c0f1b6a831c399e269772661");
    md5("abc", "900150983cd24fb0d6963f7d28e17f72");
    md5("message digest", "f96b697d7cb7938d525a2f31aaf161d0");
    md5("abcdefghijklmnopqrstuvwxyz", "c3fcd3d76192e4007dfb496cca67e13b");
    md5("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789", "d174ab98d277d9f5a5611c2c9f419d9f");
    md5("12345678901234567890123456789012345678901234567890123456789012345678901234567890",
        "57edf4a22be3c955ac49da2e2107b67a");
    puts("PASS ADVAPI32 MD5Init/MD5Update/MD5Final: RFC 1321 A.5 vectors, uneven updates");

    static const uint8_t system[] = {1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0};
    static const uint8_t admins[] = {1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 0x20, 2, 0, 0};
    static const uint8_t user[] = {1, 5, 0, 0, 0, 0, 0, 5, 21, 0, 0, 0, 0x78, 0x56, 0x34, 0x12,
                                   0xff, 0xff, 0xff, 0xff, 1, 0, 0, 0, 0xe8, 3, 0, 0};
    static const uint8_t hex_authority[] = {1, 1, 0, 1, 2, 3, 4, 5, 7, 0, 0, 0};
    static const uint8_t bad[] = {2, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0};
    sid(system, "S-1-5-18");
    sid(admins, "S-1-5-32-544");
    sid(user, "S-1-5-21-305419896-4294967295-1-1000");
    sid(hex_authority, "S-1-0x000102030405-7");
    char *a = (char *)1;
    assert(!ConvertSidToStringSidA(bad, &a) && last_error == 1337);
    assert(!ConvertSidToStringSidA(0, &a) && last_error == 87);
    assert(!ConvertSidToStringSidA(system, 0) && last_error == 87);
    assert(live == 0);
    puts("PASS ADVAPI32 ConvertSidToStringSidA/W: well-known, local account and hexadecimal authorities, LocalAlloc blocks, invalid SIDs");

    assert(RtlComputeCrc32(0, (const uint8_t *)"123456789", 9) == 0xCBF43926u);
    assert(RtlComputeCrc32(RtlComputeCrc32(0, (const uint8_t *)"1234", 4), (const uint8_t *)"56789", 5) == 0xCBF43926u);
    assert(RtlComputeCrc32(0x12345678u, 0, 0) == 0x12345678u);
    puts("PASS NTDLL RtlComputeCrc32: check value 0xCBF43926, continuation, empty input");
    return 0;
}
