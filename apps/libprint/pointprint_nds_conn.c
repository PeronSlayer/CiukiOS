/* SPDX-License-Identifier: GPL-2.0-or-later
 * fx-pointprint round c25: see pointprint_nds_conn.h. */
#include "pointprint_nds_conn.h"
#include "pointprint_ncp_login.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

static uint32_t nc_rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void nc_wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void nc_wr32be(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void nc_wipe(void *v, size_t n) { volatile uint8_t *p = v; while (n--) *p++ = 0; }

/* ---- the server's own entry ---- */
int pp_nds_server_address_message(uint8_t out[8])
{
    if (!out) return -EINVAL;
    nc_wr32(out, 0); nc_wr32(out + 4, 0);                                 /* version 0, name form 0 */
    return 8;
}
int pp_nds_server_dn_parse(const uint8_t *reply, size_t n, char dn[PP_NDS_NAME_MAX])
{
    if (dn) dn[0] = 0;
    if (!reply || !dn || n < 8) return -EPROTO;                          /* at least a name length and an (empty) address count */
    uint32_t len = nc_rd32(reply);
    if (len < 4 || len % 2 || len > n - 4 || len / 2 > PP_NDS_NAME_MAX) return -EPROTO;
    const uint8_t *p = reply + 4;
    if (p[len - 2] || p[len - 1]) return -EPROTO;                         /* NWDSPtrDN: the terminator */
    for (uint32_t i = 0; i + 1 < len / 2; i++) {
        if (p[2 * i + 1] || p[2 * i] < 0x20 || p[2 * i] > 0x7e) { dn[0] = 0; return -EPROTO; }
        dn[i] = (char)p[2 * i];
    }
    dn[len / 2 - 1] = 0;
    return 0;
}
int pp_nds_server_dn(struct pp_ncpc *c, char dn[PP_NDS_NAME_MAX], int32_t *nds_code)
{
    uint8_t msg[8], reply[PP_NDS_NAME_MAX * 2 + 256]; size_t got = 0;
    if (dn) dn[0] = 0;
    int n = pp_nds_server_address_message(msg);
    int e = pp_nds_request(c, PP_NDS_VERB_GET_SERVER_ADDRESS, msg, (size_t)n, reply, sizeof(reply), &got, nds_code);
    return e ? e : pp_nds_server_dn_parse(reply, got, dn);
}

/* ---- discovery ---- */
int pp_nds_sap_tree_name(const char *tree, char out[PP_NDS_TREE_MAX + 1])
{
    if (out) out[0] = 0;
    if (!tree || !out) return -EINVAL;
    size_t n = strnlen(tree, PP_NDS_TREE_MAX + 1);
    if (!n || n > PP_NDS_TREE_MAX) return -EINVAL;
    for (size_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)tree[i];
        if (ch < 33 || ch > 126) return -EINVAL;
        out[i] = ch >= 'a' && ch <= 'z' ? (char)(ch - 32) : (char)ch;
    }
    memset(out + n, '_', PP_NDS_TREE_MAX - n); out[PP_NDS_TREE_MAX] = 0;
    return 0;
}
int pp_sap_find_tree(const struct pp_ipx_ops *ops, const char *tree, unsigned attempts, unsigned timeout_ms, struct pp_sap_server *out)
{
    char name[PP_NDS_TREE_MAX + 1];
    int e = pp_nds_sap_tree_name(tree, name);
    return e ? e : pp_sap_find(ops, PP_SAP_DIRECTORY_SERVER, name, attempts, timeout_ms, out);
}
int pp_nds_server_context_name(const char *server_dn, const char *user, char out[PP_NDS_NAME_MAX])
{
    if (out) out[0] = 0;
    if (!server_dn || !user || !out || !*user) return -EINVAL;
    size_t ul = strnlen(user, PP_NDS_NAME_MAX);
    if (ul >= PP_NDS_NAME_MAX || user[0] == '.' || user[ul - 1] == '.') return -EINVAL;      /* only for a relative name without trailing periods (nds_login_auth) */
    const char *dot = strchr(server_dn, '.');
    if (!dot) return -EINVAL;                                                                /* a server directly under the root has no context to borrow */
    size_t sl = strnlen(dot, PP_NDS_NAME_MAX);
    if (ul + sl >= PP_NDS_NAME_MAX) return -ENAMETOOLONG;
    memcpy(out, user, ul); memcpy(out + ul, dot, sl); out[ul + sl] = 0;
    return 0;
}

