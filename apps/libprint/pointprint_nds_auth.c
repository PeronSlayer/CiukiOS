/* SPDX-License-Identifier: GPL-2.0-or-later
 * NDS authentication (fx-pointprint continuation 23). See pointprint_nds_auth.h. The hash tables and the two hashes, the block cipher, the key blob layout and the order of the
 * operations are ncpfs 2.2.6-9 (lib/ndscrypt.c, lib/ndslib.c, lib/nwnet.c; GPL-2.0-or-later, Arne de Bruijn 1997 and Petr Vandrovec); the code is rewritten here, the two
 * 256-byte tables were extracted mechanically. */
#include "pointprint_nds_auth.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "inner.h"      /* BearSSL i31 integers (third_party/bearssl/src) */

/* ---- tables (lib/ndscrypt.c) ---- */
static const uint8_t crypt_table[256] = {
  0xD9,0x78,0xF9,0xC4,0x19,0xDD,0xB5,0xED,0x28,0xE9,0xFD,0x79,0x4A,0xA0,0xD8,0x9D,0xC6,0x7E,0x37,0x83,0x2B,0x76,0x53,0x8E,0x62,0x4C,0x64,0x88,0x44,0x8B,0xFB,0xA2,
  0x17,0x9A,0x59,0xF5,0x87,0xB3,0x4F,0x13,0x61,0x45,0x6D,0x8D,0x09,0x81,0x7D,0x32,0xBD,0x8F,0x40,0xEB,0x86,0xB7,0x7B,0x0B,0xF0,0x95,0x21,0x22,0x5C,0x6B,0x4E,0x82,
  0x54,0xD6,0x65,0x93,0xCE,0x60,0xB2,0x1C,0x73,0x56,0xC0,0x14,0xA7,0x8C,0xF1,0xDC,0x12,0x75,0xCA,0x1F,0x3B,0xBE,0xE4,0xD1,0x42,0x3D,0xD4,0x30,0xA3,0x3C,0xB6,0x26,
  0x6F,0xBF,0x0E,0xDA,0x46,0x69,0x07,0x57,0x27,0xF2,0x1D,0x9B,0xBC,0x94,0x43,0x03,0xF8,0x11,0xC7,0xF6,0x90,0xEF,0x3E,0xE7,0x06,0xC3,0xD5,0x2F,0xC8,0x66,0x1E,0xD7,
  0x08,0xE8,0xEA,0xDE,0x80,0x52,0xEE,0xF7,0x84,0xAA,0x72,0xAC,0x35,0x4D,0x6A,0x2A,0x96,0x1A,0xD2,0x71,0x5A,0x15,0x49,0x74,0x4B,0x9F,0xD0,0x5E,0x04,0x18,0xA4,0xEC,
  0xC2,0xE0,0x41,0x6E,0x0F,0x51,0xCB,0xCC,0x24,0x91,0xAF,0x50,0xA1,0xF4,0x70,0x39,0x99,0x7C,0x3A,0x85,0x23,0xB8,0xB4,0x7A,0xFC,0x02,0x36,0x5B,0x25,0x55,0x97,0x31,
  0x2D,0x5D,0xFA,0x98,0xE3,0x8A,0x92,0xAE,0x05,0xDF,0x29,0x10,0x67,0x6C,0xBA,0xC9,0xD3,0x00,0xE6,0xCF,0xE1,0x9E,0xA8,0x2C,0x63,0x16,0x01,0x3F,0x58,0xE2,0x89,0xA9,
  0x0D,0x38,0x34,0x1B,0xAB,0x33,0xFF,0xB0,0xBB,0x48,0x0C,0x5F,0xB9,0xB1,0xCD,0x2E,0xC5,0xF3,0xDB,0x47,0xE5,0xA5,0x9C,0x77,0x0A,0xA6,0x20,0x68,0xFE,0x7F,0xC1,0xAD };
