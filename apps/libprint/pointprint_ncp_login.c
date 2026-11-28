/* NetWare bindery login: the key and keyed-login request bodies and the password encryption of NetWare 3.x/4.x bindery
 * emulation. See pointprint_ncp_login.h. SPDX-License-Identifier: MIT
 *
 * The password algorithm ("shuffle" and "nw_encrypt") and its two constant tables are the ones Pawel Szczerbina published in
 * Dr. Dobb's Journal, November 1993 (Undocumented Corner), from Barry Nance's Byte, March 1993, program; Dr. Dobb's
 * Journal stated that its code "is provided for anyone to use. Clearly, the author of the article should be given credit"
 * (Jon Erickson, 12 October 1995, quoted in ncpfs 2.2.6-9 lib/nwcrypt.c, which Volker Lendecke adapted for ncpfs). The tables
 * below were extracted mechanically from that file, not retyped; the control flow was written from the algorithm. */
#include "pointprint_ncp_login.h"
#include <errno.h>
#include <string.h>

static const uint8_t encrypt_table[256] = {
    0x07, 0x08, 0x00, 0x08, 0x06, 0x04, 0x0e, 0x04, 0x05, 0x0c, 0x01, 0x07, 0x0b, 0x0f, 0x0a, 0x08,
    0x0f, 0x08, 0x0c, 0x0c, 0x09, 0x04, 0x01, 0x0e, 0x04, 0x06, 0x02, 0x04, 0x00, 0x0a, 0x0b, 0x09,
    0x02, 0x0f, 0x0b, 0x01, 0x0d, 0x02, 0x01, 0x09, 0x05, 0x0e, 0x07, 0x00, 0x00, 0x02, 0x06, 0x06,
    0x00, 0x07, 0x03, 0x08, 0x02, 0x09, 0x03, 0x0f, 0x07, 0x0f, 0x0c, 0x0f, 0x06, 0x04, 0x0a, 0x00,
    0x02, 0x03, 0x0a, 0x0b, 0x0d, 0x08, 0x03, 0x0a, 0x01, 0x07, 0x0c, 0x0f, 0x01, 0x08, 0x09, 0x0d,
    0x09, 0x01, 0x09, 0x04, 0x0e, 0x04, 0x0c, 0x05, 0x05, 0x0c, 0x08, 0x0b, 0x02, 0x03, 0x09, 0x0e,
    0x07, 0x07, 0x06, 0x09, 0x0e, 0x0f, 0x0c, 0x08, 0x0d, 0x01, 0x0a, 0x06, 0x0e, 0x0d, 0x00, 0x07,
    0x07, 0x0a, 0x00, 0x01, 0x0f, 0x05, 0x04, 0x0b, 0x07, 0x0b, 0x0e, 0x0c, 0x09, 0x05, 0x0d, 0x01,
    0x0b, 0x0d, 0x01, 0x03, 0x05, 0x0d, 0x0e, 0x06, 0x03, 0x00, 0x0b, 0x0b, 0x0f, 0x03, 0x06, 0x04,
    0x09, 0x0d, 0x0a, 0x03, 0x01, 0x04, 0x09, 0x04, 0x08, 0x03, 0x0b, 0x0e, 0x05, 0x00, 0x05, 0x02,
    0x0c, 0x0b, 0x0d, 0x05, 0x0d, 0x05, 0x0d, 0x02, 0x0d, 0x09, 0x0a, 0x0c, 0x0a, 0x00, 0x0b, 0x03,
    0x05, 0x03, 0x06, 0x09, 0x05, 0x01, 0x0e, 0x0e, 0x00, 0x0e, 0x08, 0x02, 0x0d, 0x02, 0x02, 0x00,
    0x04, 0x0f, 0x08, 0x05, 0x09, 0x06, 0x08, 0x06, 0x0b, 0x0a, 0x0b, 0x0f, 0x00, 0x07, 0x02, 0x08,
    0x0c, 0x07, 0x03, 0x0a, 0x01, 0x04, 0x02, 0x05, 0x0f, 0x07, 0x0a, 0x0c, 0x0e, 0x05, 0x09, 0x03,
    0x0e, 0x07, 0x01, 0x02, 0x0e, 0x01, 0x0f, 0x04, 0x0a, 0x06, 0x0c, 0x06, 0x0f, 0x04, 0x03, 0x00,
    0x0c, 0x00, 0x03, 0x06, 0x0f, 0x08, 0x07, 0x0b, 0x02, 0x0d, 0x0c, 0x06, 0x0a, 0x0a, 0x08, 0x0d
};
static const uint8_t encrypt_keys[32] = {
    0x48, 0x93, 0x46, 0x67, 0x98, 0x3d, 0xe6, 0x8d,
    0xb7, 0x10, 0x7a, 0x26, 0x5a, 0xb9, 0xb1, 0x35,
    0x6b, 0x0f, 0xd5, 0x70, 0xae, 0xfb, 0xad, 0x11,
    0xf4, 0x47, 0xdc, 0xa7, 0xec, 0xcf, 0x50, 0xc0
};

