/* SPDX-License-Identifier: MIT */
#include "accounts.h"
#include "account_rules.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <string.h>

void acct_wipe(void *p, size_t n)
{
    volatile unsigned char *bytes = p;
    while (n--) *bytes++ = 0;
}

/* No data-dependent branch or early exit. The length is public/fixed at 32 for
 * verifiers. Volatile accumulation prevents replacement with memcmp. */
int acct_equal_secret(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;
    volatile unsigned diff = 0;
    for (size_t i = 0; i < n; ++i) diff |= x[i] ^ y[i];
    return diff == 0;
}

/* fx-accounts2: any password of 0..127 characters of printable UTF-8 (owner
 * decision 2026-11-14; account_rules.h). No minimum length or complexity. */
int acct_password_valid(const char *p)
{
    return acct_rule_password(p);
}

/* HMAC-SHA-256 (RFC 2104 section 2): a key longer than the 64-byte block is
 * first hashed; shorter keys are zero-padded. Passwords up to 63 bytes keep
 * the exact verifiers they had before passwords could reach 127 bytes. */
static void hmac(const char *password, const void *data, size_t length, uint8_t out[32])
{
    uint8_t pad[64] = {0}, inner[32];
    struct sha256_ctx ctx;
    size_t key = strlen(password);
    if (key > sizeof(pad)) sha256(password, key, pad);
    else memcpy(pad, password, key);
    for (unsigned i = 0; i < 64; ++i) pad[i] ^= 0x36;
    sha256_init(&ctx);
    sha256_update(&ctx, pad, 64);
    sha256_update(&ctx, data, length);
    sha256_final(&ctx, inner);
    for (unsigned i = 0; i < 64; ++i) pad[i] ^= 0x36 ^ 0x5c;
    sha256_init(&ctx);
    sha256_update(&ctx, pad, 64);
    sha256_update(&ctx, inner, 32);
    sha256_final(&ctx, out);
    acct_wipe(&ctx, sizeof(ctx));
    acct_wipe(pad, sizeof(pad));
    acct_wipe(inner, sizeof(inner));
}

int acct_derive(const char *password, const uint8_t salt[16], uint32_t count, uint8_t out[32])
{
    /* Bound before work, including direct callers and imported parameters. */
    if (!salt || !out || !acct_password_valid(password) || count != ACCT_ITERATIONS)
        return -EINVAL;
    uint8_t input[20], u[32];
    memcpy(input, salt, 16);
    memset(input + 16, 0, 3);
    input[19] = 1; /* RFC 8018 5.2, INT_32_BE(1), one derived-key block. */
    hmac(password, input, sizeof(input), u);
    memcpy(out, u, 32);
    for (uint32_t i = 1; i < count; ++i) {
        hmac(password, u, 32, u);
        for (unsigned j = 0; j < 32; ++j) out[j] ^= u[j];
    }
    acct_wipe(input, sizeof(input));
    acct_wipe(u, sizeof(u));
    return 0;
}
/* fx-pointprint c23: the key of the user's password list (the kernel's per-session key store, CIUKI_NETWORK_LOGON_KEY). PBKDF2-HMAC-SHA-256 of the logon
 * password with its own salt, SHA-256("CiukiOS password list v1" || account salt || uid, little endian) truncated to 16 bytes: independent of the verifier
 * (another salt, so the stored verifier gives no help in recomputing it) and stable across logons for the same password; a changed password, a reset or a
 * new salt gives another key, and the old list is then unreadable (the user types the network passwords again, as after an administrator's reset in
 * Windows 98). Same work factor as the verifier. */
int acct_pwl_key(const char *password, const struct acct_record *r, uint8_t out[32])
{
    if (!password || !r || !out) return -EINVAL;
    static const char label[] = "CiukiOS password list v1";
    struct sha256_ctx c; uint8_t digest[32], uid[4] = { (uint8_t)r->uid, (uint8_t)(r->uid >> 8), (uint8_t)(r->uid >> 16), (uint8_t)(r->uid >> 24) };
    sha256_init(&c); sha256_update(&c, label, sizeof(label) - 1); sha256_update(&c, r->salt, 16); sha256_update(&c, uid, 4); sha256_final(&c, digest);
    int e = acct_derive(password, digest, ACCT_ITERATIONS, out);
    acct_wipe(&c, sizeof(c)); acct_wipe(digest, sizeof(digest)); return e;
}
void *acct_frame_alloc(const struct acct_kernel *k, size_t n)
{
    void *p = k->allocate(k->ctx, n);
    if (p) memset(p, 0, n);
    return p;
}
void acct_frame_free(const struct acct_kernel *k, void *p, size_t n)
{
    if (!p) return;
    acct_wipe(p, n); k->deallocate(k->ctx, p, n);
}
