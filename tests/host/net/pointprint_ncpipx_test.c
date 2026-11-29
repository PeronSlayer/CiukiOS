/* fx-pointprint continuation 18: the NetWare print transport (apps/libprint/pointprint_ncp_ipx.c) against an authored
 * NetWare server model: SAP lookup, the NCP service connection with the ncpfs retransmit rule, bindery reads over it,
 * and one print job (create, write in pieces, close and start). The model follows the wire facts of
 * pointprint_ncp_ipx.h; it is written independently of the code under test. SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint_ncp_ipx.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the authored network and server ---- */
#define QUEUE_ID 0x00123456u
#define CONN 0x0102u
static struct { uint8_t net[4], node[6]; const char *name; } servers[] = {
    {{0, 0, 0, 1}, {0, 0, 0, 0, 0, 2}, "NW_SERVER"}, {{0, 0, 0, 3}, {0, 0, 0, 0, 0, 4}, "OTHER"}};
struct dg { uint8_t d[600]; size_t n; };
static struct dg replies[32]; static unsigned reply_head, reply_count;
static unsigned tree_sap_queries_seen __attribute__((unused)), bindery_lookups __attribute__((unused));   /* c25: read by the NDS provider test */
static unsigned long virtual_ms, sends, sap_queries, duplicates, cancel_after_sends;
static unsigned drop_replies, noise, blackout, queue_full, write_fail_completion;
/* continuation 19: login, logout and job removal. The proof the model accepts for ALICE (object 0x01000102, password "secret", login key
 * 11 22 33 44 55 66 77 88) is a known answer computed by the independent oracle of pointprint_ncp_login_cases.py. */
#define USER_ID 0x01000102u
static const uint8_t LOGIN_KEY[8] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
static const uint8_t ALICE_PROOF[8] = {0x5d, 0x0a, 0xa8, 0xf3, 0x24, 0x85, 0x6b, 0x5d};
static unsigned change_calls __attribute__((unused)), password_changed __attribute__((unused));   /* round c26: Keyed Change Password */
static unsigned no_encrypted_login, key_requests, login_state, password_expired, jobs_removed, remove_refused, logouts, logins_attempted;
static uint32_t removed_queue, removed_job;
static unsigned blackout_after_create;
/* continuation 20: size and signature negotiation, signed requests and signed replies. ALICE_SIGN_ROOT is a known answer of the independent
 * oracle of pointprint_ncp_sign_cases.py (the root for the stored form of "SECRET" under object 0x01000102 and the login key above). */
static const uint8_t ALICE_SIGN_ROOT[8] = {0xe6, 0x72, 0xe7, 0xe9, 0xe9, 0xc2, 0xa5, 0x89};
/* the bindery's GUEST account (object 0x0000000b, empty password): the proof and the signature root, also known answers of the oracles */
#define GUEST_ID 0x0000000bu
static const uint8_t GUEST_PROOF[8] = {0xc3, 0x28, 0x2a, 0x73, 0x98, 0x9c, 0x77, 0x8f};
static const uint8_t GUEST_SIGN_ROOT[8] = {0xa1, 0xcc, 0x16, 0x68, 0xd5, 0x69, 0x3e, 0x5c};
static const uint8_t *login_root;                               /* the root of the user who logged in last */
static unsigned sign_required, sign_conflict, legacy_only, no_negotiation, neg_size_reply, neg_calls, sign_agreed, sign_on, signed_requests, unsigned_refused,
                bad_signature, forge_reply, unsigned_replies, neg_options_seen[4], neg_sizes_seen[4];