static void wipe(void *p, size_t n) { volatile uint8_t *v = p; while (n--) *v++ = 0; }

/* The second half of shuffle: two passes of mixing over the 32 bytes, then each pair of bytes becomes one byte through the
 * table (low nibble from the even byte, high nibble from the odd one). */
static void mix(uint8_t temp[32], uint8_t target[16])
{
    unsigned acc = 0;                                   /* the 16-bit accumulator of the original, never above 2 * 32 * 255 */
    for (unsigned pass = 0; pass < 2; pass++)
        for (unsigned s = 0; s < 32; s++) {
            uint8_t b = (uint8_t)(((temp[s] + acc) ^ (temp[(s + acc) & 31u] - encrypt_keys[s])) & 0xffu);
            acc += b;
            temp[s] = b;
        }
    for (unsigned i = 0; i < 16; i++)
        target[i] = (uint8_t)(encrypt_table[temp[2 * i]] | (encrypt_table[temp[2 * i + 1]] << 4));
}
void pp_nw_shuffle(const uint8_t lon[4], const uint8_t *buf, size_t len, uint8_t out[16])
{
    uint8_t temp[32];
    while (len > 0 && buf[len - 1] == 0) len--;          /* trailing zero bytes never count */
    memset(temp, 0, sizeof(temp));
    size_t at = 0;
    while (len >= 32) {                                  /* whole 32-byte blocks are folded in by exclusive or */
        for (unsigned s = 0; s < 32; s++) temp[s] ^= buf[at++];
        len -= 32;
    }
    if (len > 0) {                                       /* the remainder is repeated, a key byte marking each wrap */
        size_t from = at, end = at + len;
        for (unsigned s = 0; s < 32; s++) {
            if (from == end) { from = at; temp[s] ^= encrypt_keys[s]; }
            else temp[s] ^= buf[from++];
        }
    }
    for (unsigned s = 0; s < 32; s++) temp[s] ^= lon[s & 3u];
    mix(temp, out);
    wipe(temp, sizeof(temp));
}
void pp_nw_encrypt(const uint8_t key[8], const uint8_t buf[16], uint8_t out[8])
{
    uint8_t k[32];
    pp_nw_shuffle(key, buf, 16, k);
    pp_nw_shuffle(key + 4, buf, 16, k + 16);
    for (unsigned s = 0; s < 16; s++) k[s] ^= k[31 - s];
    for (unsigned s = 0; s < 8; s++) out[s] = k[s] ^ k[15 - s];
    wipe(k, sizeof(k));
}
int pp_nw_password_stored(uint32_t object_id, const char *password, uint8_t stored[16])
{
    if (!password || !stored) return -EINVAL;
    size_t n = strnlen(password, PP_NW_PASSWORD + 1);
    if (n > PP_NW_PASSWORD) return -ENAMETOOLONG;
    uint8_t upper[PP_NW_PASSWORD], id[4];
    for (size_t i = 0; i < n; i++) {                     /* NetWare clients (ncpfs str_upper, the NetWare shell) send the upper-cased password */
        uint8_t c = (uint8_t)password[i];
        upper[i] = c >= 'a' && c <= 'z' ? (uint8_t)(c - 32) : c;
    }
    id[0] = (uint8_t)(object_id >> 24); id[1] = (uint8_t)(object_id >> 16); id[2] = (uint8_t)(object_id >> 8); id[3] = (uint8_t)object_id;
    pp_nw_shuffle(id, upper, n, stored);                 /* what the server stores, keyed by the object ID (big-endian) */
    wipe(upper, sizeof(upper));
    return 0;
}
int pp_nw_login_proof(uint32_t object_id, const char *password, const uint8_t key[8], uint8_t proof[8])
{
    if (!password || !key || !proof) return -EINVAL;
    uint8_t stored[16];
    int e = pp_nw_password_stored(object_id, password, stored);
    if (e) return e;
    pp_nw_encrypt(key, stored, proof);                   /* what travels, keyed by the login key of this connection */
    wipe(stored, sizeof(stored));
    return 0;
}

