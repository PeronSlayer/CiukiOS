/* SPDX-License-Identifier: GPL-2.0-or-later
 * fx-pointprint continuation 22: see pointprint_nds.h. */
#include "pointprint_nds.h"
#include <errno.h>
#include <string.h>

static void le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static int name_chars_ok(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) { unsigned char c = (unsigned char)s[i]; if (c < 32 || c >= 127) return 0; }
    return 1;
}
/* The objects of a name, left to right, split at unescaped periods (a backslash escapes the next character, as in NDS names). */
static int split(const char *s, size_t n, size_t starts[], size_t lens[], unsigned cap, unsigned *count)
{
    unsigned k = 0; size_t at = 0;
    while (at <= n) {
        size_t b = at;
        while (at < n && s[at] != '.') { if (s[at] == '\\' && at + 1 < n) at++; at++; }
        if (at == b) return -EINVAL;                                     /* an empty object */
        if (k == cap) return -EINVAL;
        starts[k] = b; lens[k] = at - b; k++;
        if (at == n) break;
        at++;                                                             /* the period */
        if (at == n) return -EINVAL;                                      /* a trailing period is handled before the split */
    }
    *count = k; return 0;
}
int pp_nds_name_complete(const char *context, const char *name, char out[PP_NDS_NAME_MAX])
{
    if (out) out[0] = 0;
    if (!out || !name || !*name) return -EINVAL;
    size_t nl = strnlen(name, PP_NDS_NAME_MAX), cl = context ? strnlen(context, PP_NDS_NAME_MAX) : 0;
    if (nl >= PP_NDS_NAME_MAX || cl >= PP_NDS_NAME_MAX || !name_chars_ok(name, nl) || (context && !name_chars_ok(context, cl))) return -EINVAL;
    const char *ctx = context ? context : "";
    if (cl && *ctx == '.') { ctx++; cl--; }                              /* the context is itself a complete name */
    if (*name == '.') {                                                   /* complete: the leading period only says so */
        const char *r = name + 1; size_t rl = nl - 1;
        size_t st[64], ln[64]; unsigned n;
        if (!rl || r[rl - 1] == '.' || split(r, rl, st, ln, 64, &n)) return -EINVAL;
        memcpy(out, r, rl); out[rl] = 0; return 0;
    }
    unsigned trailing = 0;
    while (nl && name[nl - 1] == '.' && !(nl >= 2 && name[nl - 2] == '\\')) { nl--; trailing++; }
    if (!nl) return -EINVAL;
    size_t st[64], ln[64]; unsigned n;
    if (split(name, nl, st, ln, 64, &n)) return -EINVAL;
    size_t cs[64], cn[64]; unsigned cc = 0;
    if (cl && split(ctx, cl, cs, cn, 64, &cc)) return -EINVAL;
    if (trailing > cc) return -EINVAL;                                    /* more periods than the context has objects */
    size_t keep_from = trailing < cc ? cs[trailing] : cl;                 /* the context without its first `trailing` objects */
    size_t keep = cl - keep_from;
    if (nl + (keep ? 1 : 0) + keep >= PP_NDS_NAME_MAX) return -EINVAL;
    memcpy(out, name, nl);
    if (keep) { out[nl] = '.'; memcpy(out + nl + 1, ctx + keep_from, keep); nl += 1 + keep; }
    out[nl] = 0; return 0;
}
int pp_nds_ping_body(uint8_t out[4]) { if (!out) return -EINVAL; out[0] = PP_NDS_PING; out[1] = out[2] = out[3] = 0; return 4; }
int pp_nds_parse_ping(const uint8_t *reply, size_t n, char tree[PP_NDS_TREE_MAX + 1])
{
    if (tree) tree[0] = 0;
    if (!reply || n < 8) return -ENOENT;
    uint32_t len = rd32(reply + 4);
    if (len > n - 8 || len == 0 || len > PP_NDS_TREE_MAX + 1 || reply[8 + len - 1]) return -ENOENT;
    for (uint32_t i = 0; i + 1 < len; i++) if (reply[8 + i] < 32 || reply[8 + i] >= 127) return -ENOENT;
    if (tree) memcpy(tree, reply + 8, len);
    return 0;
}
static int put_string(uint8_t *out, size_t cap, size_t *at, const char *s)
{
    size_t chars = strlen(s) + 1, bytes = chars * 2, padded = (bytes + 3) & ~(size_t)3;
    if (*at + 4 + padded > cap) return -ENOSPC;
    le32(out + *at, (uint32_t)bytes); *at += 4;
    for (size_t i = 0; i < chars; i++) { out[*at + 2 * i] = (uint8_t)s[i]; out[*at + 2 * i + 1] = 0; }
    if (padded > bytes) memset(out + *at + bytes, 0, padded - bytes);
    *at += padded; return 0;
}
int pp_nds_resolve_message(uint8_t *out, size_t cap, const char *name, uint32_t flags)
{
    if (!out || !name || !*name || strnlen(name, PP_NDS_NAME_MAX) >= PP_NDS_NAME_MAX || !name_chars_ok(name, strlen(name)) || (flags & ~0x7fffu)) return -EINVAL;
    size_t at = 0;
    if (cap < 12) return -ENOSPC;
    le32(out, 0); le32(out + 4, flags); le32(out + 8, 0); at = 12;                  /* DS_RESOLVE_V0, flags, DCV_LOW_CONF */
    int e = put_string(out, cap, &at, name); if (e) return e;
    for (int twice = 0; twice < 2; twice++) {                                       /* the transport list, twice */
        if (at + 8 > cap) return -ENOSPC;
        le32(out + at, 1); le32(out + at + 4, PP_NDS_TRANSPORT_IPX); at += 8;
    }
    return (int)at;
}
int pp_nds_parse_resolve(const uint8_t *r, size_t n, struct pp_nds_entry *out)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!r || !out || n < 4) return -EPROTO;
    uint32_t kind = rd32(r);
    if (kind == PP_NDS_REPLY_LOCAL_ENTRY || kind == PP_NDS_REPLY_REMOTE_ENTRY) {
        if (n < 8 || (kind == PP_NDS_REPLY_REMOTE_ENTRY && n < 12)) return -EPROTO;
        out->kind = kind; out->id = (uint32_t)r[4] << 24 | (uint32_t)r[5] << 16 | (uint32_t)r[6] << 8 | r[7];
        return 0;
    }
    if (kind == PP_NDS_REPLY_ALIAS || kind == PP_NDS_REPLY_REFERRAL || kind == PP_NDS_REPLY_REFERRAL_AND_ENTRY) { out->kind = kind; return 0; }
    return -EPROTO;
}
int pp_nds_errno(int32_t code)
{
    if (!code) return 0;
    if (code == PP_NDS_ERR_NO_SUCH_ENTRY) return -ENOENT;
    if (code == PP_NDS_ERR_NO_ACCESS || code == PP_NDS_ERR_FAILED_AUTHENTICATION) return -EACCES;
    return -EIO;
}
int pp_nds_ping(struct pp_ncpc *c, char tree[PP_NDS_TREE_MAX + 1])
{
    uint8_t body[4], reply[128];
    if (tree) tree[0] = 0;
    int n = pp_nds_ping_body(body); if (n < 0) return n;
    int got = pp_ncpc_call(c, PP_NDS_FUNCTION, body, (size_t)n, reply, sizeof(reply));
    if (got == -EMSGSIZE) return -ENOENT;
    if (got < 0) return got == -EIO ? -ENOENT : got;                       /* a server without directory services answers with a completion code */
    return pp_nds_parse_ping(reply, (size_t)got, tree);
}
/* The fragment transport, as ncp_send_nds_frag: the first packet carries the sizes and the verb, every later one only the handle; the reply comes back in pieces
 * until the server's handle is -1. */