static const uint8_t hash_table[256] = {
  0xBD,0x56,0xEA,0xF2,0xA2,0xF1,0xAC,0x2A,0xB0,0x93,0xD1,0x9C,0x1B,0x33,0xFD,0xD0,0x30,0x04,0xB6,0xDC,0x7D,0xDF,0x32,0x4B,0xF7,0xCB,0x45,0x9B,0x31,0xBB,0x21,0x5A,
  0x41,0x9F,0xE1,0xD9,0x4A,0x4D,0x9E,0xDA,0xA0,0x68,0x2C,0xC3,0x27,0x5F,0x80,0x36,0x3E,0xEE,0xFB,0x95,0x1A,0xFE,0xCE,0xA8,0x34,0xA9,0x13,0xF0,0xA6,0x3F,0xD8,0x0C,
  0x78,0x24,0xAF,0x23,0x52,0xC1,0x67,0x17,0xF5,0x66,0x90,0xE7,0xE8,0x07,0xB8,0x60,0x48,0xE6,0x1E,0x53,0xF3,0x92,0xA4,0x72,0x8C,0x08,0x15,0x6E,0x86,0x00,0x84,0xFA,
  0xF4,0x7F,0x8A,0x42,0x19,0xF6,0xDB,0xCD,0x14,0x8D,0x50,0x12,0xBA,0x3C,0x06,0x4E,0xEC,0xB3,0x35,0x11,0xA1,0x88,0x8E,0x2B,0x94,0x99,0xB7,0x71,0x74,0xD3,0xE4,0xBF,
  0x3A,0xDE,0x96,0x0E,0xBC,0x0A,0xED,0x77,0xFC,0x37,0x6B,0x03,0x79,0x89,0x62,0xC6,0xD7,0xC0,0xD2,0x7C,0x6A,0x8B,0x22,0xA3,0x5B,0x05,0x5D,0x02,0x75,0xD5,0x61,0xE3,
  0x18,0x8F,0x55,0x51,0xAD,0x1F,0x0B,0x5E,0x85,0xE5,0xC2,0x57,0x63,0xCA,0x3D,0x6C,0xB4,0xC5,0xCC,0x70,0xB2,0x91,0x59,0x0D,0x47,0x20,0xC8,0x4F,0x58,0xE0,0x01,0xE2,
  0x16,0x38,0xC4,0x6F,0x3B,0x0F,0x65,0x46,0xBE,0x7E,0x2D,0x7B,0x82,0xF9,0x40,0xB5,0x1D,0x73,0xF8,0xEB,0x26,0xC7,0x87,0x97,0x25,0x54,0xB1,0x28,0xAA,0x98,0x9D,0xA5,
  0x64,0x6D,0x7A,0xD4,0x10,0x81,0x44,0xEF,0x49,0xD6,0xAE,0x2E,0xDD,0x76,0x5C,0x2F,0xA7,0x1C,0xC9,0x09,0x69,0x9A,0x83,0xCF,0x29,0x39,0xB9,0xE9,0x4C,0xFF,0x43,0xAB };

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void wr16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wipe(void *v, size_t n) { volatile uint8_t *p = v; while (n--) *p++ = 0; }

