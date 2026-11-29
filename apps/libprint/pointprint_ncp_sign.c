/* NetWare NCP packet signatures. See pointprint_ncp_sign.h. SPDX-License-Identifier: MIT */
#include "pointprint_ncp_sign.h"
#include <errno.h>
#include <string.h>

static uint32_t rol(uint32_t v, unsigned n) { return (v << n) | (v >> (32 - n)); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void put_le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
void pp_nw_sign_hash(const uint8_t state[16], const uint8_t block[64], uint8_t out[16])
{
    uint32_t d[16], a = le32(state), b = le32(state + 4), c = le32(state + 8), e = le32(state + 12), w0 = a, w1 = b, w2 = c, w3 = e;
    for (unsigned i = 0; i < 16; i++) d[i] = le32(block + 4 * i);
    for (unsigned i = 0; i < 16; i += 4) {                                   /* round 1: (x & y) | (~x & z) */
        w0 = rol(w0 + ((w1 & w2) | (~w1 & w3)) + d[i + 0], 3);
        w3 = rol(w3 + ((w0 & w1) | (~w0 & w2)) + d[i + 1], 7);
        w2 = rol(w2 + ((w3 & w0) | (~w3 & w1)) + d[i + 2], 11);
        w1 = rol(w1 + ((w2 & w3) | (~w2 & w0)) + d[i + 3], 19);
    }
    for (unsigned i = 0; i < 4; i++) {                                       /* round 2: majority, 0x5a827999 */
        w0 = rol(w0 + (((w2 | w3) & w1) | (w2 & w3)) + 0x5a827999u + d[i + 0], 3);
        w3 = rol(w3 + (((w1 | w2) & w0) | (w1 & w2)) + 0x5a827999u + d[i + 4], 5);
        w2 = rol(w2 + (((w0 | w1) & w3) | (w0 & w1)) + 0x5a827999u + d[i + 8], 9);
        w1 = rol(w1 + (((w3 | w0) & w2) | (w3 & w0)) + 0x5a827999u + d[i + 12], 13);
    }
    static const unsigned order[4] = { 0, 2, 1, 3 };
    for (unsigned i = 0; i < 4; i++) {                                       /* round 3: parity, 0x6ed9eba1 */
        unsigned r = order[i];
        w0 = rol(w0 + (w1 ^ w2 ^ w3) + 0x6ed9eba1u + d[r + 0], 3);
        w3 = rol(w3 + (w0 ^ w1 ^ w2) + 0x6ed9eba1u + d[r + 8], 9);
        w2 = rol(w2 + (w3 ^ w0 ^ w1) + 0x6ed9eba1u + d[r + 4], 11);
        w1 = rol(w1 + (w2 ^ w3 ^ w0) + 0x6ed9eba1u + d[r + 12], 15);
    }
    put_le32(out, w0 + a); put_le32(out + 4, w1 + b); put_le32(out + 8, w2 + c); put_le32(out + 12, w3 + e);
}
static const uint8_t initial[16] = { 0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef, 0xfe, 0xdc, 0xba, 0x98, 0x76, 0x54, 0x32, 0x10 };
void pp_nw_sign_root(const uint8_t stored[16], const uint8_t key[8], uint8_t root[8])
{
    static const char tag[] = "Authorized NetWare Client";                   /* 25 bytes, no terminator; l10n-ignore: NCP packet-signature constant (ncpfs) */
    uint8_t block[64], hash[16];
    memset(block, 0, sizeof(block));
    memcpy(block, stored, 16); memcpy(block + 16, key, 8); memcpy(block + 24, tag, sizeof(tag) - 1);
    pp_nw_sign_hash(initial, block, hash);
    memcpy(root, hash, 8);
    memset(block, 0, sizeof(block)); memset(hash, 0, sizeof(hash));
}
void pp_ncp_sign_start(struct pp_ncp_sign *s, const uint8_t root[8])
{
    memcpy(s->root, root, 8); memcpy(s->last, initial, 16);
}
static void block_of(const struct pp_ncp_sign *s, const uint8_t *packet, size_t size, uint32_t total, uint8_t block[64])
{
    memset(block, 0, 64);
    memcpy(block, s->root, 8); put_le32(block + 8, total);
    memcpy(block + 12, packet, size < 52 ? size : 52);
}
void pp_ncp_sign_request(struct pp_ncp_sign *s, const uint8_t *packet, size_t size, uint32_t total, uint8_t sig[PP_NCP_SIGN_LEN])
{
    uint8_t block[64];
    block_of(s, packet, size, total, block);
    pp_nw_sign_hash(s->last, block, s->last);
    memcpy(sig, s->last, PP_NCP_SIGN_LEN);
}
int pp_ncp_sign_verify(const struct pp_ncp_sign *s, const uint8_t *packet, size_t size, uint32_t total, const uint8_t sig[PP_NCP_SIGN_LEN])
{
    uint8_t block[64], hash[16];
    block_of(s, packet, size, total, block);
    pp_nw_sign_hash(s->last, block, hash);
    return memcmp(sig, hash, PP_NCP_SIGN_LEN) ? -EILSEQ : 0;
}
int pp_ncp_negotiate_body(uint8_t *out, size_t cap, unsigned size, int sign)
{
    if (!out || !size || size > 0xffffu - PP_NCP_SIGN_LEN) return -EINVAL;
    if (cap < 3) return -ENOSPC;
    unsigned wire = size + (sign ? PP_NCP_SIGN_LEN : 0);
    out[0] = (uint8_t)(wire >> 8); out[1] = (uint8_t)wire; out[2] = sign ? PP_NCP_SIGN_OPTION : 0;
    return 3;
}
int pp_ncp_parse_negotiate(const uint8_t *reply, size_t n, unsigned requested, unsigned *size, unsigned *options)
{
    if (!reply || !size || !options) return -EINVAL;
    if (n < 5) return -EMSGSIZE;
    unsigned got = (unsigned)reply[0] << 8 | reply[1];
    *size = got == 0 || got > requested ? requested : got;                   /* ncpfs: 0 keeps the request, never above it */
    *options = reply[4];
    return 0;
}