int pp_nds_request(struct pp_ncpc *c, uint32_t verb, const void *message, size_t n, uint8_t *reply, size_t reply_cap, size_t *reply_len, int32_t *nds_code)
{
    if (reply_len) *reply_len = 0;
    if (nds_code) *nds_code = 0;
    if (!c || (n && !message) || (reply_cap && !reply) || n > 0x10000u || reply_cap > 0x10000u) return -EINVAL;
    const uint8_t *in = message; size_t left = n, got_total = 0;
    uint32_t handle = 0xffffffffu; int first = 1, first_reply = 1; int32_t code = -399;
    uint8_t packet[PP_NDS_FRAGMENT_PACKET + 8], wire[PP_NDS_FRAGMENT_PACKET + 64];
    unsigned rounds = 0;
    do {
        if (++rounds > 4096) return -EPROTO;
        size_t room = PP_NDS_FRAGMENT_PACKET, at = 0;
        packet[at++] = PP_NDS_FRAGMENT;
        le32(packet + at, handle); at += 4;
        if (first) {
            le32(packet + at, PP_NDS_FRAGMENT_PACKET - 8); le32(packet + at + 4, (uint32_t)n + 12); le32(packet + at + 8, 0);
            le32(packet + at + 12, verb); le32(packet + at + 16, (uint32_t)reply_cap); at += 20; room -= 25; first = 0;
        } else room -= 5;
        size_t take = room > left ? left : room;
        if (take) memcpy(packet + at, in, take);
        at += take; in += take; left -= take;
        int got = pp_ncpc_call(c, PP_NDS_FUNCTION, packet, at, wire, sizeof(wire));
        if (got < 0) return got;
        if (got < 8) return -EPROTO;
        uint32_t frag = rd32(wire);
        if (frag < 4 || frag > (uint32_t)got - 4) return -EPROTO;
        handle = rd32(wire + 4); frag -= 4;
        if (frag) {
            size_t hdr = 8;
            if (first_reply) { if (frag < 4) return -EPROTO; code = (int32_t)rd32(wire + 8); hdr = 12; frag -= 4; first_reply = 0; }
            if (frag > (uint32_t)got - hdr) return -EPROTO;
            if (got_total + frag > reply_cap) return -EMSGSIZE;
            if (reply) memcpy(reply + got_total, wire + hdr, frag);
            got_total += frag;
        } else if (handle != 0xffffffffu && left == 0) return -EPROTO;   /* a next fragment with nothing to send would loop for ever */
    } while (handle != 0xffffffffu);
    if (left || first_reply) return -EPROTO;
    if (reply_len) *reply_len = got_total;
    if (nds_code) *nds_code = code;
    return pp_nds_errno(code);
}
int pp_nds_resolve(struct pp_ncpc *c, const char *name, struct pp_nds_entry *out, int32_t *nds_code)
{
    uint8_t msg[640], reply[256]; size_t got = 0;
    if (out) memset(out, 0, sizeof(*out));
    int n = pp_nds_resolve_message(msg, sizeof(msg), name, PP_NDS_RESOLVE_CREATE_ID | PP_NDS_RESOLVE_ENTRY_ID);
    if (n < 0) return n;
    int e = pp_nds_request(c, PP_NDS_VERB_RESOLVE_NAME, msg, (size_t)n, reply, sizeof(reply), &got, nds_code);
    if (e) return e;
    return pp_nds_parse_resolve(reply, got, out);
}