/* ---- the 64-bit block cipher ---- */
static unsigned rol16(unsigned i, int c) { return ((i << c) & 65535u) | ((i & 65535u) >> (16 - c)); }
static unsigned ror16(unsigned i, int c) { return ((i & 65535u) >> c) | ((i << (16 - c)) & 65535u); }
static void cipher_schedule(uint16_t out[64], const uint8_t key[8])
{
    uint8_t b[128];
    memcpy(b, key, 8);
    for (int i = 0; i < 120; i++) b[i + 8] = crypt_table[(uint8_t)(b[i] + b[i + 7])];
    b[120] = crypt_table[b[120]];
    for (int i = 119; i >= 0; i--) b[i] = crypt_table[(uint8_t)(b[i + 1] ^ b[i + 8])];
    for (int i = 0; i < 64; i++) out[i] = (uint16_t)(b[2 * i] | b[2 * i + 1] << 8);
    wipe(b, sizeof(b));
}
static void block_encrypt(const uint16_t *k, const uint8_t in[8], uint8_t out[8])
{
    unsigned i1 = rd16(in), i2 = rd16(in + 2), i3 = rd16(in + 4), i4 = rd16(in + 6); const uint16_t *p = k;
    for (int j = 3; j; j--) {
        for (int i = (j == 2) ? 6 : 5; i; i--) {
            i1 = rol16(i1 + *p++ + (i4 & i3) + (~i4 & i2), 1);
            i2 = rol16(i2 + *p++ + (i1 & i4) + (~i1 & i3), 2);
            i3 = rol16(i3 + *p++ + (i2 & i1) + (~i2 & i4), 3);
            i4 = rol16(i4 + *p++ + (i3 & i2) + (~i3 & i1), 5);
        }
        if (j > 1) { i1 += k[i4 & 63]; i2 += k[i1 & 63]; i3 += k[i2 & 63]; i4 += k[i3 & 63]; }
    }
    wr16(out, i1); wr16(out + 2, i2); wr16(out + 4, i3); wr16(out + 6, i4);
}
static void block_decrypt(const uint16_t *k, const uint8_t in[8], uint8_t out[8])
{
    unsigned i1 = rd16(in), i2 = rd16(in + 2), i3 = rd16(in + 4), i4 = rd16(in + 6); const uint16_t *p = k + 64;
    for (int j = 3; j; j--) {
        for (int i = (j == 2) ? 6 : 5; i; i--) {
            i4 = ror16(i4, 5) - (~i3 & i1) - (i3 & i2) - *--p;
            i3 = ror16(i3, 3) - (~i2 & i4) - (i2 & i1) - *--p;
            i2 = ror16(i2, 2) - (~i1 & i3) - (i1 & i4) - *--p;
            i1 = ror16(i1, 1) - (~i4 & i2) - (i4 & i3) - *--p;
        }
        if (j > 1) { i4 -= k[i3 & 63]; i3 -= k[i2 & 63]; i2 -= k[i1 & 63]; i1 -= k[i4 & 63]; }
    }
    wr16(out, i1); wr16(out + 2, i2); wr16(out + 4, i3); wr16(out + 6, i4);
}
void pp_nds_encrypt_blocks(const uint8_t key[8], const uint8_t *in, size_t n, uint8_t *out)
{
    uint16_t k[64]; uint8_t chain[8] = {0};
    cipher_schedule(k, key);
    for (; n >= 8; n -= 8, in += 8, out += 8) {
        for (int i = 0; i < 8; i++) chain[i] ^= in[i];
        block_encrypt(k, chain, chain); memcpy(out, chain, 8);
    }
    wipe(k, sizeof(k));
}
void pp_nds_decrypt_blocks(const uint8_t key[8], const uint8_t *in, size_t n, uint8_t *out)
{
    uint16_t k[64]; uint8_t prev[8] = {0}, cur[8], plain[8];
    cipher_schedule(k, key);
    for (; n >= 8; n -= 8, in += 8, out += 8) {
        memcpy(cur, in, 8);                                  /* in and out may be the same buffer */
        block_decrypt(k, cur, plain);
        for (int i = 0; i < 8; i++) out[i] = (uint8_t)(plain[i] ^ prev[i]);
        memcpy(prev, cur, 8);
    }
    wipe(k, sizeof(k));
}
/* ---- the two hashes ---- */
void pp_nds_hash1(uint8_t *hash, unsigned hashlen, const uint8_t *data, size_t n)
{
    if (!hashlen) return;
    uint8_t *hp = hash, *hp1 = hash + 1, *hend = hash + hashlen;
    if (hp1 == hend) hp1 = hash;
    while (n--) {
        *hp = (uint8_t)(hash_table[*hp1 ^ *hp] ^ *data++);
        hp = hp1++;
        if (hp1 == hend) hp1 = hash;
    }
    /* the rotation: for each position below hp, the state rotates left by one */
    while (hp-- > hash) {
        uint8_t c = hash[0];
        for (unsigned i = 0; i + 1 < hashlen; i++) hash[i] = hash[i + 1];
        hash[hashlen - 1] = c;
    }
}
void pp_nds_hash2_init(uint8_t s[PP_NDS_HASH2_STATE]) { memset(s, 0, PP_NDS_HASH2_STATE); }
static void hash2_byte(uint8_t *s, uint8_t c)
{
    uint8_t *p = s + (int8_t)s[0x40];
    p[0x20] = (uint8_t)(p[0x00] ^ (p[0x10] = c));
    s[0x41] = (p[0x30] ^= hash_table[(uint8_t)(c ^ s[0x41])]);
    if (!(s[0x40] = (uint8_t)((s[0x40] + 1) & 15))) {
        c = 0;
        for (int i = 18; i; i--) for (int j = 48, q = 0; j; j--) c = (s[q++] ^= hash_table[(uint8_t)(c + j)]);
    }
}
void pp_nds_hash2_block(uint8_t s[PP_NDS_HASH2_STATE], const uint8_t *d, size_t n) { while (n--) hash2_byte(s, *d++); }
void pp_nds_hash2_end(uint8_t s[PP_NDS_HASH2_STATE])
{
    int i = 16 - s[0x40];
    for (int j = i; j; j--) hash2_byte(s, (uint8_t)i);
    for (int k = 0x30; k < 0x40; k++) hash2_byte(s, s[k]);
}

