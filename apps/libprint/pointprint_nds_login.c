/* SPDX-License-Identifier: GPL-2.0-or-later
 * NDS password login and attribute reads (fx-pointprint continuation 24). See pointprint_nds_login.h. The layouts and the order of operations are ncpfs 2.2.6-9
 * (lib/ndslib.c, lib/ds/setkeys.c, lib/nwnet.c, lib/ds/dsread.c; GPL-2.0-or-later); the code is rewritten here with explicit bounds on every length the server sends. */
#include "pointprint_nds_login.h"
#include "pointprint_ncp_login.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

static uint32_t nl_rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t nl_rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static void nl_wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void nl_wr16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void nl_wr32be(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static uint32_t nl_rd32be(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3]; }
static void nl_wipe(void *v, size_t n) { volatile uint8_t *p = v; while (n--) *p++ = 0; }
static size_t nl_round4(size_t n) { return (n + 3u) & ~(size_t)3u; }

/* ---- __NWEncryptWithSK ---- */
int pp_nds_encrypt_sk(const uint8_t *hashsrc, size_t hashlen, const uint8_t *in, size_t n, uint8_t *out, size_t cap, size_t *olen)
{
    if (!in || !n || !out || !olen || n > 0xffffu) return -EINVAL;
    if (!hashsrc) hashlen = 0;
    size_t filler = 8 - (n + 5) % 8, body = n + filler + 5;
    if (12 + body > cap) return -ENOSPC;
    uint8_t key[8] = { 0 };
    for (int i = 0; i < 10; i++) pp_nds_hash1(key, 8, hashsrc, hashlen);
    uint8_t *d = out + 12;
    memcpy(d, in, n);                                         /* in and out may not overlap */
    memset(d + n, (int)filler, filler);
    uint8_t h[5] = { 0 }; pp_nds_hash1(h, 5, d, n + filler); memcpy(d + n + filler, h, 5);
    pp_nds_encrypt_blocks(key, d, body, d);
    nl_wr32(out, 1); nl_wr16(out + 4, 1); nl_wr16(out + 6, 6); nl_wr16(out + 8, (uint32_t)body); nl_wr16(out + 10, (uint32_t)n);
    *olen = 12 + body;
    nl_wipe(key, sizeof(key));
    return 0;
}

/* ---- rsa_crypt2 ---- */
static const uint8_t wrap_head1[8] = { 1, 0, 0, 0, 9, 0, 2, 0 };
static const uint8_t wrap_head2[16] = { 65, 0, 0, 0, 1, 0, 0, 0, 1, 0, 9, 0, 53, 0, 28, 0 };
int pp_nds_wrap(const uint8_t *server_key, size_t server_key_len, const uint8_t *in, size_t n, const uint8_t rnd[PP_NDS_WRAP_ENTROPY], uint8_t *out, size_t cap, size_t *olen)
{
    if (!server_key || !in || !n || !rnd || !out || !olen || n > PP_NDS_WRAP_MAX) return -EINVAL;
    {   /* ncpfs raises a 56-byte block and keeps 56 bytes of the result (modexpkey with bufsize 56): a modulus wider than that would silently lose the top of the result */
        struct pp_nds_key k; const uint8_t *nn; size_t nl;
        if (pp_nds_key_parse(server_key, server_key_len, &k) || pp_nds_key_chunk(&k, "NN", &nn, &nl)) return -EPROTO;
        while (nl && !nn[nl - 1]) nl--;
        if (!nl || nl > 56) return -EPROTO;
    }
    uint8_t b2[28], block[56], enc[PP_NDS_SK_MAX(PP_NDS_WRAP_MAX)];
    memcpy(b2, rnd, 28);
    block[0] = 11; memcpy(block + 1, b2, 28); memset(block + 29, 11, 11); memset(block + 40, 0, 16);
    pp_nds_hash1(block + 40, 5, block + 1, 39);
    pp_nds_hash1(block + 45, 2, block, 45);
    memcpy(block + 47, rnd + 28, 5);
    uint8_t wrapped[56];
    int e = pp_nds_rsa_public(server_key, server_key_len, block, wrapped, sizeof(block));
    size_t elen = 0;
    if (!e) e = pp_nds_encrypt_sk(b2, 28, in, n, enc, sizeof(enc), &elen);
    if (!e && 8 + 4 + 16 + 56 + 4 + nl_round4(elen) > cap) e = -ENOSPC;
    if (!e) {
        size_t at = 0;
        memcpy(out, wrap_head1, 8); at = 8;
        nl_wr32(out + at, (uint32_t)(elen + 76)); at += 4;
        memcpy(out + at, wrap_head2, 16); at += 16;
        memcpy(out + at, wrapped, 56); at += 56;
        nl_wr32(out + at, (uint32_t)elen); at += 4;
        memcpy(out + at, enc, elen); memset(out + at + elen, 0, nl_round4(elen) - elen); at += nl_round4(elen);
        *olen = at;
    }
    nl_wipe(b2, sizeof(b2)); nl_wipe(block, sizeof(block)); nl_wipe(wrapped, sizeof(wrapped)); nl_wipe(enc, sizeof(enc));
    return e;
}

