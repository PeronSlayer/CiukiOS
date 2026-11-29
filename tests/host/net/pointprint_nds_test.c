/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 22: the NDS slice (apps/libprint/pointprint_nds.c) against an authored directory-server model on the NetWare transport model
 * (pointprint_ncpipx_test.c, included without its main). The model is written from the ncpfs 2.2.6 layouts independently of the code under test: it decodes the
 * resolve message itself and checks every field. */
#define NCPIPX_NO_MAIN
#include "pointprint_ncpipx_test.c"
#include "../../../apps/libprint/pointprint_nds.h"
#include <strings.h>

static int (*nds_extra_verb)(uint32_t verb, const uint8_t *m, size_t n, uint8_t *out, size_t *out_len, int32_t *code);   /* c23: further verbs (the authentication test) */
static int32_t nds_reply_code;
static void (*nds_after_reply)(void);
static unsigned nds_enabled, nds_pings, nds_requests, nds_reply_chunk, nds_big_name_seen, nds_force_code, nds_garbage_reply, nds_stall;
static uint8_t nds_msg[4096]; static size_t nds_have, nds_want; static uint32_t nds_verb, nds_replycap;
static uint8_t nds_out[2048]; static size_t nds_out_len, nds_out_at; static int nds_receiving;
static uint32_t rd(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static const struct { const char *dn; uint32_t id; } entries[] = { {"CN=LASER.OU=SALES.O=ACME", 0x0100000au}, {"CN=Q 2.O=ACME", 0x0100000bu}, {"O=ACME", 0x01000001u} };
/* Resolve: the model decodes the message field by field. */
static void nds_resolve(const uint8_t *m, size_t n, uint8_t *out, size_t *out_len, int32_t *code)
{
    assert(n >= 12 + 4 + 8 + 8 && rd(m) == 0 && (rd(m + 4) & ~0x7fffu) == 0 && rd(m + 4) == (0x10u | 0x1u) && rd(m + 8) == 0);   /* version 0, CREATE_ID|ENTRY_ID, low confidence */
    uint32_t bytes = rd(m + 12); assert(bytes >= 2 && bytes % 2 == 0 && 16 + ((bytes + 3) & ~3u) + 16 == n);
    char name[300]; assert(bytes / 2 < sizeof(name));
    for (uint32_t i = 0; i < bytes / 2; i++) { assert(m[16 + 2 * i + 1] == 0); name[i] = (char)m[16 + 2 * i]; }
    assert(!name[bytes / 2 - 1]);
    for (uint32_t i = bytes; i < ((bytes + 3) & ~3u); i++) assert(!m[16 + i]);                       /* the pad is zero */
    const uint8_t *t = m + 16 + ((bytes + 3) & ~3u);
    assert(rd(t) == 1 && rd(t + 4) == 0 && rd(t + 8) == 1 && rd(t + 12) == 0);                       /* one transport, IPX, listed twice */
    if (strlen(name) > 200) nds_big_name_seen++;
    *code = -601; *out_len = 0;
    for (unsigned i = 0; i < sizeof(entries) / sizeof(entries[0]); i++) if (!strcasecmp(name, entries[i].dn)) {
        wr(out, 1); out[4] = (uint8_t)(entries[i].id >> 24); out[5] = (uint8_t)(entries[i].id >> 16); out[6] = (uint8_t)(entries[i].id >> 8); out[7] = (uint8_t)entries[i].id;
        *out_len = 8; *code = 0; return;
    }
}
static void nds_send_fragment(const uint8_t *req, int last_piece)
{
    /* reply: [length of the rest][next handle][code (first piece only)][data] */
    uint8_t r[600]; size_t at = 8, avail = nds_out_len - nds_out_at, take = avail > nds_reply_chunk ? nds_reply_chunk : avail;
    int first = nds_out_at == 0;
    if (first) at += 4;
    if (take) memcpy(r + at, nds_out + nds_out_at, take);
    nds_out_at += take; at += take;
    int more = nds_out_at < nds_out_len;
    wr(r, (uint32_t)(at - 4)); wr(r + 4, more ? 0x0000beefu : 0xffffffffu);
    if (first) wr(r + 8, (uint32_t)nds_reply_code);
    (void)last_piece;
    reply_ncp(req, 0, r, at);
}
static int nds_model(const uint8_t *p, size_t n)
{
    if (p[6] != PP_NDS_FUNCTION) return 0;
    assert(n >= 8);
    if (p[7] == PP_NDS_PING) {
        nds_pings++;
        if (!nds_enabled) { reply_ncp(p, 0xfb, NULL, 0); return 1; }                                   /* a plain NetWare 3.x server: no such call */
        assert(n == 8 + 3 && !p[8] && !p[9] && !p[10]);
        uint8_t r[64]; memset(r, 0, sizeof(r));
        const char *tree = nds_garbage_reply ? "BAD\x01TREE" : "CIUKI_TREE"; size_t l = strlen(tree) + 1;
        wr(r + 4, (uint32_t)(nds_garbage_reply == 2 ? 99 : l)); memcpy(r + 8, tree, l);
        reply_ncp(p, 0, r, nds_garbage_reply == 3 ? 6 : 8 + ((l + 3) & ~3u)); return 1;
    }
    assert(p[7] == PP_NDS_FRAGMENT && n >= 12);
    const uint8_t *b = p + 8; size_t bn = n - 8; uint32_t handle = rd(b);
    if (nds_stall) { reply_ncp(p, 0, NULL, 0); return 1; }
    if (!nds_receiving) {
        assert(handle == 0xffffffffu && bn >= 24 && rd(b + 4) == PP_NDS_FRAGMENT_PACKET - 8 && rd(b + 12) == 0);
        nds_requests++; nds_verb = rd(b + 16); nds_replycap = rd(b + 20); assert(nds_replycap == 256 || nds_replycap == 4 || nds_replycap == 1024 || nds_replycap == 1536 || (nds_extra_verb && nds_replycap <= 0x10000u));          /* the sizes the client announced */ nds_want = rd(b + 8) - 12; nds_have = 0; nds_out_len = nds_out_at = 0;
        assert(nds_want <= sizeof(nds_msg) && bn - 24 <= nds_want);
        memcpy(nds_msg, b + 24, bn - 24); nds_have = bn - 24; nds_receiving = 1;
    } else if (nds_have < nds_want) {
        assert(handle == 0x00000001u && bn >= 4); size_t d = bn - 4; assert(nds_have + d <= nds_want);
        memcpy(nds_msg + nds_have, b + 4, d); nds_have += d;
    } else {                                                                                            /* the client asks for the next piece of the reply */
        assert(handle == 0x0000beefu && bn == 4 && nds_out_at < nds_out_len);
        nds_send_fragment(p, 0); if (nds_out_at == nds_out_len) nds_receiving = 0; return 1;
    }
    if (nds_have < nds_want) { uint8_t r[8]; wr(r, 4); wr(r + 4, 1); reply_ncp(p, 0, r, 8); return 1; }      /* more request pieces, please */
    int32_t code = 0;
    if (nds_extra_verb && nds_extra_verb(nds_verb, nds_msg, nds_want, nds_out, &nds_out_len, &code)) { /* handled by the extra verbs */ }
    else { assert(nds_verb == PP_NDS_VERB_RESOLVE_NAME); nds_resolve(nds_msg, nds_want, nds_out, &nds_out_len, &code); }
    if (nds_force_code) code = (int32_t)nds_force_code;                                                 /* a result forced by the test */
    nds_reply_code = code;
    nds_send_fragment(p, 1);
    if (nds_out_at == nds_out_len) nds_receiving = 0;
    if (nds_after_reply) { void (*f)(void) = nds_after_reply; nds_after_reply = NULL; f(); }          /* c25: state that changes once the reply is out (signing starts after it) */
    return 1;
}
static void nds_reset(void) { nds_extra_verb = NULL; nds_after_reply = NULL; nds_enabled = 1; nds_pings = nds_requests = nds_big_name_seen = nds_force_code = nds_garbage_reply = nds_stall = 0; nds_reply_chunk = 400; nds_receiving = 0; extra_function = nds_model; }
static int expect_name(const char *ctx, const char *name, const char *want)
{
    char out[PP_NDS_NAME_MAX]; int e = pp_nds_name_complete(ctx, name, out);
    if (!want) return e == -EINVAL && !out[0];
    return !e && !strcmp(out, want);
}
int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    /* ---- names: Novell's rules ---- */
    assert(expect_name("OU=Sales.O=Acme", "CN=Laser", "CN=Laser.OU=Sales.O=Acme"));                          /* relative: the context follows */
    assert(expect_name(".OU=Sales.O=Acme", "CN=Laser", "CN=Laser.OU=Sales.O=Acme"));                         /* the context may carry its leading period */
    assert(expect_name("OU=Sales.O=Acme", ".CN=Laser.O=Acme", "CN=Laser.O=Acme"));                           /* a leading period: complete */
    assert(expect_name("OU=Sales.O=Acme", "CN=Laser.", "CN=Laser.O=Acme"));                                  /* one trailing period removes one object of the context */
    assert(expect_name("OU=Sales.O=Acme", "CN=Laser..", "CN=Laser"));                                        /* two remove both */
    assert(expect_name("OU=Sales.O=Acme", "CN=Laser...", NULL));                                             /* more than the context has */
    assert(expect_name("", "CN=Laser", "CN=Laser") && expect_name(NULL, "Laser.Acme", "Laser.Acme"));        /* no context: the name stands */
    assert(expect_name("Sales.Acme", "Laser", "Laser.Sales.Acme"));                                          /* typeless names */
    assert(expect_name("O=Acme", "CN=Q\\.One", "CN=Q\\.One.O=Acme"));                                        /* an escaped period is part of the object */
    assert(expect_name("O=Acme", "", NULL) && expect_name("O=Acme", ".", NULL) && expect_name("O=Acme", "..", NULL) && expect_name("O=Acme", ".a..b", NULL));
    assert(expect_name("O=Acme", "a b.c", "a b.c.O=Acme") && expect_name("O=Acme", "caf\xc3\xa9", NULL));    /* space is a character, non-ASCII is refused */
    { char big[400]; memset(big, 'x', sizeof(big) - 1); big[sizeof(big) - 1] = 0; assert(expect_name("O=Acme", big, NULL)); char c[PP_NDS_NAME_MAX]; assert(pp_nds_name_complete(NULL, NULL, c) == -EINVAL && pp_nds_name_complete(NULL, "a", NULL) == -EINVAL); }
    /* ---- codecs ---- */
    uint8_t b[4]; assert(pp_nds_ping_body(b) == 4 && !memcmp(b, "\1\0\0\0", 4) && pp_nds_ping_body(NULL) == -EINVAL);
    char tree[PP_NDS_TREE_MAX + 1];
    uint8_t pr[64]; memset(pr, 0, sizeof(pr)); wr(pr + 4, 11); memcpy(pr + 8, "CIUKI_TREE", 11);
    assert(!pp_nds_parse_ping(pr, 20, tree) && !strcmp(tree, "CIUKI_TREE"));
    assert(pp_nds_parse_ping(pr, 7, tree) == -ENOENT && !tree[0] && pp_nds_parse_ping(pr, 18, tree) == -ENOENT);         /* shorter than the name it announces */
    wr(pr + 4, 0); assert(pp_nds_parse_ping(pr, 20, tree) == -ENOENT);
    wr(pr + 4, PP_NDS_TREE_MAX + 2); assert(pp_nds_parse_ping(pr, 64, tree) == -ENOENT);                                  /* a tree name over 32 characters */
    wr(pr + 4, 11); pr[18] = 'X'; assert(pp_nds_parse_ping(pr, 20, tree) == -ENOENT);                                     /* not NUL-terminated */
    pr[18] = 0; pr[8] = 1; assert(pp_nds_parse_ping(pr, 20, tree) == -ENOENT);                                           /* a control character */
    uint8_t msg[640]; int m = pp_nds_resolve_message(msg, sizeof(msg), "O=ACME", 0x11u);
    /* by hand from ncpfs __NWDSResolvePrep: version 0, flags 0x11, confidence 0, string (14 bytes, padded to 16), then {1, IPX} twice */
    static const uint8_t golden[] = {0,0,0,0, 0x11,0,0,0, 0,0,0,0, 14,0,0,0, 'O',0,'=',0,'A',0,'C',0,'M',0,'E',0,0,0, 0,0, 1,0,0,0, 0,0,0,0, 1,0,0,0, 0,0,0,0};
    assert(m == (int)sizeof(golden) && !memcmp(msg, golden, sizeof(golden)));
    assert(pp_nds_resolve_message(msg, 20, "O=ACME", 0x11u) == -ENOSPC && pp_nds_resolve_message(msg, sizeof(msg), "", 0) == -EINVAL && pp_nds_resolve_message(msg, sizeof(msg), "O=A", 0x80000000u) == -EINVAL &&
           pp_nds_resolve_message(NULL, 10, "x", 0) == -EINVAL);
    struct pp_nds_entry en; uint8_t rr[16] = {1,0,0,0, 0x01,0,0,0x0a};
    assert(!pp_nds_parse_resolve(rr, 8, &en) && en.kind == 1 && en.id == 0x0100000au);
    assert(pp_nds_parse_resolve(rr, 7, &en) == -EPROTO && !en.kind);
    rr[0] = 2; assert(pp_nds_parse_resolve(rr, 8, &en) == -EPROTO && !pp_nds_parse_resolve(rr, 12, &en) && en.kind == 2);
    rr[0] = 3; assert(!pp_nds_parse_resolve(rr, 4, &en) && en.kind == 3 && !en.id);
    rr[0] = 9; assert(pp_nds_parse_resolve(rr, 8, &en) == -EPROTO && pp_nds_parse_resolve(NULL, 8, &en) == -EPROTO);
    assert(pp_nds_errno(0) == 0 && pp_nds_errno(-601) == -ENOENT && pp_nds_errno(-672) == -EACCES && pp_nds_errno(-669) == -EACCES && pp_nds_errno(-399) == -EIO);
    /* ---- round c26: the full resolve reply (ncpfs NWDSResolveName99 layouts, written here byte by byte) ---- */
    {   struct pp_nds_resolved rv; uint8_t b[512]; size_t n;
        static const uint8_t ipx_a[12] = {0,0,0,1, 0,0,0,0,0,2, 0x04,0x51}, ipx_b[12] = {0,0,0,3, 0,0,0,0,0,4, 0x04,0x51}, ipx_c[12] = {0,0,0,5, 0,0,0,0,0,6, 0x12,0x34};
#define PUT32(at, v) do { wr(b + (at), (v)); } while (0)
#define PUT_ADDR(at, type, data, len) do { PUT32(at, type); PUT32((at) + 4, len); memcpy(b + (at) + 8, data, len); } while (0)
        /* LOCAL: the ID is big-endian on the wire */
        memset(b, 0, sizeof(b)); PUT32(0, 1); b[4] = 0x01; b[7] = 0x0a;
        assert(!pp_nds_parse_resolve_full(b, 8, &rv) && rv.kind == 1 && rv.have_id && rv.id == 0x0100000au && !rv.remote && !rv.servers);
        for (size_t k = 0; k < 8; k++) assert(pp_nds_parse_resolve_full(b, k, &rv) == -EPROTO && !rv.kind && !rv.have_id);
        /* REMOTE: id, reserved, a count of addresses of the one server (IPX twice with a UDP address between: both IPX kept, in order) */
        memset(b, 0, sizeof(b)); PUT32(0, 2); b[4] = 0x00; b[5] = 0x12; b[6] = 0x34; b[7] = 0x56; PUT32(8, 0); PUT32(12, 3);
        PUT_ADDR(16, 0, ipx_a, 12); PUT_ADDR(36, 1, "\x7f\0\0\1", 4); PUT_ADDR(48, 0, ipx_b, 12); n = 68;
        assert(!pp_nds_parse_resolve_full(b, n, &rv) && rv.kind == 2 && rv.remote && !rv.have_id && rv.id == 0x00123456u && rv.servers == 2 && !memcmp(rv.server[0].network, ipx_a, 4) &&
               !memcmp(rv.server[0].node, ipx_a + 4, 6) && rv.server[0].socket == 0x0451 && !memcmp(rv.server[1].node, ipx_b + 4, 6));
        for (size_t k = 0; k < n; k++) assert(pp_nds_parse_resolve_full(b, k, &rv) == -EPROTO && !rv.servers);
        PUT32(12, 65); assert(pp_nds_parse_resolve_full(b, n, &rv) == -EPROTO);                                                  /* more addresses than any server has */
        PUT32(12, 3); PUT32(40, 0xfffffff0u); assert(pp_nds_parse_resolve_full(b, n, &rv) == -EPROTO);                            /* an address longer than the reply */
        /* ALIAS: the counted UTF-16 name (the padding of the last item may be missing) */
        memset(b, 0, sizeof(b)); PUT32(0, 3); PUT32(4, 18); for (unsigned i = 0; i < 9; i++) b[8 + 2 * i] = (uint8_t)"CN=Q.O=A"[i]; n = 28;
        assert(!pp_nds_parse_resolve_full(b, n, &rv) && rv.kind == 3 && !strcmp(rv.alias, "CN=Q.O=A") && !rv.have_id && !rv.servers && !pp_nds_parse_resolve_full(b, 26, &rv) && !strcmp(rv.alias, "CN=Q.O=A"));
        for (size_t k = 0; k < 26; k++) assert(pp_nds_parse_resolve_full(b, k, &rv) == -EPROTO && !rv.alias[0]);
        PUT32(4, 17); assert(pp_nds_parse_resolve_full(b, n, &rv) == -EPROTO); PUT32(4, 18);                                       /* an odd length */
        b[8 + 16] = 'X'; assert(pp_nds_parse_resolve_full(b, n, &rv) == -EPROTO); b[8 + 16] = 0;                                     /* no terminator */
        b[9] = 1; assert(pp_nds_parse_resolve_full(b, n, &rv) == -EPROTO); b[9] = 0;                                                 /* not ASCII */
        b[8] = 7; assert(pp_nds_parse_resolve_full(b, n, &rv) == -EPROTO); b[8] = 'C';                                               /* a control character */
        PUT32(4, 2); memset(b + 8, 0, 4); assert(pp_nds_parse_resolve_full(b, 12, &rv) == -EPROTO);                                  /* an empty name */
        PUT32(4, 0); assert(pp_nds_parse_resolve_full(b, 8, &rv) == -EPROTO);
        PUT32(4, 2 * PP_NDS_NAME_MAX); assert(pp_nds_parse_resolve_full(b, 8 + 2 * PP_NDS_NAME_MAX > sizeof(b) ? sizeof(b) : 8 + 2 * PP_NDS_NAME_MAX, &rv) == -EPROTO);   /* longer than a name can be */
        /* REFERRAL: a depth, a server count, each server with its own address count; non-IPX and wrong-length addresses are skipped, the first IPX address of a server is its candidate */
        memset(b, 0, sizeof(b)); PUT32(0, 4); PUT32(4, 3); PUT32(8, 3);
        PUT32(12, 1); PUT_ADDR(16, 1, "\x7f\0\0\1", 4);                                                                            /* a server reachable only over UDP */
        PUT32(28, 1); PUT_ADDR(32, 0, ipx_b, 12);                                                                                     /* IPX */
        PUT32(52, 3); PUT_ADDR(56, 0, ipx_a, 10); PUT_ADDR(76, 1, "\1\2\3\4", 4); PUT_ADDR(88, 0, ipx_c, 12); n = 108;            /* a 10-byte "IPX" address (wrong length), UDP, then a good one */
        assert(!pp_nds_parse_resolve_full(b, n, &rv) && rv.kind == 4 && !rv.have_id && !rv.remote && rv.servers == 2 && !memcmp(rv.server[0].node, ipx_b + 4, 6) && rv.server[1].socket == 0x1234);
        for (size_t k = 0; k < n; k++) assert(pp_nds_parse_resolve_full(b, k, &rv) == -EPROTO && !rv.servers);
        PUT32(8, 0); assert(!pp_nds_parse_resolve_full(b, n, &rv) && rv.servers == 0);                                              /* no servers: the caller sees nothing to follow */
        PUT32(8, 0xffffffffu); assert(pp_nds_parse_resolve_full(b, n, &rv) == -EPROTO);                                             /* more listed than present (capped at 1024, then read) */
        { uint8_t big[4096]; memset(big, 0, sizeof(big)); wr(big, 4); wr(big + 4, 0); wr(big + 8, 20); size_t at = 12;
          for (unsigned i = 0; i < 20; i++) { wr(big + at, 1); wr(big + at + 4, 0); wr(big + at + 8, 12); memcpy(big + at + 12, ipx_a, 12); big[at + 12 + 3] = (uint8_t)i; at += 24; }
          assert(!pp_nds_parse_resolve_full(big, at, &rv) && rv.servers == PP_NDS_REFERRAL_SERVERS && rv.server[7].network[3] == 7); }                  /* 20 servers: the first eight are kept */
        /* REFERRAL_AND_ENTRY: with an ID it is the answer; with 0xffffffff the servers follow (no depth) */
        memset(b, 0, sizeof(b)); PUT32(0, 6); PUT32(4, 0); b[8] = 0x01; b[11] = 0x2a;
        assert(!pp_nds_parse_resolve_full(b, 12, &rv) && rv.kind == 6 && rv.have_id && rv.id == 0x0100002au && !rv.servers);
        memset(b + 8, 0xff, 4); PUT32(12, 1); PUT32(16, 1); PUT_ADDR(20, 0, ipx_b, 12); n = 40;
        assert(!pp_nds_parse_resolve_full(b, n, &rv) && rv.kind == 6 && !rv.have_id && rv.servers == 1 && !memcmp(rv.server[0].node, ipx_b + 4, 6));
        for (size_t k = 0; k < n; k++) assert(pp_nds_parse_resolve_full(b, k, &rv) == -EPROTO);
        /* anything else, and no input */
        memset(b, 0, sizeof(b)); PUT32(0, 5); assert(pp_nds_parse_resolve_full(b, 16, &rv) == -EPROTO); PUT32(0, 0); assert(pp_nds_parse_resolve_full(b, 16, &rv) == -EPROTO);
        assert(pp_nds_parse_resolve_full(NULL, 8, &rv) == -EPROTO && pp_nds_parse_resolve_full(b, 8, NULL) == -EPROTO);
#undef PUT32
#undef PUT_ADDR
    }
    puts("PASS NDS codecs: Novell name completion (context, leading and trailing periods, escapes), the ping reply rules of ncpfs, the resolve message byte for byte, reply kinds, the full resolve reply (local, remote, alias, referral, referral-and-entry: every truncation, bounds), error mapping");
    /* ---- on a connection ---- */
    struct pp_ncpc c; struct pp_ipx_addr addr; memset(&addr, 0, sizeof(addr)); memcpy(addr.network, servers[0].net, 4); memcpy(addr.node, servers[0].node, 6); addr.socket = 0x0451;
    world_reset(); nds_reset();
    assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0));
    assert(!pp_nds_ping(&c, tree) && !strcmp(tree, "CIUKI_TREE") && nds_pings == 1);
    char dn[PP_NDS_NAME_MAX]; int32_t code = 7;
    assert(!pp_nds_name_complete("OU=SALES.O=ACME", "CN=laser", dn));
    assert(!pp_nds_resolve(&c, dn, &en, &code) && !code && en.kind == PP_NDS_REPLY_LOCAL_ENTRY && en.id == 0x0100000au && nds_requests == 1);
    assert(!pp_nds_resolve(&c, "O=ACME", &en, &code) && en.id == 0x01000001u);
    assert(pp_nds_resolve(&c, "CN=NOBODY.O=ACME", &en, &code) == -ENOENT && code == -601 && !en.id);                  /* the directory's "no such entry" */
    /* a request that needs a second packet (a long name), and the same with the reply cut into pieces */
    { char longdn[PP_NDS_NAME_MAX]; memset(longdn, 'a', 200); longdn[200] = 0; strcat(longdn, ".O=ACME");
      assert(pp_nds_resolve(&c, longdn, &en, &code) == -ENOENT && code == -601 && nds_big_name_seen == 1); }
    nds_reply_chunk = 3; assert(!pp_nds_resolve(&c, "CN=Q 2.O=ACME", &en, &code) && en.id == 0x0100000bu);          /* three bytes per reply piece: three pieces */
    nds_reply_chunk = 400;
    { uint8_t big[16]; size_t got = 0; nds_reply_chunk = 400;
      assert(pp_nds_request(&c, PP_NDS_VERB_RESOLVE_NAME, msg, (size_t)pp_nds_resolve_message(msg, sizeof(msg), "O=ACME", 0x11u), big, 4, &got, &code) == -EMSGSIZE);   /* the reply does not fit */ }
    /* directory result codes and transport failures */
    nds_force_code = (unsigned)-672; assert(pp_nds_resolve(&c, "O=ACME", &en, &code) == -EACCES && code == -672);       /* no access */
    nds_force_code = (unsigned)-123; assert(pp_nds_resolve(&c, "O=ACME", &en, &code) == -EIO && code == -123);
    nds_force_code = 0; assert(pp_nds_resolve(&c, "O=ACME", &en, &code) == 0 && !code);
    c.retries = 2; c.timeout_ms = 50; nds_stall = 1;
    assert(pp_nds_resolve(&c, "O=ACME", &en, &code) == -EPROTO);                                                        /* a reply with no fragment header */
    nds_stall = 0; nds_receiving = 0;
    pp_ncpc_close(&c);
    /* ping against servers that are not directory servers, and against bad replies */
    world_reset(); nds_reset(); nds_enabled = 0; assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0) && pp_nds_ping(&c, tree) == -ENOENT && !tree[0] && nds_pings == 1);
    pp_ncpc_close(&c);
    for (unsigned g = 1; g <= 3; g++) { world_reset(); nds_reset(); nds_garbage_reply = g; assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0) && pp_nds_ping(&c, tree) == -ENOENT); pp_ncpc_close(&c); }
    assert(pp_nds_ping(NULL, tree) == -EINVAL);
    puts("PASS NDS on a connection: ping (tree name), resolve name by fragments (request cut in two, reply in pieces, too-small buffer), the directory's own codes, servers without directory services, malformed replies");
    puts("PASS P3 NDS slice");
    return 0;
}