/* ---- key blobs ---- */
int pp_nds_key_parse(const uint8_t *blob, size_t n, struct pp_nds_key *out)
{
    static const uint8_t prefix[8] = { 1, 0, 0, 0, 3, 0, 1, 0 };
    if (out) memset(out, 0, sizeof(*out));
    if (!blob || !out || n < 10 || memcmp(blob, prefix, 8)) return -EPROTO;
    size_t len = rd16(blob + 8);
    if (len + 10 > n || len > PP_NDS_KEY_MAX_BYTES) return -EPROTO;
    out->chunks = blob + 10; out->len = len; out->blob = blob; out->blob_len = len + 10;
    return 0;
}
int pp_nds_key_chunk(const struct pp_nds_key *k, const char tag[2], const uint8_t **data, size_t *len)
{
    if (data) *data = NULL;
    if (len) *len = 0;
    if (!k || !k->chunks) return -ENOENT;
    size_t at = 0;
    while (at + 4 <= k->len) {
        size_t l = (size_t)k->chunks[at + 2] + k->chunks[at + 3];
        if (at + 4 + l > k->len) return -ENOENT;
        if (k->chunks[at] == (uint8_t)tag[0] && k->chunks[at + 1] == (uint8_t)tag[1]) { if (data) *data = k->chunks + at + 4; if (len) *len = l; return 0; }
        at += 4 + l;
    }
    return -ENOENT;
}
int pp_nds_key_check(const uint8_t *blob, size_t n)
{
    struct pp_nds_key k; const uint8_t *ma; size_t ml; uint8_t h[8] = {0};
    if (pp_nds_key_parse(blob, n, &k) || k.len < 20 || pp_nds_key_chunk(&k, "MA", &ma, &ml) || ml != 8) return 0;
    pp_nds_hash1(h, 8, blob + 10, k.len - 20);
    return !memcmp(ma, h, 8);
}
int pp_nds_countbits(const uint8_t *buf, int n)
{
    if (n <= 0) return 0;
    int i = n;
    while (--i && !buf[i]) {}
    unsigned b = buf[i]; i <<= 3;
    while (b) { b >>= 2; i++; }
    return i;
}

/* ---- little-endian number helpers (the key chunks and the wire are little endian) ---- */
static size_t sig_len(const uint8_t *le, size_t n) { while (n && !le[n - 1]) n--; return n; }
static void le_to_be(uint8_t *dst, const uint8_t *src, size_t n) { for (size_t i = 0; i < n; i++) dst[i] = src[n - 1 - i]; }
static void be_to_le_pad(uint8_t *dst, size_t dn, const uint8_t *be, size_t bn)   /* zero-extended or truncated to dn bytes */
{
    memset(dst, 0, dn);
    for (size_t i = 0; i < bn && i < dn; i++) dst[i] = be[bn - 1 - i];
}
static int cmp_le(const uint8_t *a, const uint8_t *b, size_t n) { for (size_t i = n; i--;) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1; return 0; }
static void sub_le(uint8_t *a, const uint8_t *b, size_t n) { unsigned borrow = 0; for (size_t i = 0; i < n; i++) { unsigned v = (unsigned)a[i] - b[i] - borrow; a[i] = (uint8_t)v; borrow = (v >> 8) & 1u; } }
static void add_le(uint8_t *a, const uint8_t *b, size_t n) { unsigned carry = 0; for (size_t i = 0; i < n; i++) { unsigned v = (unsigned)a[i] + b[i] + carry; a[i] = (uint8_t)v; carry = v >> 8; } }
/* out = a * b (little endian, out has an + bn bytes) */
static void mul_le(uint8_t *out, const uint8_t *a, size_t an, const uint8_t *b, size_t bn)
{
    memset(out, 0, an + bn);
    for (size_t i = 0; i < an; i++) {
        unsigned carry = 0;
        for (size_t j = 0; j < bn; j++) { unsigned v = (unsigned)out[i + j] + (unsigned)a[i] * b[j] + carry; out[i + j] = (uint8_t)v; carry = v >> 8; }
        out[i + bn] = (uint8_t)(out[i + bn] + carry);
    }
}