/* ---- password hash ---- */
int pp_nds_password_hash(uint32_t pseudo_id, const char *password, int upper, uint8_t out[16])
{
    if (!password || !out) return -EINVAL;
    size_t n = strnlen(password, PP_NW_PASSWORD + 1);
    if (n > PP_NW_PASSWORD) return -ENAMETOOLONG;
    uint8_t id[4], buf[PP_NW_PASSWORD];
    nl_wr32be(id, pseudo_id);
    for (size_t i = 0; i < n; i++) {
        uint8_t c = (uint8_t)password[i];
        buf[i] = upper && c >= 'a' && c <= 'z' ? (uint8_t)(c - 32) : c;
    }
    pp_nw_shuffle(id, buf, n, out);
    nl_wipe(buf, sizeof(buf));
    return 0;
}

/* ---- BeginLogin ---- */
int pp_nds_begin_login_message(uint32_t object_id, uint8_t out[8])
{
    if (!out) return -EINVAL;
    nl_wr32(out, 0); nl_wr32be(out + 4, object_id);
    return 8;
}
int pp_nds_begin_login_parse(const uint8_t *reply, size_t n, uint32_t *pseudo_id, uint8_t seed[4])
{
    if (pseudo_id) *pseudo_id = 0;
    if (seed) memset(seed, 0, 4);
    if (!reply || n < 8 || !pseudo_id || !seed) return -EPROTO;
    *pseudo_id = nl_rd32be(reply); memcpy(seed, reply + 4, 4);
    return 0;
}