/* ---- authentication of the connection (NWDSAuthenticateConn) ---- */
int pp_nds_authenticate(struct pp_ncpc *c, const struct pp_nds_session *login, uint32_t server_entry, const uint8_t *entropy, size_t entropy_len, int32_t *nds_code)
{
    if (nds_code) *nds_code = 0;
    if (!c || !login || !entropy || login->private_len < 10 || entropy_len < PP_NDS_AUTH_ENTROPY) return -EINVAL;
    uint8_t *server_key = malloc(PP_NDS_KEY_MAX_BYTES), *user_key = malloc(PP_NDS_KEY_MAX_BYTES), *reply = malloc(2048), *body = malloc(4096), *signbuf = malloc(512);
    uint8_t *name = malloc(PP_NDS_NAME_MAX * 2 + 8);
    int e = server_key && user_key && reply && body && signbuf && name ? 0 : -ENOMEM;
    size_t skl = 0, ukl = 0, got = 0, nl = 0, sbl = 0; int32_t code = 0; uint8_t begin[12], authid[4] = { 0 };
    const uint8_t *seed = entropy, *root = entropy + 4, *wrap_rnd = entropy + 4 + PP_NDS_SIGN_ROOT, *finish_rnd = entropy + 4 + PP_NDS_SIGN_ROOT + PP_NDS_WRAP_ENTROPY;
    size_t finish_rnd_len = entropy_len - (4 + PP_NDS_SIGN_ROOT + PP_NDS_WRAP_ENTROPY);
    if (!e) e = pp_nds_read_public_key(c, server_entry, server_key, PP_NDS_KEY_MAX_BYTES, &skl, &code);                 /* get_public_key(server_name) */
    if (!e) { int n = pp_nds_begin_auth_message(login->user_entry, seed, begin); e = n == 12 ? 0 : -EINVAL; }
    if (!e) e = pp_nds_request(c, PP_NDS_VERB_BEGIN_AUTH, begin, 12, reply, 2048, &got, &code);                         /* nds_beginauth2 */
    if (!e) e = pp_nds_begin_auth_parse(reply, got, server_key, skl, seed, authid);
    if (!e) { int n = pp_nds_entry_dn(c, login->user_entry, name, PP_NDS_NAME_MAX * 2, &code); if (n < 0) e = n; else nl = (size_t)n; }   /* __NWDSGetObjectDNUnicode */
    if (!e) e = pp_nds_read_public_key(c, login->user_entry, user_key, PP_NDS_KEY_MAX_BYTES, &ukl, &code);              /* get_public_key(user) */
    if (!e && c->sign_wanted) e = pp_nds_wrap(server_key, skl, root, PP_NDS_SIGN_ROOT, wrap_rnd, signbuf, 512, &sbl);  /* rsa_crypt of the signing root */
    int bl = 0;
    if (!e) { bl = pp_nds_finish_auth_message_sk(user_key, ukl, login->private_key, login->private_len, authid, login->logindata, name, nl, finish_rnd, finish_rnd_len,
                                                  c->sign_wanted ? signbuf : NULL, c->sign_wanted ? sbl : 0, body, 4096); e = bl < 0 ? bl : 0; }
    if (!e) e = pp_nds_request(c, PP_NDS_VERB_FINISH_AUTH, body, (size_t)bl, reply, 2048, &got, &code);                 /* __NWDSFinishAuthenticationV0 */
    if (!e && c->sign_wanted) { pp_ncp_sign_start(&c->sign, root); c->sign_active = 1; }                                /* ncp_sign_start */
    if (nds_code) *nds_code = code;
    nc_wipe(authid, sizeof(authid));
    for (int k = 0; k < 4; k++) { void *w = k == 0 ? (void *)server_key : k == 1 ? (void *)user_key : k == 2 ? (void *)body : (void *)signbuf; size_t wn = k < 2 ? PP_NDS_KEY_MAX_BYTES : k == 2 ? 4096 : 512; if (w) nc_wipe(w, wn); }
    free(server_key); free(user_key); free(reply); free(body); free(signbuf); free(name);
    return e;
}