/* ---- modular arithmetic on BearSSL i31 integers ---- */
#define BN_MAX_BYTES (PP_NDS_AUTH_MAX_MODULUS)
#define BN_WORDS (1u + (BN_MAX_BYTES * 8u + 30u) / 31u + 1u)
struct bn_mod { uint32_t m[BN_WORDS]; uint32_t m0i; size_t bytes; };
/* The modulus from little-endian bytes: odd, above 1, at most PP_NDS_AUTH_MAX_MODULUS bytes. */
static int mod_load(struct bn_mod *m, const uint8_t *le, size_t n)
{
    uint8_t be[BN_MAX_BYTES]; size_t s = sig_len(le, n);
    if (!s || s > BN_MAX_BYTES || !(le[0] & 1u) || (s == 1 && le[0] == 1)) return -EPROTO;
    le_to_be(be, le, s);
    br_i31_decode(m->m, be, s);
    m->m0i = br_i31_ninv31(m->m[1]); m->bytes = s;
    return 0;
}
/* out_le (out_n bytes) = base ^ exp mod m, with the exponent little endian */
static int mod_pow(const struct bn_mod *m, const uint8_t *base_le, size_t base_n, const uint8_t *exp_le, size_t exp_n, uint8_t *out_le, size_t out_n)
{
    uint32_t x[BN_WORDS], t1[BN_WORDS], t2[BN_WORDS]; uint8_t be[BN_MAX_BYTES], e[BN_MAX_BYTES];
    size_t en = sig_len(exp_le, exp_n), bn = sig_len(base_le, base_n);
    if (en > BN_MAX_BYTES || bn > BN_MAX_BYTES) return -EINVAL;
    le_to_be(e, exp_le, en); le_to_be(be, base_le, bn);
    br_i31_decode_reduce(x, be, bn, m->m);
    br_i31_modpow(x, e, en, m->m, m->m0i, t1, t2);
    br_i31_encode(be, m->bytes, x);
    be_to_le_pad(out_le, out_n, be, m->bytes);
    wipe(x, sizeof(x)); wipe(t1, sizeof(t1)); wipe(t2, sizeof(t2)); wipe(e, sizeof(e));
    return 0;
}
/* out_le = a * b mod m (a and b reduced first) */
static void mod_mul(const struct bn_mod *m, const uint8_t *a_le, size_t an, const uint8_t *b_le, size_t bn, uint8_t *out_le, size_t out_n)
{
    uint32_t x[BN_WORDS], y[BN_WORDS], d[BN_WORDS]; uint8_t be[BN_MAX_BYTES];
    size_t as = sig_len(a_le, an), bs = sig_len(b_le, bn);
    le_to_be(be, a_le, as); br_i31_decode_reduce(x, be, as, m->m);
    le_to_be(be, b_le, bs); br_i31_decode_reduce(y, be, bs, m->m);
    br_i31_to_monty(x, m->m);
    br_i31_montymul(d, x, y, m->m, m->m0i);                    /* (x*R) * y / R = x*y */
    br_i31_encode(be, m->bytes, d);
    be_to_le_pad(out_le, out_n, be, m->bytes);
    wipe(x, sizeof(x)); wipe(y, sizeof(y)); wipe(d, sizeof(d));
}

int pp_nds_rsa_public(const uint8_t *key_blob, size_t key_len, const uint8_t *in, uint8_t *out, size_t bytes)
{
    struct pp_nds_key k; const uint8_t *nn, *en; size_t nl, el;
    if (!in || !out || !bytes || bytes > BN_MAX_BYTES) return -EINVAL;
    if (pp_nds_key_parse(key_blob, key_len, &k) || pp_nds_key_chunk(&k, "NN", &nn, &nl) || pp_nds_key_chunk(&k, "EN", &en, &el) || !nl || !el) return -EPROTO;
    struct bn_mod *m = malloc(sizeof(*m)); if (!m) return -ENOMEM;
    int e = mod_load(m, nn, nl);
    if (!e) e = mod_pow(m, in, bytes, en, el, out, bytes);
    wipe(m, sizeof(*m)); free(m); return e;
}