/* ---- FinishLogin ---- */
int pp_nds_finish_login_message(struct pp_nds_login *st, const uint8_t *server_key, size_t server_key_len, uint32_t object_id, const uint8_t pwd[16], const uint8_t seed[4],
                                int want_logindata, const uint8_t *entropy, size_t entropy_len, uint8_t *out, size_t cap)
{
    if (!st || !server_key || !pwd || !seed || !entropy || !out) return -EINVAL;
    memset(st, 0, sizeof(*st));
    if (entropy_len < PP_NDS_LOGIN_ENTROPY) return -EINVAL;
    uint8_t *cbuf = malloc(4 + 4 + 1024 + 4 + sizeof(st->proof)), *wrapped = malloc(PP_NDS_LOGIN_MESSAGE_MAX);
    if (!cbuf || !wrapped) { free(cbuf); free(wrapped); return -ENOMEM; }
    memcpy(st->pwd, pwd, 16);
    int e = pp_nds_encrypt_sk(pwd, 16, seed, 4, st->proof, sizeof(st->proof), &st->proof_len);   /* crypt1strc */
    size_t at = 0, wlen = 0;
    if (!e) {
        memcpy(st->random, entropy, PP_NDS_LOGIN_RANDOM);                                          /* 4 bytes, then the 1024 */
        memcpy(cbuf, st->random, 4); nl_wr32(cbuf + 4, 1024); memcpy(cbuf + 8, st->random + 4, 1024); at = 8 + 1024;
        nl_wr32(cbuf + at, (uint32_t)st->proof_len); memcpy(cbuf + at + 4, st->proof, st->proof_len); memset(cbuf + at + 4 + st->proof_len, 0, nl_round4(st->proof_len) - st->proof_len);
        at += 4 + nl_round4(st->proof_len);
        e = pp_nds_wrap(server_key, server_key_len, cbuf, at, entropy + PP_NDS_LOGIN_RANDOM, wrapped, PP_NDS_LOGIN_MESSAGE_MAX, &wlen);
    }
    int result = e;
    if (!e) {
        if (16 + wlen > cap) result = -ENOSPC;
        else {
            nl_wr32(out, 2); nl_wr32(out + 4, want_logindata ? 0 : 1); nl_wr32be(out + 8, object_id); nl_wr32(out + 12, (uint32_t)wlen);
            memcpy(out + 16, wrapped, wlen);
            result = (int)(16 + wlen);
        }
    }
    nl_wipe(cbuf, 4 + 4 + 1024 + 4 + sizeof(st->proof)); free(cbuf); nl_wipe(wrapped, PP_NDS_LOGIN_MESSAGE_MAX); free(wrapped);
    if (result < 0) nl_wipe(st, sizeof(*st));
    return result;
}
int pp_nds_finish_login_parse(const struct pp_nds_login *st, const uint8_t *reply, size_t n, uint8_t logindata[8], uint8_t *key, size_t key_cap, size_t *key_len)
{
    if (key_len) *key_len = 0;
    if (logindata) memset(logindata, 0, 8);
    if (!st || !reply || !logindata || !key || !key_len || !st->proof_len) return -EINVAL;
    if (n < 12 || n > PP_NDS_LOGIN_REPLY_MAX) return -EPROTO;
    uint32_t len = nl_rd32(reply + 8);
    if (len < 12 || len > n - 12) return -EPROTO;
    uint8_t *p = malloc(len);                                                                   /* decrypted in place: never in the caller's reply */
    if (!p) return -ENOMEM;
    memcpy(p, reply + 12, len);
    int e = -EPROTO;
    size_t n3, n2;
    uint8_t temp[8] = { 0 }, hashshuf[8] = { 0 }, h5[5] = { 0 };
    uint8_t *q = p;
    /* the outer layer: sealed with the hash of the proof (ten passes over the 28 bytes of crypt1strc) */
    if (nl_rd32(q) != 1 || nl_rd32(q + 4) != 0x00060001u) goto out;
    n3 = nl_rd16(q + 8);
    if (len < n3 + 12 || n3 < 13 || n3 % 8) goto out;
    q += 12;
    for (int i = 10; i; i--) pp_nds_hash1(temp, 8, st->proof, 28);
    pp_nds_decrypt_blocks(temp, q, n3, q);
    pp_nds_hash1(h5, 5, q, n3 - 5);
    if (memcmp(h5, q + n3 - 5, 5)) goto out;                                                      /* "Wrong hash" */
    if (memcmp(q, st->random, 4)) goto out;                                                       /* the echo of the first four random bytes: "Wrong hash #2" */
    n2 = nl_rd32(q + 4);
    if (n2 > 1024 || 8 + n2 > n3 - 5) goto out;
    q += 8;
    for (size_t i = 0; i < n2; i++) q[i] ^= st->random[4 + i];                                    /* tempbuf[i + 8] is the 1024 random bytes */
    /* the inner layer: the key, sealed with the password hash */
    if (n2 < 12 || nl_rd32(q) != 1 || nl_rd32(q + 4) != 0x00060001u) goto out;
    n3 = nl_rd16(q + 8);
    if (n3 + 12 > n2 || n3 < 8 || n3 % 8) goto out;
    q += 12;
    for (int i = 10; i; i--) pp_nds_hash1(hashshuf, 8, st->pwd, 16);
    pp_nds_decrypt_blocks(hashshuf, q, n3, q);
    if (nl_rd32(q) != 1 || nl_rd16(q + 4) != 2) goto out;
    n3 = nl_rd16(q + 6);
    if (n3 + 8 > (size_t)(p + len - q) || n3 + 10 > key_cap || n3 + 10 > PP_NDS_KEY_MAX_BYTES) { e = -ENOSPC; goto out; }
    q += 8;
    {   /* the key blob: header 1, 0 0 0, 3 0, 1 0, length, then the chunks */
        static const uint8_t head[8] = { 1, 0, 0, 0, 3, 0, 1, 0 };
        memcpy(key, head, 8); nl_wr16(key + 8, (uint32_t)n3); memcpy(key + 10, q, n3);
    }
    if (!pp_nds_key_check(key, n3 + 10)) { nl_wipe(key, n3 + 10); goto out; }                       /* "Post check failed" */
    *key_len = n3 + 10;
    memcpy(logindata, reply, 8);
    e = 0;
out:
    nl_wipe(p, len); free(p); nl_wipe(temp, sizeof(temp)); nl_wipe(hashshuf, sizeof(hashshuf));
    return e;
}