/* ---- the logon ---- */
static int resolve_user(struct pp_ncpc *c, const char *name, uint32_t *entry, int32_t *code)
{
    struct pp_nds_entry r;
    int e = pp_nds_resolve(c, name, &r, code);
    if (e) return e;
    if (r.kind != PP_NDS_REPLY_LOCAL_ENTRY) return -EXDEV;                 /* an alias, a referral or an entry on another server: not followed */
    *entry = r.id; return 0;
}
int pp_nds_logon(struct pp_ncpc *c, const struct pp_nds_config *cfg, const char *user, const char *password, const uint8_t *entropy, size_t entropy_len,
                 struct pp_nds_logon_result *out, int32_t *nds_code)
{
    if (out) memset(out, 0, sizeof(*out));
    if (nds_code) *nds_code = 0;
    if (!c || !user || !password || !entropy || !out || entropy_len < PP_NDS_LOGON_ENTROPY) return -EINVAL;
    char complete[PP_NDS_NAME_MAX], server_dn[PP_NDS_NAME_MAX]; int32_t code = 0;
    int e = pp_nds_name_complete(cfg ? cfg->context : "", user, complete);
    if (!e) e = pp_nds_server_dn(c, server_dn, &code);
    if (!e) e = resolve_user(c, server_dn, &out->server_entry, &code);                         /* the server's entry: its Public Key is the key of the exchange */
    if (!e) {
        e = resolve_user(c, complete, &out->user_entry, &code);
        if (e == -ENOENT) {                                                                    /* "User not found in current context. Trying server context..." */
            char other[PP_NDS_NAME_MAX];
            if (!pp_nds_server_context_name(server_dn, user, other)) {
                int e2 = resolve_user(c, other, &out->user_entry, &code);
                if (!e2) { e = 0; out->fell_back = 1;  memcpy(complete, other, sizeof(complete)); }
                else if (e2 != -ENOENT) e = e2;
            }
        }
    }
    if (!e) e = pp_nds_login(c, out->user_entry, out->server_entry, password, entropy, entropy_len, &out->session, &code);
    if (!e) {
        out->grace = out->session.grace;
        e = pp_nds_authenticate(c, &out->session, out->server_entry, entropy + PP_NDS_LOGIN_ENTROPY, entropy_len - PP_NDS_LOGIN_ENTROPY, &code);
    }
    if (nds_code) *nds_code = code;
    if (e) { nc_wipe(out, sizeof(*out)); return e; }
    memcpy(out->user_dn, complete, sizeof(out->user_dn));
    return 0;
}