/* ---- BeginAuthentication ---- */
int pp_nds_begin_auth_message(uint32_t object_id, const uint8_t seed[4], uint8_t out[12])
{
    if (!seed || !out) return -EINVAL;
    wr32(out, 0);                                                     /* version */
    out[4] = (uint8_t)(object_id >> 24); out[5] = (uint8_t)(object_id >> 16); out[6] = (uint8_t)(object_id >> 8); out[7] = (uint8_t)object_id;   /* the id is big endian */
    memcpy(out + 8, seed, 4);
    return 12;
}
int pp_nds_begin_auth_parse(const uint8_t *reply, size_t n, const uint8_t *server_key, size_t server_key_len, const uint8_t seed[4], uint8_t authid[4])
{
    if (authid) memset(authid, 0, 4);
    if (!reply || !server_key || !seed || !authid || n < 8) return -EPROTO;
    memcpy(authid, reply, 4);
    uint32_t total = rd32(reply + 4);
    if (total > n - 8) { memset(authid, 0, 4); return -EPROTO; }
    const uint8_t *base = reply, *p = reply + 8, *pend = p + total, *k1end;
    int e = -EPROTO; uint8_t *signed_block = NULL, *plain = NULL; size_t n1 = 0, off; uint32_t n3, k1tl, n3a; int bits, rsa;
    uint8_t temp[8] = {0}, blk[16], h5[5] = {0};
    if (pend - p < 12 || rd32(p) != 1 || rd32(p + 4) != 0x00020009u) goto out;
    n3 = rd32(p + 8);
    if (n3 < 16 || (size_t)(pend - (p + 12)) < n3) goto out;
    p += 12; pend = p + n3;
    k1tl = rd32(p);
    if (k1tl < 12 || (size_t)(pend - (p + 4)) < k1tl) goto out;
    p += 4; k1end = p + k1tl;
    if (rd32(p) != 1 || rd32(p + 4) != 0x000A0001u) goto out;
    n3a = rd16(p + 8); p += 12;
    if ((size_t)(k1end - p) < n3a) goto out;
    bits = pp_nds_countbits(p, (int)n3a); n1 = (size_t)(((bits + 31) & ~31) >> 3);
    if (n1 < 52 || n1 > BN_MAX_BYTES) goto out;
    signed_block = calloc(1, n1);
    if (!signed_block) { e = -ENOMEM; goto out; }
    memcpy(signed_block, p, n3a < n1 ? n3a : n1);
    /* the structure after the signed block starts at the next 4-byte boundary of the reply (ncpfs aligns the buffer address; the buffer starts aligned) */
    off = (size_t)(k1end - base); off = (off + 3) & ~(size_t)3; p = base + off;
    plain = malloc(n1);
    if (!plain) { e = -ENOMEM; goto out; }
    rsa = pp_nds_rsa_public(server_key, server_key_len, signed_block, plain, n1);
    if (rsa) { e = rsa == -ENOMEM ? -ENOMEM : -EPROTO; goto out; }
    /* temp[0..4] must be the hash of plain[1..39] and temp[5..6] the hash of plain[0..44], as stored at plain[40..46] */
    pp_nds_hash1(temp + 5, 2, plain, 45); pp_nds_hash1(temp, 5, plain + 1, 39);
    if (memcmp(temp, plain + 40, 7)) goto out;
    memset(temp, 0, 8);
    for (int i = 10; i; i--) pp_nds_hash1(temp, 8, plain + 1, 28);
    if (pend < p || pend - p < 16 || rd32(p) != 28 || rd32(p + 4) != 1 || rd32(p + 8) != 0x00060001u || rd32(p + 12) != 0x00040010u) goto out;
    p += 16;
    if (pend - p < 16) goto out;
    pp_nds_decrypt_blocks(temp, p, 16, blk);
    pp_nds_hash1(h5, 5, blk, 11);
    if (!memcmp(h5, blk + 11, 5) || !memcmp(blk, seed, 4)) e = 0;      /* ncpfs accepts either */
    wipe(blk, sizeof(blk));
out:
    wipe(temp, sizeof(temp));
    if (e) memset(authid, 0, 4);
    free(signed_block); if (plain) { wipe(plain, n1); free(plain); }
    return e;
}

