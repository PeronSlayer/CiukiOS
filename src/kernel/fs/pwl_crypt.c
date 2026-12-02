/* See pwl_crypt.h. SPDX-License-Identifier: MIT */
#include <ciuki/abi.h>
#include <ciuki/sha256.h>
#include "pwl_crypt.h"
#ifdef FS_HOST
#include <errno.h>
#include <string.h>
#else
#include <ciuki/kernel.h>
#endif
static void wipe(void *v, size_t n) { volatile uint8_t *p = v; while (n--) *p++ = 0; }
static void hmac(const uint8_t key[32], const void *a, size_t an, const void *b, size_t bn, uint8_t out[32])
{
    uint8_t pad[64], inner[32]; struct sha256_ctx c;
    memset(pad, 0, sizeof(pad)); memcpy(pad, key, 32);
    for (unsigned i = 0; i < 64; i++) pad[i] ^= 0x36;
    sha256_init(&c); sha256_update(&c, pad, 64); sha256_update(&c, a, an); if (bn) sha256_update(&c, b, bn); sha256_final(&c, inner);
    for (unsigned i = 0; i < 64; i++) pad[i] ^= 0x36 ^ 0x5c;
    sha256_init(&c); sha256_update(&c, pad, 64); sha256_update(&c, inner, 32); sha256_final(&c, out);
    wipe(&c, sizeof(c)); wipe(pad, sizeof(pad)); wipe(inner, sizeof(inner));
}
static void le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void subkeys(const uint8_t master[32], uint8_t enc[32], uint8_t mac[32])
{
    static const char e[] = "CiukiOS PWL v2 encrypt", m[] = "CiukiOS PWL v2 authenticate";
    hmac(master, e, sizeof(e) - 1, 0, 0, enc); hmac(master, m, sizeof(m) - 1, 0, 0, mac);
}
static void stream(const uint8_t enc[32], const uint8_t nonce[16], const uint8_t *in, uint8_t *out, size_t n)
{
    uint8_t block[32], counter[20]; memcpy(counter, nonce, 16);
    for (uint32_t i = 0; n; i++) {
        counter[16] = (uint8_t)(i >> 24); counter[17] = (uint8_t)(i >> 16); counter[18] = (uint8_t)(i >> 8); counter[19] = (uint8_t)i;
        hmac(enc, counter, sizeof(counter), 0, 0, block);
        size_t k = n < 32 ? n : 32; for (size_t j = 0; j < k; j++) out[j] = in[j] ^ block[j];
        in += k; out += k; n -= k;
    }
    wipe(block, sizeof(block));
}
int pwl_seal(const uint8_t key[PWL_KEY_BYTES], const uint8_t nonce[PWL_NONCE_BYTES], uint32_t uid, uint32_t count, size_t entry_bytes,
             const void *entries, void *out, size_t cap, size_t *out_bytes)
{
    if (!key || !nonce || !out || !out_bytes || !entry_bytes || (count && !entries)) return -EINVAL;
    if (count > 0xffffffffu / 4096u || entry_bytes > 4096u) return -EINVAL;
    size_t n = (size_t)count * entry_bytes, total = PWL_SEALED_BYTES(n);
    if (total > cap) return -ENOSPC;
    uint8_t enc[32], mac[32], *o = out;
    subkeys(key, enc, mac);
    le32(o, PWL_MAGIC_V2); le32(o + 4, uid); le32(o + 8, count); memcpy(o + 12, nonce, 16);
    stream(enc, nonce, entries, o + PWL_HEADER_BYTES, n);
    hmac(mac, o, PWL_HEADER_BYTES, o + PWL_HEADER_BYTES, n, o + PWL_HEADER_BYTES + n);   /* header and ciphertext as one message */
    wipe(enc, sizeof(enc)); wipe(mac, sizeof(mac)); *out_bytes = total; return 0;
}
int pwl_open(const uint8_t key[PWL_KEY_BYTES], uint32_t uid, size_t entry_bytes, uint32_t max_count, const void *in, size_t in_bytes,
             void *entries, size_t cap, uint32_t *count)
{
    const uint8_t *f = in;
    if (!key || !in || !entries || !count || !entry_bytes) return -EINVAL;
    *count = 0;
    if (in_bytes < PWL_HEADER_BYTES + PWL_TAG_BYTES || get32(f) != PWL_MAGIC_V2) return -EINVAL;
    uint32_t c = get32(f + 8);
    if (c > max_count || entry_bytes > 4096u || in_bytes != PWL_SEALED_BYTES((size_t)c * entry_bytes) || (size_t)c * entry_bytes > cap) return -EINVAL;
    uint8_t enc[32], mac[32], tag[32]; size_t n = (size_t)c * entry_bytes;
    subkeys(key, enc, mac);
    hmac(mac, f, PWL_HEADER_BYTES, f + PWL_HEADER_BYTES, n, tag);
    volatile unsigned diff = 0; for (unsigned i = 0; i < 32; i++) diff |= tag[i] ^ f[PWL_HEADER_BYTES + n + i];
    diff |= get32(f + 4) ^ uid;                                   /* another user's file under the right key is refused as well */
    int e = diff ? -EACCES : 0;
    if (!e) { stream(enc, f + 12, f + PWL_HEADER_BYTES, entries, n); *count = c; }
    wipe(enc, sizeof(enc)); wipe(mac, sizeof(mac)); wipe(tag, sizeof(tag)); return e;
}