/* ---- password verbs (lib/ds/setkeys.c) ---- */
static int begin_login(struct pp_ncpc *c, uint32_t user_entry, uint32_t *pseudo, uint8_t seed[4], int32_t *code)
{
    uint8_t begin[8], reply[64]; size_t got = 0;
    int e = pp_nds_begin_login_message(user_entry, begin) == 8 ? 0 : -EINVAL;
    if (!e) e = pp_nds_request(c, PP_NDS_VERB_BEGIN_LOGIN, begin, 8, reply, sizeof(reply), &got, code);
    return e ? e : pp_nds_begin_login_parse(reply, got, pseudo, seed);
}
/* DSV_VERIFY_PASSWORD / DSV_CHANGE_PASSWORD request: version, the entry (big endian), the length of the wrapped blob, the blob. */
static int password_request(struct pp_ncpc *c, uint32_t verb, uint32_t version, uint32_t entry, const uint8_t *wrapped, size_t wl, int32_t *code)
{
    uint8_t *body = malloc(12 + wl), reply[16]; size_t got = 0;
    if (!body) return -ENOMEM;
    nc_wr32(body, version); nc_wr32be(body + 4, entry); nc_wr32(body + 8, (uint32_t)wl); memcpy(body + 12, wrapped, wl);
    int e = pp_nds_request(c, verb, body, 12 + wl, reply, sizeof(reply), &got, code);
    nc_wipe(body, 12 + wl); free(body); return e;
}
int pp_nds_verify_password(struct pp_ncpc *c, uint32_t user_entry, uint32_t server_entry, const char *password, const uint8_t *entropy, size_t entropy_len, int32_t *nds_code)
{
    if (nds_code) *nds_code = 0;
    if (!c || !password || !entropy || entropy_len < PP_NDS_VERIFY_ENTROPY) return -EINVAL;
    uint8_t seed[4], hash[16], enc[PP_NDS_SK_MAX(4)], wrapped[256], server_key[PP_NDS_KEY_MAX_BYTES]; uint32_t pseudo = 0; int32_t code = 0; size_t el = 0, wl = 0, kl = 0;
    int e = begin_login(c, user_entry, &pseudo, seed, &code);
    if (!e) e = pp_nds_read_public_key(c, server_entry, server_key, sizeof(server_key), &kl, &code);
    if (!e) e = pp_nds_password_hash(pseudo, password, 0, hash);                                 /* "other NWDS*Password functions do NOT uppercase password" */
    if (!e) e = pp_nds_encrypt_sk(hash, 16, seed, 4, enc, sizeof(enc), &el);
    if (!e) e = pp_nds_wrap(server_key, kl, enc, el, entropy, wrapped, sizeof(wrapped), &wl);
    if (!e) e = password_request(c, PP_NDS_VERB_VERIFY_PASSWORD, 1, user_entry, wrapped, wl, &code);
    if (nds_code) *nds_code = code;
    nc_wipe(hash, sizeof(hash)); nc_wipe(enc, sizeof(enc)); nc_wipe(seed, sizeof(seed));
    return e;
}
int pp_nds_change_password(struct pp_ncpc *c, uint32_t user_entry, uint32_t server_entry, const char *old_password, const char *new_password, const uint8_t *entropy,
                           size_t entropy_len, int *grace, int32_t *nds_code)
{
    if (grace) *grace = 0;
    if (nds_code) *nds_code = 0;
    if (!c || !old_password || !new_password || !entropy || entropy_len < PP_NDS_CHANGE_ENTROPY || !*new_password) return -EINVAL;
    size_t newlen = strnlen(new_password, PP_NW_PASSWORD + 1);
    if (newlen > PP_NW_PASSWORD) return -ENAMETOOLONG;
    uint8_t seed[4], old_hash[16], new_hash[16], server_key[PP_NDS_KEY_MAX_BYTES], *body = malloc(PP_NDS_LOGIN_MESSAGE_MAX), *reply = malloc(PP_NDS_LOGIN_REPLY_MAX);
    struct pp_nds_login *st = malloc(sizeof(*st)); struct pp_nds_session *sess = malloc(sizeof(*sess));
    uint8_t *inner = malloc(PP_NDS_KEY_MAX_BYTES + 16), *sealed = malloc(PP_NDS_SK_MAX(PP_NDS_KEY_MAX_BYTES + 16)), *clear = malloc(16 + 4 + 16 + PP_NDS_SK_MAX(PP_NDS_KEY_MAX_BYTES + 16)), *wrapped = malloc(2048);
    int e = body && reply && st && sess && inner && sealed && clear && wrapped ? 0 : -ENOMEM; uint32_t pseudo = 0; int32_t code = 0; size_t got = 0, kl = 0, sl = 0, wl = 0, cl = 0;
    int ml = 0;
    if (!e) e = begin_login(c, user_entry, &pseudo, seed, &code);
    if (!e) e = pp_nds_read_public_key(c, server_entry, server_key, sizeof(server_key), &kl, &code);
    if (!e) e = pp_nds_password_hash(pseudo, old_password, 0, old_hash);
    if (!e) e = pp_nds_password_hash(pseudo, new_password, 0, new_hash);
    /* __NWDSGetPrivateKey with the old password's hash, no login data wanted */
    if (!e) { ml = pp_nds_finish_login_message(st, server_key, kl, user_entry, old_hash, seed, 0, entropy, PP_NDS_LOGIN_ENTROPY, body, PP_NDS_LOGIN_MESSAGE_MAX); e = ml < 0 ? ml : 0; }
    if (!e) {
        e = pp_nds_request(c, PP_NDS_VERB_FINISH_LOGIN, body, (size_t)ml, reply, PP_NDS_LOGIN_REPLY_MAX, &got, &code);
        if (e && code == PP_NDS_ERR_PASSWORD_EXPIRED && got) { e = 0; if (grace) *grace = 1; }
    }
    if (!e) e = pp_nds_finish_login_parse(st, reply, got, sess->logindata, sess->private_key, sizeof(sess->private_key), &sess->private_len);
    if (!e && sess->private_len < 10) e = -EPROTO;
    if (!e) {
        /* the key as the password seals it: 1, 2, the 16-bit length, the chunks (ncpfs rewrites the 10-byte header in place and encrypts from byte 2) */
        size_t n3 = sess->private_len - 10;
        nc_wr32(inner, 1); inner[4] = 2; inner[5] = 0; inner[6] = (uint8_t)n3; inner[7] = (uint8_t)(n3 >> 8); memcpy(inner + 8, sess->private_key + 10, n3);
        e = pp_nds_encrypt_sk(new_hash, 16, inner, n3 + 8, sealed, PP_NDS_SK_MAX(PP_NDS_KEY_MAX_BYTES + 16), &sl);
        if (!e) {
            /* the plain message: the seed, the old hash, the new password's length, the new hash, the sealed key; wrapped for the server */
            memcpy(clear, seed, 4); memcpy(clear + 4, old_hash, 16); nc_wr32(clear + 20, (uint32_t)newlen); memcpy(clear + 24, new_hash, 16); memcpy(clear + 40, sealed, sl);
            cl = 40 + sl;
            e = pp_nds_wrap(server_key, kl, clear, cl, entropy + PP_NDS_LOGIN_ENTROPY, wrapped, 2048, &wl);
        }
    }
    if (!e) e = password_request(c, PP_NDS_VERB_CHANGE_PASSWORD, 0, user_entry, wrapped, wl, &code);
    if (nds_code) *nds_code = code;
    nc_wipe(old_hash, sizeof(old_hash)); nc_wipe(new_hash, sizeof(new_hash)); nc_wipe(seed, sizeof(seed));
    if (body) { nc_wipe(body, PP_NDS_LOGIN_MESSAGE_MAX); free(body); }
    if (reply) { nc_wipe(reply, PP_NDS_LOGIN_REPLY_MAX); free(reply); }
    if (st) { nc_wipe(st, sizeof(*st)); free(st); }
    if (sess) { nc_wipe(sess, sizeof(*sess)); free(sess); }
    if (inner) { nc_wipe(inner, PP_NDS_KEY_MAX_BYTES + 16); free(inner); }
    if (sealed) { nc_wipe(sealed, PP_NDS_SK_MAX(PP_NDS_KEY_MAX_BYTES + 16)); free(sealed); }
    if (clear) { nc_wipe(clear, 16 + 4 + 16 + PP_NDS_SK_MAX(PP_NDS_KEY_MAX_BYTES + 16)); free(clear); }
    if (wrapped) { nc_wipe(wrapped, 2048); free(wrapped); }
    nc_wipe(server_key, sizeof(server_key));
    return e;
}