/* ---- request bodies, in the layout of pointprint_ncp.c: big-endian length of (subfunction + arguments), subfunction, arguments ---- */
int pp_ncp_login_key_body(uint8_t *out, size_t cap)
{
    if (!out) return -EINVAL;
    if (cap < 3) return -ENOSPC;
    out[0] = 0; out[1] = 1; out[2] = PP_NCP_SUB_LOGIN_KEY;
    return 3;
}
int pp_ncp_parse_login_key(const uint8_t *reply, size_t n, uint8_t key[8])
{
    if (!key) return -EINVAL;
    memset(key, 0, 8);
    if (!reply || n < 8) return -EMSGSIZE;               /* ncpfs: a shorter reply is NWE_INVALID_NCP_PACKET_LENGTH */
    memcpy(key, reply, 8);
    return 0;
}
static int keyed_body(uint8_t *out, size_t cap, uint16_t type, const char *name, const uint8_t key[8], const uint8_t stored[16])
{
    size_t n = strnlen(name, PP_NCP_LOGIN_NAME + 1);
    if (!n) return -EINVAL;
    if (n > PP_NCP_LOGIN_NAME) return -ENAMETOOLONG;
    for (size_t i = 0; i < n; i++) { unsigned c = (unsigned char)name[i]; if (c < 33 || c >= 127 || c == '*' || c == '?') return -EINVAL; }
    size_t body = 2 + 1 + 8 + 2 + 1 + n;
    if (cap < body) return -ENOSPC;
    uint8_t proof[8];
    pp_nw_encrypt(key, stored, proof);                   /* what travels, keyed by the login key of this connection */
    size_t at = 0;
    out[at++] = (uint8_t)((body - 2) >> 8); out[at++] = (uint8_t)(body - 2); out[at++] = PP_NCP_SUB_KEYED_LOGIN;
    memcpy(out + at, proof, 8); at += 8;
    out[at++] = (uint8_t)(type >> 8); out[at++] = (uint8_t)type;
    out[at++] = (uint8_t)n; memcpy(out + at, name, n); at += n;
    wipe(proof, sizeof(proof));
    return (int)at;
}
int pp_ncp_keyed_login_body(uint8_t *out, size_t cap, uint16_t type, const char *name, uint32_t object_id,
                            const uint8_t key[8], const char *password)
{
    if (!out || !name || !key || !password || !object_id) return -EINVAL;
    uint8_t stored[16];
    int e = pp_nw_password_stored(object_id, password, stored);
    if (e) return e;
    int r = keyed_body(out, cap, type, name, key, stored);
    wipe(stored, sizeof(stored));
    return r;
}
int pp_ncp_keyed_login_body_stored(uint8_t *out, size_t cap, uint16_t type, const char *name,
                                   const uint8_t key[8], const uint8_t stored[16])
{
    if (!out || !name || !key || !stored) return -EINVAL;
    return keyed_body(out, cap, type, name, key, stored);
}