static struct pp_ncp_sign srv_sign; static uint8_t last_sig[8]; static char last_login_name[64];
static uint8_t last_seq; static unsigned last_valid; static struct dg last_reply;
/* round c26: a second server that answers NCP (servers[1]); a destination that is no server is dropped (a dead or unreachable one). cur_server is the server of the open connection. */
static unsigned cur_server, allow_servers = 1, drop_unknown, create_server __attribute__((unused)) = 99, conns_to_server[3] __attribute__((unused));
static unsigned conn_open, job_started, job_created; static uint8_t file[4096]; static size_t file_len; static uint8_t last_request[600];
static uint8_t first_request[600]; static size_t first_request_len; static uint8_t captured_alloc[16]; static size_t captured_alloc_len;
static void push(const void *d, size_t n) { assert(n <= sizeof(replies[0].d) && reply_count < 32); struct dg *r = &replies[(reply_head + reply_count++) % 32]; memcpy(r->d, d, n); r->n = n; }
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void reply_ncp(const uint8_t *req, unsigned completion, const void *data, size_t n)
{
    struct dg r; memset(&r, 0, sizeof(r));
    put16(r.d, 0x3333); r.d[2] = req[2]; r.d[3] = req[3]; r.d[4] = req[4]; r.d[5] = req[5]; r.d[6] = (uint8_t)completion; r.d[7] = 0;
    if (n) memcpy(r.d + 8, data, n);
    r.n = 8 + n;
    if (sign_on && !unsigned_replies) {
        /* the model's own transcription of the signed block: root, total length (the packet before the signature), the first 52 bytes after the
         * six-byte header, hashed from the running value after the request */
        uint8_t block[64], h[16]; memset(block, 0, sizeof(block)); memcpy(block, srv_sign.root, 8);
        block[8] = (uint8_t)r.n; block[9] = (uint8_t)(r.n >> 8); block[10] = (uint8_t)(r.n >> 16); block[11] = (uint8_t)(r.n >> 24);
        memcpy(block + 12, r.d + 6, r.n - 6 < 52 ? r.n - 6 : 52);
        pp_nw_sign_hash(srv_sign.last, block, h); memcpy(r.d + r.n, h, 8); r.n += 8;
    }
    last_reply = r; last_valid = 1; last_seq = req[2];
    if (blackout) return;
    if (noise) {
        uint8_t ack[8] = {0x99, 0x99, req[2], req[3], req[4], req[5], 0, 0}; push(ack, 8);                     /* positive acknowledgement */
        uint8_t wrong_seq[8] = {0x33, 0x33, (uint8_t)(req[2] + 7), req[3], req[4], req[5], 0, 0}; push(wrong_seq, 8);
        uint8_t wrong_conn[8] = {0x33, 0x33, req[2], (uint8_t)(req[3] + 1), req[4], req[5], 0, 0}; push(wrong_conn, 8);
        uint8_t shorty[5] = {0x33, 0x33, req[2], req[3], req[4]}; push(shorty, 5);
    }
    if (drop_replies) { drop_replies--; return; }
    if (forge_reply && sign_on) { struct dg bad = r; bad.d[r.n - 3] ^= 0x10; push(bad.d, bad.n); }       /* a reply whose signature is wrong, first */
    push(r.d, r.n);
}
static void be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void function23(const uint8_t *req, size_t n)
{
    const uint8_t *b = req + 7; size_t bn = n - 7;
    assert(bn >= 3); unsigned len = (unsigned)b[0] << 8 | b[1], sub = b[2]; assert(len == bn - 2);
    if (sub == 53) {            /* Get Bindery Object ID: type BE, pstring name */
        bindery_lookups++;
        unsigned type = (unsigned)b[3] << 8 | b[4], l = b[5]; char name[64] = {0}; memcpy(name, b + 6, l);
        if (type == 3 && !strcmp(name, "PQ_LASER")) {
            uint8_t r[54]; memset(r, 0, sizeof(r)); be32(r, QUEUE_ID); put16(r + 4, 3); memcpy(r + 6, name, strlen(name)); reply_ncp(req, 0, r, sizeof(r));
        } else if (type == 1 && !strcmp(name, "ALICE")) {
            uint8_t r[54]; memset(r, 0, sizeof(r)); be32(r, USER_ID); put16(r + 4, 1); memcpy(r + 6, name, strlen(name)); reply_ncp(req, 0, r, sizeof(r));
        } else if (type == 1 && !strcmp(name, "GUEST")) {
            uint8_t r[54]; memset(r, 0, sizeof(r)); be32(r, GUEST_ID); put16(r + 4, 1); memcpy(r + 6, name, strlen(name)); reply_ncp(req, 0, r, sizeof(r));
        } else reply_ncp(req, 0xfc, NULL, 0);
    } else if (sub == 23) {      /* Get Login Key */
        assert(len == 1); key_requests++;
        if (no_encrypted_login) { reply_ncp(req, 0xff, NULL, 0); return; }
        reply_ncp(req, 0, LOGIN_KEY, 8);
    } else if (sub == 24) {      /* Keyed Object Login: proof, object type BE, Pascal name; never a password */
        char who[64] = {0}; assert(b[13] < 48 && len == 1 + 8 + 2 + 1 + b[13] && !b[11] && b[12] == 1); memcpy(who, b + 14, b[13]);
        for (size_t i = 3; i + 6 <= bn; i++) assert(memcmp(b + i, "secret", 6) && memcmp(b + i, "SECRET", 6));
        logins_attempted++; strcpy(last_login_name, who);
        const uint8_t *proof = !strcmp(who, "ALICE") ? ALICE_PROOF : !strcmp(who, "GUEST") ? GUEST_PROOF : NULL;
        if (!proof || memcmp(b + 3, proof, 8)) { reply_ncp(req, 0xc5, NULL, 0); return; }     /* bad password */
        login_root = !strcmp(who, "ALICE") ? ALICE_SIGN_ROOT : GUEST_SIGN_ROOT;
        login_state = 1; reply_ncp(req, password_expired ? 0xdf : 0, NULL, 0);
        if (sign_agreed) { pp_ncp_sign_start(&srv_sign, login_root); sign_on = 1; }     /* the reply to the login is the last unsigned one */
    } else if (sub == 75) {      /* round c26: Keyed Change Password: the old password's proof, type BE, Pascal name, the length byte, the new password in two newpassencrypt blocks. The only accepted
                                  * request is the golden one: ALICE, old "secret", new "Newpass1" under LOGIN_KEY, computed by the independent Python port of ncp_change_login_passwd
                                  * (test_pointprint_ncp_change.py); the proof is the known answer for "secret" (ALICE_PROOF). */
        static const uint8_t golden[36] = {0x00, 0x22, 0x4b, 0x5d, 0x0a, 0xa8, 0xf3, 0x24, 0x85, 0x6b, 0x5d, 0x00, 0x01, 0x05, 0x41, 0x4c, 0x49, 0x43, 0x45, 0x66, 0x6e, 0x98, 0x48, 0xda,
                                           0x86, 0x5d, 0xf3, 0xbf, 0xa3, 0xe0, 0xe6, 0x29, 0xfb, 0x3d, 0xda, 0xbc};
        change_calls++;
        for (size_t i = 3; i + 8 <= bn; i++) assert(memcmp(b + i, "Newpass1", 8) && memcmp(b + i, "NEWPASS1", 8) && memcmp(b + i, "secret", 6) && memcmp(b + i, "SECRET", 6));
        if (bn == sizeof(golden) && !memcmp(b, golden, bn)) { password_changed++; reply_ncp(req, 0, NULL, 0); }
        else if (bn >= 11 && memcmp(b + 3, ALICE_PROOF, 8)) reply_ncp(req, 0xde, NULL, 0);          /* the old password is wrong */
        else reply_ncp(req, 0xff, NULL, 0);                                                           /* anything else is a refusal */
    } else if (sub == 128) {     /* Remove Job From Queue: queue ID BE, job number LE */
        assert(len == 9 && b[3] == 0x00 && b[4] == 0x12 && b[5] == 0x34 && b[6] == 0x56);
        removed_queue = (uint32_t)b[3] << 24 | (uint32_t)b[4] << 16 | (uint32_t)b[5] << 8 | b[6];
        removed_job = b[7] | (uint32_t)b[8] << 8 | (uint32_t)b[9] << 16 | (uint32_t)b[10] << 24;
        if (remove_refused) { reply_ncp(req, 0xd6, NULL, 0); return; }
        if (job_created && removed_job == 7) { job_created = 0; job_started = 0; jobs_removed++; reply_ncp(req, 0, NULL, 0); }
        else reply_ncp(req, 0xd5, NULL, 0);                                                  /* no such job */
    } else if (sub == 61) {      /* Read Property Value: type, pstring object, segment, pstring property */
        unsigned l = b[5]; unsigned seg = b[6 + l]; unsigned pl = b[7 + l]; char prop[32] = {0}; memcpy(prop, b + 8 + l, pl);
        if (strcmp(prop, "NW_TEST_PROP") || seg < 1 || seg > 2) { reply_ncp(req, 0xfb, NULL, 0); return; }
        uint8_t r[130]; memset(r, 0, sizeof(r)); for (unsigned i = 0; i < 128; i++) r[i] = (uint8_t)(seg * 64 + i);
        r[128] = seg == 1; r[129] = 0; reply_ncp(req, 0, r, sizeof(r));
    } else if (sub == 121) {     /* Create Queue Job And File */
        assert(len == 1 + 4 + 280 && b[3] == 0 && b[4] == 0x12 && b[5] == 0x34 && b[6] == 0x56);
        if (queue_full) { reply_ncp(req, 0xd4, NULL, 0); return; }
        const uint8_t *entry = b + 7; for (unsigned i = 0x16; i < 0x1a; i++) assert(entry[i] == 0xff);   /* target server: any */
        uint8_t r[78]; memset(r, 0, sizeof(r)); r[0x26] = 7; r[0x3e] = 0x40;                              /* job 7, file handle 0x40 (little endian) */
        memcpy(r + 0x30, "00000007.Q01", 13); reply_ncp(req, 0, r, sizeof(r));
        job_created = 1; file_len = 0; job_started = 0; create_server = cur_server;
        if (blackout_after_create) blackout = 1;                                                 /* the server vanishes right after creating the job */
    } else if (sub == 127) {     /* Close File And Start Queue Job */
        assert(len == 9 && b[3] == 0x00 && b[4] == 0x12 && b[5] == 0x34 && b[6] == 0x56 && b[7] == 7 && !b[8] && !b[9] && !b[10]);
        assert(job_created); job_started = 1; reply_ncp(req, 0, NULL, 0);
    } else assert(!"unexpected subfunction");
}
static int (*extra_function)(const uint8_t *p, size_t n);
static void ncp_request(const uint8_t *p, size_t n)
{
    if (n >= 7 && n <= sizeof(last_request)) memcpy(last_request, p, n);
    unsigned type = (unsigned)p[0] << 8 | p[1];
    if (type == 0x1111) {
        captured_alloc_len = n; memcpy(captured_alloc, p, n);
        if (blackout) return;
        conn_open = 1; last_valid = 0;
        uint8_t r[8] = {0x33, 0x33, p[2], (uint8_t)CONN, 1, (uint8_t)(CONN >> 8), 0, 0}; push(r, 8); return;
    }
    if (type == 0x5555 && sign_on) {                                            /* the slot release is signed too (ncpfs signs every request) */
        assert(n == 7 + 8); struct pp_ncp_sign t = srv_sign; uint8_t want[8];
        pp_ncp_sign_request(&t, p + 6, 1, 7, want); assert(!memcmp(want, p + 7, 8)); srv_sign = t; signed_requests++; n -= 8;
    }
    if (type == 0x5555) { assert(conn_open); conn_open = 0; uint8_t r[8] = {0x33, 0x33, p[2], p[3], p[4], p[5], 0, 0}; push(r, 8); return; }
    assert(type == 0x2222 && conn_open && n >= 7);
    if (sign_on) {
        assert(n >= 7 + 8);
        n -= 8;                                                                  /* the signature follows the packet */
        const uint8_t *sig = p + n;
        if (last_valid && p[2] == last_seq) assert(!memcmp(sig, last_sig, 8));   /* a retransmission repeats the very same signature */
        else {
            struct pp_ncp_sign t = srv_sign; uint8_t want[8];
            pp_ncp_sign_request(&t, p + 6, n - 6, (uint32_t)n, want);
            if (memcmp(want, sig, 8)) { bad_signature++; return; }               /* a wrong signature is dropped, as a server does */
            srv_sign = t; memcpy(last_sig, sig, 8); signed_requests++;
        }
    } else if (sign_required && login_state) { unsigned_refused++; return; }     /* the server demanded signatures at login: unsigned requests go unanswered */
    assert(p[3] == (uint8_t)CONN && p[5] == (uint8_t)(CONN >> 8) && p[4] == 1);       /* the connection number the server assigned */
    if (!first_request_len) { first_request_len = n; memcpy(first_request, p, n); }
    if (last_valid && p[2] == last_seq) { duplicates++; struct dg d = last_reply; if (!blackout) { if (drop_replies) drop_replies--; else push(d.d, d.n); } return; }   /* a retransmission: answered again, not executed again */
    if (last_valid) assert(p[2] == (uint8_t)(last_seq + 1));
    else assert(p[2] == 1);
    if (p[6] == 25) { assert(n == 7); logouts++; login_state = 0; reply_ncp(p, 0, NULL, 0); }
    else if (p[6] == 23) function23(p, n);
    else if (p[6] == 0x61) {          /* negotiate size and options: size BE (+8 when signing), options */
        neg_calls++;
        if (legacy_only || no_negotiation) { reply_ncp(p, 0xfb, NULL, 0); return; }
        assert(n == 7 + 3); unsigned size = (unsigned)p[7] << 8 | p[8], opt = p[9];
        if (neg_calls <= 4) { neg_options_seen[neg_calls - 1] = opt; neg_sizes_seen[neg_calls - 1] = size; }
        assert(size == (opt & 2 ? 1024u + 8 : 1024u) && (opt & ~2u) == 0);
        unsigned o = sign_required ? 2 : 0, reported = neg_size_reply ? neg_size_reply : 1024;
        if (sign_conflict && (opt & 2)) o = 0;                                    /* the server then refuses its own requirement */
        if (sign_required && (opt & 2)) sign_agreed = 1;
        uint8_t r[6] = {(uint8_t)(reported >> 8), (uint8_t)reported, 0, 0, (uint8_t)o, 0}; reply_ncp(p, 0, r, sizeof(r));
    } else if (p[6] == 0x21) {        /* negotiate buffer size: size BE */
        neg_calls++;
        if (no_negotiation) { reply_ncp(p, 0xfb, NULL, 0); return; }
        assert(n == 7 + 2 && ((unsigned)p[7] << 8 | p[8]) == 1024);
        uint8_t r[2] = {0x04, 0x00}; reply_ncp(p, 0, r, 2);
    }
    else if (p[6] == 73) {
        const uint8_t *b = p + 7; size_t bn = n - 7; assert(bn >= 13 && !b[0]);
        static const uint8_t handle[6] = {0x41, 0x00, 0x40, 0x00, 0x00, 0x00}; assert(!memcmp(b + 1, handle, 6) && job_created && !job_started);
        uint32_t off = (uint32_t)b[7] << 24 | (uint32_t)b[8] << 16 | (uint32_t)b[9] << 8 | b[10]; unsigned count = (unsigned)b[11] << 8 | b[12];
        assert(count == bn - 13 && count <= 512 && off == file_len && file_len + count <= sizeof(file));
        if (write_fail_completion) { reply_ncp(p, write_fail_completion, NULL, 0); return; }
        memcpy(file + file_len, b + 13, count); file_len += count; reply_ncp(p, 0, NULL, 0);
    } else if (extra_function && extra_function(p, n)) {}                         /* a model of another service on the same server (continuation 22: the directory) */
    else assert(!"unexpected function");
}
static void sap_request(const uint8_t *p, size_t n)
{
    sap_queries++;
    unsigned q = (unsigned)p[0] << 8 | p[1], type = (unsigned)p[2] << 8 | p[3];
    uint8_t noise_r[576]; memset(noise_r, 0, sizeof(noise_r));
    put16(noise_r, q == 3 ? 0x0002 : 0x0005); put16(noise_r + 2, 4); push(noise_r, 66);                     /* a response of another kind */
    uint8_t r[576]; memset(r, 0, sizeof(r));
    unsigned entries = 0;
    if (type == 0x0278) {                                  /* c25: the directory server of the tree (NDS advertises the tree name padded with underscores to 32 characters) */
        static const char tree[] = "CIUKI_TREE______________________";
        char want[49] = {0};
        if (q == 0x0e) { assert(n == 60); memcpy(want, p + 4, 48); }
        if (tree_sap_queries_seen < 0xffffu) tree_sap_queries_seen++;
        if (q == 3 || !strcmp(want, tree)) {
            uint8_t *e = r + 2; put16(e, 0x0278); memcpy(e + 2, tree, strlen(tree));
            memcpy(e + 50, servers[0].net, 4); memcpy(e + 54, servers[0].node, 6); put16(e + 60, 0x0451); put16(e + 62, 1); entries = 1;
            put16(r, q == 3 ? 0x0004 : 0x000f); push(r, 66); return;
        }
        return;
    }
    for (unsigned i = 0; i < 2; i++) {
        if (type != 4) continue;
        if (q == 0x0e) {
            assert(n == 60); for (unsigned k = 52; k < 60; k++) assert(p[k] == 0xff);
            char want[49] = {0}; memcpy(want, p + 4, 48); if (strcmp(want, servers[i].name)) continue;      /* the name arrives upper case */
        } else assert(q == 3 && n == 4);
        uint8_t *e = r + 2 + entries * 64; put16(e, 4); memcpy(e + 2, servers[i].name, strlen(servers[i].name));
        memcpy(e + 50, servers[i].net, 4); memcpy(e + 54, servers[i].node, 6); put16(e + 60, 0x0451); put16(e + 62, 1); entries++;
        if (q == 3) break;
    }
    if (!entries) return;
    put16(r, q == 3 ? 0x0004 : 0x000f); push(r, 2 + entries * 64 < 66 ? 66 : 2 + entries * 64);
}
static int t_poll(void *v) { (void)v; return cancel_after_sends && sends >= cancel_after_sends ? -ECANCELED : 0; }
static int t_send(void *v, const struct pp_ipx_addr *to, uint8_t ptype, const void *data, size_t n)
{
    (void)v; sends++;
    if (ptype == PP_IPX_PTYPE_SAP) { assert(to->socket == 0x0452 && to->node[0] == 0xff && !to->network[0]); sap_request(data, n); }
    else {
        assert(ptype == PP_IPX_PTYPE_NCP && to->socket == 0x0451);
        int idx = !memcmp(to->node, servers[0].node, 6) ? 0 : !memcmp(to->node, servers[1].node, 6) ? 1 : -1;
        if (idx < 0) { assert(drop_unknown); conns_to_server[2]++; return 0; }          /* nobody there: the datagram is lost */
        if (idx >= (int)allow_servers) { conns_to_server[2]++; return 0; }              /* a server that is down */
        if (n >= 2 && ((const uint8_t *)data)[0] == 0x11 && ((const uint8_t *)data)[1] == 0x11) { cur_server = (unsigned)idx; conns_to_server[idx]++; }   /* a new connection */
        else assert((unsigned)idx == cur_server);
        ncp_request(data, n);
    }
    return 0;
}
static int t_recv(void *v, struct pp_ipx_addr *from, void *buf, size_t cap, unsigned timeout_ms)
{
    (void)v;
    if (!reply_count) { virtual_ms += timeout_ms; return 0; }
    struct dg *r = &replies[reply_head]; reply_head = (reply_head + 1) % 32; reply_count--;
    assert(r->n <= cap); memcpy(buf, r->d, r->n); memset(from, 0, sizeof(*from)); return (int)r->n;
}
static const struct pp_ipx_ops ops = {NULL, t_poll, t_send, t_recv};
static void world_reset(void)
{
    change_calls = password_changed = 0;
    cur_server = 0; allow_servers = 1; drop_unknown = 0; create_server = 99; memset(conns_to_server, 0, sizeof(conns_to_server));
    reply_head = reply_count = 0; virtual_ms = sends = sap_queries = duplicates = cancel_after_sends = 0; drop_replies = noise = blackout = queue_full = write_fail_completion = 0;
    last_valid = 0; conn_open = job_started = job_created = 0; bindery_lookups = tree_sap_queries_seen = 0; file_len = 0; first_request_len = captured_alloc_len = 0;
    no_encrypted_login = key_requests = login_state = password_expired = jobs_removed = remove_refused = logouts = logins_attempted = 0; removed_queue = removed_job = 0; blackout_after_create = 0;
    sign_required = sign_conflict = legacy_only = no_negotiation = neg_size_reply = neg_calls = sign_agreed = sign_on = signed_requests = unsigned_refused = 0;
    bad_signature = forge_reply = unsigned_replies = 0; memset(neg_options_seen, 0, sizeof(neg_options_seen)); memset(neg_sizes_seen, 0, sizeof(neg_sizes_seen));
}
#ifndef NCPIPX_NO_MAIN
int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    struct pp_sap_server s;
    /* SAP: nearest, by name (case-insensitive), an answer of another kind first, no answer, bounds, cancellation. */
    world_reset();
    assert(!pp_sap_find(&ops, PP_SAP_FILE_SERVER, NULL, 2, 500, &s) && !strcmp(s.name, "NW_SERVER") && !memcmp(s.address.node, servers[0].node, 6) &&
           s.address.socket == 0x0451 && !memcmp(s.address.network, servers[0].net, 4) && sap_queries == 1);
    world_reset();
    assert(!pp_sap_find(&ops, PP_SAP_FILE_SERVER, "other", 1, 500, &s) && !strcmp(s.name, "OTHER") && !memcmp(s.address.network, servers[1].net, 4));
    world_reset();
    assert(pp_sap_find(&ops, PP_SAP_FILE_SERVER, "NOPE", 3, 500, &s) == -ENOENT && sap_queries == 3 && virtual_ms == 3 * 500);
    assert(pp_sap_find(&ops, 7, NULL, 1, 500, &s) == -ENOENT);                                 /* no server of another type answers */
    char longname[64]; memset(longname, 'A', 48); longname[48] = 0;
    assert(pp_sap_find(&ops, PP_SAP_FILE_SERVER, longname, 1, 500, &s) == -ENAMETOOLONG && pp_sap_find(&ops, 4, "a b", 1, 500, &s) == -EINVAL &&
           pp_sap_find(&ops, 4, NULL, 0, 500, &s) == -EINVAL);
    world_reset(); cancel_after_sends = 1; assert(pp_sap_find(&ops, PP_SAP_FILE_SERVER, "NOPE", 5, 500, &s) == -ECANCELED && sap_queries == 1);
    puts("PASS NetWare SAP: nearest and specific (case-insensitive) queries, other answers skipped, no answer, bounds, cancellation");

    /* Connection and bindery. */
    world_reset();
    struct pp_ncpc c; struct pp_ipx_addr addr; memset(&addr, 0, sizeof(addr)); memcpy(addr.node, servers[0].node, 6); memcpy(addr.network, servers[0].net, 4);
    assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0) && c.connection == CONN && c.retries == 20 && c.timeout_ms == 3000);
    static const uint8_t alloc[] = {0x11, 0x11, 0x01, 0xff, 0x01, 0xff, 0x00};
    assert(captured_alloc_len == sizeof(alloc) && !memcmp(captured_alloc, alloc, sizeof(alloc)));      /* ncpfs: 6 header bytes + 1 zero byte, connection 0xFFFF */
    struct pp_ncp_ops bindery = pp_ncpc_bindery_ops(&c); uint8_t body[PP_NCP_BODY], reply[256];
    int n = pp_ncp_get_object_id(body, sizeof(body), PP_NCP_PQUEUE, "PQ_LASER"); assert(n > 0);
    int got = bindery.call(bindery.ctx, body, (size_t)n, reply, sizeof(reply)); struct pp_ncp_object obj;
    assert(got == 54 && !pp_ncp_parse_object_id(reply, (size_t)got, &obj) && obj.id == QUEUE_ID && obj.type == PP_NCP_PQUEUE && !strcmp(obj.name, "PQ_LASER"));
    assert(first_request_len > 7 && first_request[0] == 0x22 && first_request[1] == 0x22 && first_request[2] == 1 && first_request[3] == 0x02 && first_request[4] == 1 &&
           first_request[5] == 0x01 && first_request[6] == 23);                                    /* header: type, sequence 1, connection 0x0102, task, function 23 */
    n = pp_ncp_get_object_id(body, sizeof(body), PP_NCP_PQUEUE, "NOQUEUE"); got = bindery.call(bindery.ctx, body, (size_t)n, reply, sizeof(reply));
    assert(got == -EIO && c.completion == 0xfc);
    uint8_t value[512]; size_t length = 0;
    assert(!pp_ncp_read_value(&bindery, PP_NCP_PQUEUE, "PQ_LASER", "NW_TEST_PROP", value, sizeof(value), &length) && length == 256 && value[0] == 64 && value[128] == 128 + 0 && value[255] == (uint8_t)(128 + 127));
    assert(pp_ncp_read_value(&bindery, PP_NCP_PQUEUE, "PQ_LASER", "ABSENT", value, sizeof(value), &length) == -EIO && c.completion == 0xfb);
    puts("PASS NetWare NCP connection: slot request bytes, assigned connection and sequence in every header, bindery object and property reads over the transport, completion codes");

    /* A print job in pieces. */
    uint8_t data[1300]; for (unsigned i = 0; i < sizeof(data); i++) data[i] = (uint8_t)(i * 7 + 3);
    uint32_t job = 0; unsigned before = (unsigned)sends;
    assert(!pp_ncpc_send_job(&c, QUEUE_ID, "Report", data, sizeof(data), &job) && job == 7 && job_started && file_len == sizeof(data) && !memcmp(file, data, sizeof(data)));
    assert(sends - before == 1 + 3 + 1);                                                          /* create, three writes (512, 512, 276), close */
    assert(last_request[6] == 23);                                                                /* the close was the last call */
    world_reset(); assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0));
    assert(!pp_ncpc_send_job(&c, QUEUE_ID, "", NULL, 0, &job) && job_started && !file_len);       /* an empty job is created and started */
    uint8_t h[6]; struct pp_ncp_job_reply jr; memset(&jr, 0, sizeof(jr)); jr.file_handle_raw[0] = 0xff; jr.file_handle_raw[1] = 0xff; pp_ncp_job_handle(&jr, h);
    assert(h[0] == 0 && h[1] == 0 && h[2] == 0xff && h[3] == 0xff && !h[4] && !h[5]);            /* (sfd + 1) truncated to 16 bits, then sfd */
    uint8_t wb[64]; assert(pp_ncp_write_body(wb, sizeof(wb), h, 0x01020304u, "abc", 3) == 16 && !wb[0] && wb[7] == 1 && wb[8] == 2 && wb[9] == 3 && wb[10] == 4 && !wb[11] && wb[12] == 3 && !memcmp(wb + 13, "abc", 3));
    assert(pp_ncp_write_body(wb, 15, h, 0, "abc", 3) == -ENOSPC && pp_ncp_write_body(wb, sizeof(wb), h, 0, NULL, 1) == -EINVAL);
    puts("PASS NetWare queue job: create, write in 512-byte pieces at sequential offsets, close and start; handle derived as ncpfs does; empty job");

    /* Faults: lost replies are retransmitted with the same sequence and executed once; stray replies are ignored. */
    world_reset(); noise = 1; assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0));
    drop_replies = 2; unsigned dup = (unsigned)duplicates;
    assert(!pp_ncpc_send_job(&c, QUEUE_ID, "Lossy", data, sizeof(data), &job) && job_started && file_len == sizeof(data) && !memcmp(file, data, sizeof(data)));
    assert(duplicates >= dup + 2);                                                                /* each lost reply cost one retransmission */
    puts("PASS NetWare faults: lost replies retransmitted with the same sequence and executed once; positive acks, wrong sequence, wrong connection and short replies ignored");

    /* Errors. */
    n = pp_ncp_get_object_id(body, sizeof(body), PP_NCP_PQUEUE, "PQ_LASER"); assert(n > 0);
    world_reset(); assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0)); queue_full = 1;
    assert(pp_ncpc_send_job(&c, QUEUE_ID, "Full", data, sizeof(data), &job) == -EIO && c.completion == 0xd4 && !job_started && !job_created && job == 0);
    queue_full = 0; write_fail_completion = 0xff;
    assert(pp_ncpc_send_job(&c, QUEUE_ID, "WriteFail", data, sizeof(data), &job) == -EIO && c.completion == 0xff && !job_started && job == 0);   /* never started */
    write_fail_completion = 0;
    blackout = 1; sends = 0; virtual_ms = 0; assert(pp_ncpc_call(&c, 23, body, (size_t)n, reply, sizeof(reply)) == -ETIMEDOUT && sends == 20 && virtual_ms == 20 * 3000);
    blackout = 0; assert(!pp_ncpc_open(&c, &ops, &addr, 3, 100) && c.retries == 3 && c.timeout_ms == 100);
    blackout = 1; sends = 0; virtual_ms = 0; assert(pp_ncpc_call(&c, 23, body, (size_t)n, reply, sizeof(reply)) == -ETIMEDOUT && sends == 3 && virtual_ms == 300);
    blackout = 1; cancel_after_sends = sends + 2; assert(pp_ncpc_call(&c, 23, body, (size_t)n, reply, sizeof(reply)) == -ECANCELED);   /* polled before every send */
    cancel_after_sends = 0; blackout = 0;
    assert(pp_ncpc_call(&c, 23, body, (size_t)n, reply, 4) == -EMSGSIZE);                         /* the reply would not fit */
    pp_ncpc_close(&c); assert(!conn_open);
    assert(pp_ncpc_call(&c, 23, body, (size_t)n, reply, sizeof(reply)) == -EINVAL);               /* a closed connection is not used */
    world_reset(); blackout = 1; assert(pp_ncpc_open(&c, &ops, &addr, 2, 50) == -ETIMEDOUT && virtual_ms == 100 && !c.open);                  /* an unanswered slot request */
    puts("PASS NetWare errors: completion codes surface (-EIO, code kept), a failed job is never started, 20 sends of 3000 ms before ETIMEDOUT, cancellation, reply bounds, closed connection");

    /* Login (continuation 19): key, object ID, keyed login; proofs and names only on the wire; refusals; expired password; logout. */
    world_reset(); assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0));
    int expired = 7;
    assert(pp_ncpc_login(&c, PP_NCP_USER, "ALICE", "wrong", &expired) == -EACCES && expired == 0 && !login_state && c.completion == 0xc5 && key_requests == 1);
    assert(pp_ncpc_login(&c, PP_NCP_USER, "NOBODY", "secret", &expired) == -ENOENT && !login_state && logins_attempted == 1);          /* unknown object */
    assert(!pp_ncpc_login(&c, PP_NCP_USER, "ALICE", "secret", &expired) && expired == 0 && login_state && logins_attempted == 2);
    assert(!pp_ncpc_logout(&c) && !login_state && logouts == 1);
    password_expired = 1; assert(!pp_ncpc_login(&c, PP_NCP_USER, "ALICE", "Secret", &expired) && expired == 1 && login_state);       /* case-insensitive, 0xDF = logged in */
    assert(!pp_ncpc_login(&c, PP_NCP_USER, "ALICE", "secret", NULL));
    password_expired = 0; login_state = 0;
    no_encrypted_login = 1; logins_attempted = 0;
    assert(pp_ncpc_login(&c, PP_NCP_USER, "ALICE", "secret", &expired) == -EOPNOTSUPP && !logins_attempted && !login_state);       /* never retried in plain text */
    no_encrypted_login = 0;
    assert(pp_ncpc_login(&c, PP_NCP_USER, "ALICE", NULL, &expired) == -EINVAL && pp_ncpc_login(&c, PP_NCP_USER, NULL, "x", &expired) == -EINVAL);
    char big[130]; memset(big, 'a', 128); big[128] = 0;
    assert(pp_ncpc_login(&c, PP_NCP_USER, "ALICE", big, &expired) == -ENAMETOOLONG);
    blackout = 1; cancel_after_sends = 0; sends = 0; virtual_ms = 0;
    assert(pp_ncpc_login(&c, PP_NCP_USER, "ALICE", "secret", &expired) == -ETIMEDOUT && sends == 20);                               /* the key request is lost */
    blackout = 0;
    pp_ncpc_close(&c);
    assert(pp_ncpc_login(&c, PP_NCP_USER, "ALICE", "secret", &expired) == -EINVAL && pp_ncpc_logout(&c) == -EINVAL);
    puts("PASS NetWare login: key, object ID and keyed login in order, proofs only, bad password, unknown object, expired password, no plain-text fallback, logout");

    /* Removing a job that was created and not started: explicitly, and after a failed send. */
    world_reset(); assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0));
    uint8_t rb[16];
    assert(pp_ncp_remove_job(rb, sizeof(rb), QUEUE_ID, 7) == 11 && rb[0] == 0 && rb[1] == 9 && rb[2] == 128 && rb[3] == 0 && rb[4] == 0x12 && rb[5] == 0x34 && rb[6] == 0x56 &&
           rb[7] == 7 && !rb[8] && !rb[9] && !rb[10]);
    assert(pp_ncp_remove_job(rb, 10, QUEUE_ID, 7) == -ENOSPC && pp_ncp_remove_job(rb, sizeof(rb), 0, 7) == -EINVAL && pp_ncp_remove_job(rb, sizeof(rb), QUEUE_ID, 0) == -EINVAL &&
           pp_ncp_remove_job(NULL, sizeof(rb), QUEUE_ID, 7) == -EINVAL);
    write_fail_completion = 0xff;
    assert(pp_ncpc_send_job(&c, QUEUE_ID, "WriteFail", data, sizeof(data), &job) == -EIO && c.completion == 0xff && jobs_removed == 1 && !job_created && !job_started && job == 0);
    assert(removed_queue == QUEUE_ID && removed_job == 7 && c.retries == 20);                  /* the budget is restored */
    write_fail_completion = 0; jobs_removed = 0;
    assert(!pp_ncpc_send_job(&c, QUEUE_ID, "Fine", data, sizeof(data), &job) && job_started && !jobs_removed);                       /* a good job is not removed */
    assert(pp_ncpc_remove_job(&c, QUEUE_ID, 8) == -EIO && c.completion == 0xd5);               /* no such job: the code surfaces */
    write_fail_completion = 0xff; remove_refused = 1;
    assert(pp_ncpc_send_job(&c, QUEUE_ID, "NoRemove", data, sizeof(data), &job) == -EIO && c.completion == 0xff && job_created);       /* the refusal does not hide the original failure */
    write_fail_completion = 0; remove_refused = 0;
    /* a server that vanishes after creating the job: the write waits its budget once, the removal only two sends */
    world_reset(); assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0)); blackout_after_create = 1;
    {
        unsigned long s0 = sends;
        assert(pp_ncpc_send_job(&c, QUEUE_ID, "Gone", data, sizeof(data), &job) == -ETIMEDOUT && sends - s0 == 1 + 20 + 2 && c.retries == 20 && job == 0);
    }
    puts("PASS NetWare job removal: subfunction 128 body and errors, a failed send removes its unfinished job with a short retry budget and keeps its own completion code, good jobs stay, refusals do not hide the failure");
    /* Packet signing (continuation 20). */
    {
        int signing = 7;
        /* a server that does not require signatures: one negotiation, no signatures, the buffer agreed */
        world_reset(); assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0));
        assert(!pp_ncpc_negotiate(&c, &signing) && signing == 0 && c.buffer == 1024 && !c.sign_wanted && neg_calls == 1 && neg_options_seen[0] == 0 && neg_sizes_seen[0] == 1024);
        assert(!pp_ncpc_login(&c, PP_NCP_USER, "ALICE", "secret", &expired) && !c.sign_active && !sign_on);
        assert(!pp_ncpc_send_job(&c, QUEUE_ID, "Plain", data, sizeof(data), &job) && job_started && !signed_requests && !bad_signature);
        /* level 1: the server requires them: asked without, then with (size + 8, option 2); they start with the login */
        world_reset(); sign_required = 1; assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0));
        assert(!pp_ncpc_negotiate(&c, &signing) && signing == 1 && c.sign_wanted && !c.sign_active && neg_calls == 2 && neg_options_seen[0] == 0 && neg_options_seen[1] == 2 &&
               neg_sizes_seen[0] == 1024 && neg_sizes_seen[1] == 1032 && c.buffer == 1024);
        assert(pp_ncpc_login(&c, PP_NCP_USER, "ALICE", "wrong", &expired) == -EACCES && !c.sign_active);               /* no signatures after a refused login */
        assert(!pp_ncpc_login(&c, PP_NCP_USER, "ALICE", "secret", &expired) && c.sign_active && sign_on && !signed_requests);
        assert(!pp_ncpc_send_job(&c, QUEUE_ID, "Signed", data, sizeof(data), &job) && job_started && file_len == sizeof(data) && !memcmp(file, data, sizeof(data)));
        assert(signed_requests == 5 && !bad_signature && !unsigned_refused);                      /* create, three writes, close: each carried a valid signature */
        assert(!pp_ncpc_logout(&c) && signed_requests == 6 && !login_state);
        pp_ncpc_close(&c); assert(!conn_open && signed_requests == 7);                            /* the slot release is signed too */
        /* a lost reply is retransmitted with the very same signature and executed once; a forged reply is skipped without costing a retry */
        world_reset(); sign_required = 1; assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0) && !pp_ncpc_negotiate(&c, &signing) && !pp_ncpc_login(&c, PP_NCP_USER, "ALICE", "secret", &expired));
        drop_replies = 2; dup = (unsigned)duplicates;
        assert(!pp_ncpc_send_job(&c, QUEUE_ID, "Lossy", data, sizeof(data), &job) && job_started && file_len == sizeof(data) && !memcmp(file, data, sizeof(data)) && duplicates >= dup + 2);
        world_reset(); sign_required = 1; assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0) && !pp_ncpc_negotiate(&c, &signing) && !pp_ncpc_login(&c, PP_NCP_USER, "ALICE", "secret", &expired));
        forge_reply = 1; dup = (unsigned)duplicates; before = (unsigned)sends;
        assert(!pp_ncpc_send_job(&c, QUEUE_ID, "Forged", data, sizeof(data), &job) && job_started && sends - before == 5 && duplicates == dup);
        forge_reply = 0;
        /* replies without a valid signature never complete a call on a signed connection */
        unsigned_replies = 1; c.retries = 3; c.timeout_ms = 100; sends = 0;
        assert(pp_ncpc_call(&c, 23, body, (size_t)n, reply, sizeof(reply)) == -ETIMEDOUT && sends == 3);
        unsigned_replies = 0; c.retries = 20; c.timeout_ms = 3000;
        assert(pp_ncpc_call(&c, 23, body, (size_t)n, reply, sizeof(reply)) == 54);                 /* the connection still works: that call moved no state of its own */
        /* signatures required, never negotiated: the server leaves the unsigned requests unanswered */
        world_reset(); sign_required = 1; assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0) && !pp_ncpc_login(&c, PP_NCP_USER, "ALICE", "secret", &expired) && !c.sign_active);
        c.retries = 3; c.timeout_ms = 100;
        assert(pp_ncpc_send_job(&c, QUEUE_ID, "Unsigned", data, sizeof(data), &job) == -ETIMEDOUT && unsigned_refused == 3 && !job_created);
        /* an expired password still starts the signatures (ncp_login_encrypted); a refused one does not */
        world_reset(); sign_required = 1; password_expired = 1;
        assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0) && !pp_ncpc_negotiate(&c, &signing) && !pp_ncpc_login(&c, PP_NCP_USER, "ALICE", "secret", &expired) && expired == 1 && c.sign_active);
        assert(!pp_ncpc_logout(&c) && signed_requests == 1);
        /* servers without 0x61, without any negotiation, a level conflict, a buffer under 512 bytes, a smaller buffer, a lost request */
        world_reset(); legacy_only = 1; assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0) && !pp_ncpc_negotiate(&c, &signing) && signing == 0 && c.buffer == 1024 && neg_calls == 2);
        world_reset(); no_negotiation = 1; assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0) && !pp_ncpc_negotiate(&c, &signing) && signing == 0 && !c.buffer && neg_calls == 2);
        world_reset(); sign_required = 1; sign_conflict = 1; assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0) && pp_ncpc_negotiate(&c, &signing) == -EPROTO && signing == 0 && !c.sign_wanted && neg_calls == 2);
        world_reset(); neg_size_reply = 256; assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0) && pp_ncpc_negotiate(&c, &signing) == -EPROTO);
        world_reset(); neg_size_reply = 700; assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0) && !pp_ncpc_negotiate(&c, &signing) && c.buffer == 700);
        world_reset(); assert(!pp_ncpc_open(&c, &ops, &addr, 3, 100)); blackout = 1; assert(pp_ncpc_negotiate(&c, &signing) == -ETIMEDOUT && signing == 0 && !c.sign_wanted);
        blackout = 0; pp_ncpc_close(&c); assert(pp_ncpc_negotiate(&c, &signing) == -EINVAL && pp_ncpc_negotiate(NULL, &signing) == -EINVAL);
        puts("PASS NetWare packet signing: level-1 negotiation, root from the login, every request signed (slot release included) and every reply checked, retransmissions repeat the signature, forged and unsigned replies ignored, unsigned requests refused by the server, legacy and absent negotiation, conflicts and buffer bounds");
    }
    puts("PASS P3 NetWare IPX transport");
    return 0;
}
#endif