/* ---- FinishAuthentication ---- */
struct crt_work {
    struct bn_mod p, q;
    uint8_t sp[BN_MAX_BYTES], sq[BN_MAX_BYTES], sqp[BN_MAX_BYTES], hh[BN_MAX_BYTES], prod[2 * BN_MAX_BYTES];
    uint8_t diff[BN_MAX_BYTES + 1], sqpe[BN_MAX_BYTES + 1], pe[BN_MAX_BYTES + 1];
};
/* out_le = h ^ d mod pq by Garner's recombination of the two half-size exponentiations (the key carries p, q, d mod (p-1), d mod (q-1) and q^-1 mod p). */
static int rsa_private_crt(const uint8_t *h, size_t hn, const struct pp_nds_key *sk, uint8_t *out, size_t out_n)
{
    const uint8_t *pn, *qn, *dp, *dq, *cr; size_t pl, ql, dpl, dql, crl;
    if (pp_nds_key_chunk(sk, "PN", &pn, &pl) || pp_nds_key_chunk(sk, "QN", &qn, &ql) || pp_nds_key_chunk(sk, "DP", &dp, &dpl) ||
        pp_nds_key_chunk(sk, "DQ", &dq, &dql) || pp_nds_key_chunk(sk, "CR", &cr, &crl)) return -EPROTO;
    struct crt_work *w = calloc(1, sizeof(*w)); if (!w) return -ENOMEM;
    int e = mod_load(&w->p, pn, pl);
    if (!e) e = mod_load(&w->q, qn, ql);
    if (!e && w->p.bytes + w->q.bytes > out_n + 1u) e = -EPROTO;
    if (!e) e = mod_pow(&w->p, h, hn, dp, dpl, w->sp, w->p.bytes);
    if (!e) e = mod_pow(&w->q, h, hn, dq, dql, w->sq, w->q.bytes);
    if (!e) {
        static const uint8_t one[1] = { 1 };
        size_t pb = w->p.bytes, qb = w->q.bytes;
        mod_mul(&w->p, w->sq, qb, one, 1, w->sqp, pb);                         /* sq mod p */
        /* diff = (sp - sqp) mod p, computed in pb + 1 bytes so that sp + p cannot lose its carry */
        memset(w->diff, 0, pb + 1); memcpy(w->diff, w->sp, pb);
        memset(w->sqpe, 0, pb + 1); memcpy(w->sqpe, w->sqp, pb);
        memset(w->pe, 0, pb + 1); memcpy(w->pe, pn, pb < pl ? pb : pl);
        if (cmp_le(w->diff, w->sqpe, pb + 1) < 0) add_le(w->diff, w->pe, pb + 1);
        {
            sub_le(w->diff, w->sqpe, pb + 1);
            mod_mul(&w->p, w->diff, pb, cr, crl, w->hh, pb);                   /* h = (sp - sq) * q^-1 mod p */
            mul_le(w->prod, qn, ql, w->hh, pb);                                /* q * h */
            unsigned carry = 0;
            for (size_t i = 0; i < ql + pb; i++) { unsigned v = (unsigned)w->prod[i] + (i < qb ? w->sq[i] : 0u) + carry; w->prod[i] = (uint8_t)v; carry = v >> 8; }
            if (carry) e = -EPROTO;
            for (size_t i = out_n; !e && i < ql + pb; i++) if (w->prod[i]) e = -EPROTO;   /* the result must fit the modulus size */
            if (!e) { memset(out, 0, out_n); memcpy(out, w->prod, out_n < ql + pb ? out_n : ql + pb); }
        }
    }
    wipe(w, sizeof(*w)); free(w); return e;
}
size_t pp_nds_finish_auth_entropy(const uint8_t *pub, size_t pub_len)
{
    struct pp_nds_key k; const uint8_t *nn; size_t nl;
    if (pp_nds_key_parse(pub, pub_len, &k) || pp_nds_key_chunk(&k, "NN", &nn, &nl) || !nl) return 0;
    size_t nbytes = (size_t)((pp_nds_countbits(nn, (int)nl) + 7) >> 3);
    return 4 + 3 * nbytes;
}
int pp_nds_finish_auth_message(const uint8_t *user_public, size_t user_public_len, const uint8_t *user_private, size_t user_private_len, const uint8_t authid[4],
                               const uint8_t logindata[8], const uint8_t *login_name, size_t login_name_len, const uint8_t *rnd, size_t rnd_len, uint8_t *out, size_t cap)
{
    return pp_nds_finish_auth_message_sk(user_public, user_public_len, user_private, user_private_len, authid, logindata, login_name, login_name_len, rnd, rnd_len, NULL, 0, out, cap);
}
int pp_nds_finish_auth_message_sk(const uint8_t *user_public, size_t user_public_len, const uint8_t *user_private, size_t user_private_len, const uint8_t authid[4],
                                  const uint8_t logindata[8], const uint8_t *login_name, size_t login_name_len, const uint8_t *rnd, size_t rnd_len,
                                  const uint8_t *signbuf, size_t signbuf_len, uint8_t *out, size_t cap)
{
    struct pp_nds_key pub, priv; const uint8_t *nn, *en; size_t nl, el;
    if (!user_public || !user_private || !authid || !logindata || !login_name || !rnd || !out || login_name_len > 1024 || !login_name_len) return -EINVAL;
    if (pp_nds_key_parse(user_public, user_public_len, &pub) || pp_nds_key_chunk(&pub, "NN", &nn, &nl) || pp_nds_key_chunk(&pub, "EN", &en, &el) || !nl || !el ||
        pp_nds_key_parse(user_private, user_private_len, &priv)) return -EPROTO;
    int nbits = pp_nds_countbits(nn, (int)nl);
    size_t nbytes = (size_t)((nbits + 7) >> 3), nbn = (size_t)(((nbits + 31) & ~15) >> 3);          /* "we really want (x + 31) & ~15... Novell thinks that way" (ncpfs) */
    uint8_t nmask = (uint8_t)(255 >> (8 - (nbits & 7)));
    if (nbn < sig_len(nn, nl) || nbn > BN_MAX_BYTES || nbytes > nbn) return -EPROTO;
    if (rnd_len < 4 + 3 * nbytes) return -EINVAL;
    if ((signbuf_len && !signbuf) || signbuf_len > 1024) return -EINVAL;
    size_t login_len = 22 + login_name_len, body = 4 + 4 + signbuf_len + 4 + login_len + 4 + 12 + 6 * nbn;
    if (body > cap) return -ENOSPC;
    int e = 0;
    uint8_t *login = calloc(1, login_len + 16), *work = calloc(1, 4 * BN_MAX_BYTES), *auth = NULL;
    struct bn_mod *m = malloc(sizeof(*m));
    if (!login || !work || !m) { e = -ENOMEM; goto out; }
    /* the login identity: version 1, the login data, 4 random bytes, the name */
    wr32(login, 1); wr16(login + 4, 6); memcpy(login + 6, logindata, 8); memcpy(login + 14, rnd, 4); wr16(login + 18, 0); wr16(login + 20, (uint32_t)login_name_len);
    memcpy(login + 22, login_name, login_name_len);
    uint8_t st[PP_NDS_HASH2_STATE], digest[16];
    pp_nds_hash2_init(st); pp_nds_hash2_block(st, login, login_len); pp_nds_hash2_end(st);
    memcpy(digest, st, 16);                                           /* the number whose signature is proved */
    uint8_t *sig = work, *rr = work + BN_MAX_BYTES;                   /* the signature; three random numbers, BN_MAX_BYTES apart */
    e = mod_load(m, nn, nl);
    if (!e) e = rsa_private_crt(digest, 16, &priv, sig, nbn);
    if (e) goto out;
    {   /* the second hash runs over a header, the identity and then the three commitments */
        uint8_t head[16];
        wr32(head, 0); wr32(head + 4, 0x3c); memcpy(head + 8, authid, 4); wr32(head + 12, (uint32_t)login_len);
        pp_nds_hash2_init(st); pp_nds_hash2_block(st, head, 16); pp_nds_hash2_block(st, login, login_len);
    }
    auth = calloc(1, 12 + 6 * nbn);
    if (!auth) { e = -ENOMEM; goto out; }
    wr32(auth, 1); wr32(auth + 4, 0x00100008u); wr16(auth + 8, 3); wr16(auth + 10, (uint32_t)(nbn * 3));
    for (unsigned i = 0; i < 3 && !e; i++) {
        /* ncpfs masks the top byte and folds a value at or above the modulus back below it; here the number is reduced modulo n, and a zero asks for other entropy */
        static const uint8_t one[1] = { 1 };
        uint8_t raw[BN_MAX_BYTES], *r = rr + i * BN_MAX_BYTES; size_t z = 0;
        memcpy(raw, rnd + 4 + i * nbytes, nbytes); raw[nbytes - 1] &= nmask;
        mod_mul(m, raw, nbytes, one, 1, r, m->bytes);
        while (z < m->bytes && !r[z]) z++;
        if (z == m->bytes) e = -EAGAIN;
        if (!e) e = mod_pow(m, r, m->bytes, en, el, auth + 12 + i * nbn, nbn);        /* the commitment r^e mod n */
        wipe(raw, sizeof(raw));
    }
    if (e) goto out;
    pp_nds_hash2_block(st, auth + 12, 3 * nbn); pp_nds_hash2_end(st);
    for (unsigned i = 0; i < 3 && !e; i++) {
        uint8_t hexp[2], t[BN_MAX_BYTES];
        wr16(hexp, rd16(st + 2 * i));
        e = mod_pow(m, sig, nbn, hexp, 2, t, nbn);                                   /* s ^ h_i mod n */
        if (!e) mod_mul(m, t, nbn, rr + i * BN_MAX_BYTES, m->bytes, auth + 12 + 3 * nbn + i * nbn, nbn);
        wipe(t, sizeof(t));
    }
    if (e) goto out;
    /* the request: version 0, the signature key (rsa_crypt of the 8-byte signing root for the server; empty when the connection does not sign), the identity, the proof */
    {
        uint8_t *o = out;
        wr32(o, 0); wr32(o + 4, (uint32_t)signbuf_len); if (signbuf_len) memcpy(o + 8, signbuf, signbuf_len); o += 8 + signbuf_len;
        wr32(o, (uint32_t)login_len); memcpy(o + 4, login, login_len); o += 4 + login_len;
        wr32(o, (uint32_t)(12 + 6 * nbn)); memcpy(o + 4, auth, 12 + 6 * nbn);
        e = (int)body;
    }
out:
    if (work) wipe(work, 4 * BN_MAX_BYTES);
    if (login) wipe(login, login_len + 16);
    if (auth) wipe(auth, 12 + 6 * nbn);
    free(login); free(work); free(auth); if (m) { wipe(m, sizeof(*m)); free(m); }
    return e;
}