/* ---- attributes ---- */
int pp_nds_public_key_find(const uint8_t *value, size_t n, const uint8_t **blob, size_t *blob_len)
{
    struct pp_nds_key k;
    if (blob) *blob = NULL;
    if (blob_len) *blob_len = 0;
    if (!value || n < 12 || !blob || !blob_len) return -EPROTO;
    size_t ofs = nl_rd16(value + 10) + 0x1a;
    if (ofs > n || pp_nds_key_parse(value + ofs, n - ofs, &k) || ofs + k.blob_len > n || !pp_nds_key_check(value + ofs, k.blob_len)) return -EPROTO;
    *blob = value + ofs; *blob_len = k.blob_len;
    return 0;
}
static size_t utf16_put(uint8_t *out, const char *s)                                              /* ASCII to UTF-16LE with a terminator */
{
    size_t n = 0;
    for (; s[n]; n++) { out[2 * n] = (uint8_t)s[n]; out[2 * n + 1] = 0; }
    out[2 * n] = 0; out[2 * n + 1] = 0;
    return 2 * (n + 1);
}
static int utf16_is(const uint8_t *p, size_t bytes, const char *s)
{
    size_t n = strlen(s);
    if (bytes != 2 * (n + 1)) return 0;
    for (size_t i = 0; i < n; i++) if (p[2 * i] != (uint8_t)s[i] || p[2 * i + 1]) return 0;
    return !p[2 * n] && !p[2 * n + 1];
}
int pp_nds_read_attr_message(uint32_t entry_id, const char *attribute, uint8_t *out, size_t cap)
{
    if (!attribute || !out) return -EINVAL;
    size_t chars = strlen(attribute);
    if (!chars || chars > 64) return -EINVAL;
    for (size_t i = 0; i < chars; i++) if ((uint8_t)attribute[i] < 0x20 || (uint8_t)attribute[i] > 0x7e) return -EINVAL;
    size_t name_bytes = 2 * (chars + 1), total = 24 + 4 + 4 + nl_round4(name_bytes);
    if (total > cap) return -ENOSPC;
    nl_wr32(out, 1); nl_wr32(out + 4, 1); nl_wr32(out + 8, PP_NDS_NO_MORE_ITERATIONS); nl_wr32be(out + 12, entry_id);
    nl_wr32(out + 16, 1); nl_wr32(out + 20, 0);                                                          /* DS_ATTRIBUTE_VALUES, not all attributes */
    nl_wr32(out + 24, 1);                                                                             /* the attribute list: one name */
    nl_wr32(out + 28, (uint32_t)name_bytes);
    memset(out + 32, 0, nl_round4(name_bytes));
    utf16_put(out + 32, attribute);
    return (int)total;
}
int pp_nds_read_attr_parse_octets(const uint8_t *reply, size_t n, const char *attribute, const uint8_t **value, size_t *value_len)
{
    if (value) *value = NULL;
    if (value_len) *value_len = 0;
    if (!reply || !attribute || !value || !value_len || n < 8 + 4) return -EPROTO;
    if (nl_rd32(reply + 4) != 1) return -EPROTO;                                                      /* the info type echoed */
    size_t at = 8;
    if (nl_rd32(reply + at) != 1) return -EPROTO;                                                     /* one attribute */
    at += 4;
    if (n - at < 8) return -EPROTO;
    if (nl_rd32(reply + at) != PP_NDS_SYNTAX_OCTET_STRING) return -EPROTO;
    at += 4;
    uint32_t nl = nl_rd32(reply + at); at += 4;
    if (nl > n - at || nl_round4(nl) > n - at || !utf16_is(reply + at, nl, attribute)) return -EPROTO;
    at += nl_round4(nl);
    if (n - at < 4) return -EPROTO;
    uint32_t values = nl_rd32(reply + at); at += 4;
    if (values < 1 || n - at < 4) return -EPROTO;
    uint32_t vl = nl_rd32(reply + at); at += 4;
    if (vl > n - at) return -EPROTO;
    *value = reply + at; *value_len = vl;
    return 0;
}
int pp_nds_entry_dn_message(uint32_t entry_id, uint8_t out[16])
{
    if (!out) return -EINVAL;
    nl_wr32(out, 2); nl_wr32(out + 4, 0); nl_wr32(out + 8, PP_NDS_DSI_ENTRY_DN); nl_wr32be(out + 12, entry_id);
    return 16;
}
int pp_nds_entry_dn_parse(const uint8_t *reply, size_t n, uint8_t *name, size_t cap)
{
    if (!reply || !name || n < 4) return -EPROTO;
    uint32_t len = nl_rd32(reply);
    if (len < 2 || len > n - 4 || len % 2 || len > PP_NDS_NAME_MAX * 2u) return -EPROTO;
    if (reply[4 + len - 2] || reply[4 + len - 1]) return -EPROTO;                                  /* the terminator */
    if (len > cap) return -ENOSPC;
    memcpy(name, reply + 4, len);
    return (int)len;
}