/* ---- round c26: the full resolve reply (referrals, remote entries, aliases) ---- */
struct rd { const uint8_t *p; size_t n, at; int bad; };
static uint32_t rd_le(struct rd *r) { if (r->bad || r->n - r->at < 4) { r->bad = 1; return 0; } uint32_t v = rd32(r->p + r->at); r->at += 4; return v; }
static uint32_t rd_be(struct rd *r) { if (r->bad || r->n - r->at < 4) { r->bad = 1; return 0; } const uint8_t *q = r->p + r->at; r->at += 4; return (uint32_t)q[0] << 24 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 8 | q[3]; }
static const uint8_t *rd_bytes(struct rd *r, size_t len)         /* `len` bytes, the position moves on to the next multiple of four (ROUNDPKT) */
{
    size_t padded = (len + 3) & ~(size_t)3;
    if (r->bad || len > r->n - r->at || padded < len) { r->bad = 1; return NULL; }
    const uint8_t *q = r->p + r->at;
    r->at += padded > r->n - r->at ? r->n - r->at : padded;       /* the last item may omit its padding */
    return q;
}
/* One address list entry set: `count` addresses (type, length, data); the first IPX one is kept in `*first` (when `first_ok` is not yet set). */
static void rd_addresses(struct rd *r, uint32_t count, struct pp_ipx_addr *first, int *first_ok)
{
    for (uint32_t i = 0; i < count && !r->bad; i++) {
        uint32_t type = rd_le(r), len = rd_le(r);
        const uint8_t *d = rd_bytes(r, len);
        if (r->bad) return;
        if (type == PP_NDS_TRANSPORT_IPX && len == 12 && !*first_ok) {
            memcpy(first->network, d, 4); memcpy(first->node, d + 4, 6); first->socket = (uint16_t)(d[10] << 8 | d[11]); *first_ok = 1;
        }
    }
}
static void rd_servers(struct rd *r, uint32_t listed, struct pp_nds_resolved *out)
{
    if (listed > PP_NDS_REFERRAL_MAX_LISTED) listed = PP_NDS_REFERRAL_MAX_LISTED;
    for (uint32_t i = 0; i < listed && !r->bad; i++) {
        uint32_t count = rd_le(r);
        if (r->bad || count > 64) { r->bad = 1; return; }
        struct pp_ipx_addr a; int ok = 0; memset(&a, 0, sizeof(a));
        rd_addresses(r, count, &a, &ok);
        if (ok && out->servers < PP_NDS_REFERRAL_SERVERS) out->server[out->servers++] = a;
    }
}
int pp_nds_parse_resolve_full(const uint8_t *reply, size_t n, struct pp_nds_resolved *out)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!reply || !out) return -EPROTO;
    struct rd r = { reply, n, 0, 0 };
    uint32_t kind = rd_le(&r);
    switch (kind) {
    case PP_NDS_REPLY_LOCAL_ENTRY:
        out->id = rd_be(&r); out->have_id = 1; break;
    case PP_NDS_REPLY_REMOTE_ENTRY: {
        out->id = rd_be(&r); (void)rd_le(&r);
        uint32_t count = rd_le(&r);
        if (r.bad || count > 64) { r.bad = 1; break; }
        struct pp_ipx_addr a; int ok = 0; memset(&a, 0, sizeof(a));
        for (uint32_t i = 0; i < count && !r.bad; i++) {                   /* every IPX address of the one server that holds the entry, in order */
            uint32_t type = rd_le(&r), len = rd_le(&r); const uint8_t *d = rd_bytes(&r, len);
            if (r.bad) break;
            if (type == PP_NDS_TRANSPORT_IPX && len == 12 && out->servers < PP_NDS_REFERRAL_SERVERS) {
                memcpy(a.network, d, 4); memcpy(a.node, d + 4, 6); a.socket = (uint16_t)(d[10] << 8 | d[11]); out->server[out->servers++] = a; ok = 1;
            }
        }
        (void)ok; out->remote = 1; break;
    }
    case PP_NDS_REPLY_ALIAS: {
        uint32_t bytes = rd_le(&r); const uint8_t *d = rd_bytes(&r, bytes);
        if (r.bad || !bytes || (bytes & 1) || bytes / 2 >= PP_NDS_NAME_MAX) { r.bad = 1; break; }
        if (d[bytes - 2] || d[bytes - 1]) { r.bad = 1; break; }
        for (uint32_t i = 0; i + 1 < bytes / 2; i++) {
            if (d[2 * i + 1] || d[2 * i] < 32 || d[2 * i] >= 127) { r.bad = 1; break; }
            out->alias[i] = (char)d[2 * i];
        }
        if (!r.bad && !out->alias[0]) r.bad = 1;
        break;
    }
    case PP_NDS_REPLY_REFERRAL:
        (void)rd_le(&r);                                                   /* the depth */
        rd_servers(&r, rd_le(&r), out); break;
    case PP_NDS_REPLY_REFERRAL_AND_ENTRY: {
        (void)rd_le(&r);
        uint32_t id = rd_be(&r);
        if (r.bad) break;
        if (id != 0xffffffffu) { out->id = id; out->have_id = 1; break; }
        rd_servers(&r, rd_le(&r), out); break;
    }
    default: r.bad = 1; break;
    }
    if (r.bad) { memset(out, 0, sizeof(*out)); return -EPROTO; }
    out->kind = kind;
    return 0;
}
int pp_nds_resolve_full(struct pp_ncpc *c, const char *name, struct pp_nds_resolved *out, int32_t *nds_code)
{
    uint8_t msg[640], reply[1536]; size_t got = 0;
    if (out) memset(out, 0, sizeof(*out));
    int n = pp_nds_resolve_message(msg, sizeof(msg), name, PP_NDS_RESOLVE_CREATE_ID | PP_NDS_RESOLVE_ENTRY_ID);
    if (n < 0) return n;
    int e = pp_nds_request(c, PP_NDS_VERB_RESOLVE_NAME, msg, (size_t)n, reply, sizeof(reply), &got, nds_code);
    if (e) return e;
    return pp_nds_parse_resolve_full(reply, got, out);
}