/* ---- on a connection ---- */
int pp_nds_read_public_key(struct pp_ncpc *c, uint32_t entry_id, uint8_t *key, size_t key_cap, size_t *key_len, int32_t *nds_code)
{
    uint8_t msg[160], *reply = malloc(PP_NDS_READ_REPLY_MAX);
    if (key_len) *key_len = 0;
    if (!reply) return -ENOMEM;
    size_t got = 0;
    int n = pp_nds_read_attr_message(entry_id, "Public Key", msg, sizeof(msg)); /* l10n-ignore: NDS attribute name */
    int e = n < 0 ? n : pp_nds_request(c, PP_NDS_VERB_READ, msg, (size_t)n, reply, PP_NDS_READ_REPLY_MAX, &got, nds_code);
    const uint8_t *value = NULL, *blob = NULL; size_t vl = 0, bl = 0;
    if (!e) e = pp_nds_read_attr_parse_octets(reply, got, "Public Key", &value, &vl); /* l10n-ignore: NDS attribute name */
    if (!e) e = pp_nds_public_key_find(value, vl, &blob, &bl);
    if (!e && (!key || bl > key_cap)) e = -ENOSPC;
    if (!e) { memcpy(key, blob, bl); if (key_len) *key_len = bl; }
    free(reply);
    return e;
}
int pp_nds_entry_dn(struct pp_ncpc *c, uint32_t entry_id, uint8_t *name, size_t cap, int32_t *nds_code)
{
    uint8_t msg[16], reply[PP_NDS_NAME_MAX * 2 + 16]; size_t got = 0;
    int n = pp_nds_entry_dn_message(entry_id, msg);
    int e = pp_nds_request(c, PP_NDS_VERB_READ_ENTRY_INFO, msg, (size_t)n, reply, sizeof(reply), &got, nds_code);
    return e ? e : pp_nds_entry_dn_parse(reply, got, name, cap);
}
int pp_nds_login(struct pp_ncpc *c, uint32_t user_entry, uint32_t server_entry, const char *password, const uint8_t *entropy, size_t entropy_len, struct pp_nds_session *out,
                 int32_t *nds_code)
{
    if (out) memset(out, 0, sizeof(*out));
    if (nds_code) *nds_code = 0;
    if (!c || !password || !entropy || !out || entropy_len < PP_NDS_LOGIN_ENTROPY) return -EINVAL;
    uint8_t begin[8], reply[PP_NDS_LOGIN_REPLY_MAX], seed[4], hash[16], server_key[PP_NDS_KEY_MAX_BYTES];
    uint8_t *body = malloc(PP_NDS_LOGIN_MESSAGE_MAX);
    struct pp_nds_login *st = malloc(sizeof(*st));
    if (!body || !st) { free(body); free(st); return -ENOMEM; }
    size_t got = 0, key_len = 0; uint32_t pseudo = 0; int32_t code = 0;
    int e = pp_nds_begin_login_message(user_entry, begin) == 8 ? 0 : -EINVAL, grace = 0;
    if (!e) e = pp_nds_request(c, PP_NDS_VERB_BEGIN_LOGIN, begin, 8, reply, sizeof(reply), &got, &code);
    if (!e) e = pp_nds_begin_login_parse(reply, got, &pseudo, seed);
    if (!e) e = pp_nds_read_public_key(c, server_entry, server_key, sizeof(server_key), &key_len, &code);
    if (!e) e = pp_nds_password_hash(pseudo, password, 1, hash);
    int ml = 0;
    if (!e) { ml = pp_nds_finish_login_message(st, server_key, key_len, user_entry, hash, seed, 1, entropy, entropy_len, body, PP_NDS_LOGIN_MESSAGE_MAX); e = ml < 0 ? ml : 0; }
    if (!e) {
        e = pp_nds_request(c, PP_NDS_VERB_FINISH_LOGIN, body, (size_t)ml, reply, sizeof(reply), &got, &code);
        if (e && code == PP_NDS_ERR_PASSWORD_EXPIRED && got) { e = 0; grace = 1; }                 /* a grace login: the reply is the same */
    }
    if (!e) e = pp_nds_finish_login_parse(st, reply, got, out->logindata, out->private_key, sizeof(out->private_key), &out->private_len);
    if (!e) { out->user_entry = user_entry; out->grace = grace; }
    else nl_wipe(out, sizeof(*out));
    if (nds_code) *nds_code = code;
    nl_wipe(hash, sizeof(hash)); nl_wipe(st, sizeof(*st)); free(st); nl_wipe(body, PP_NDS_LOGIN_MESSAGE_MAX); free(body); nl_wipe(reply, sizeof(reply));
    nl_wipe(seed, sizeof(seed));
    return e;
}
