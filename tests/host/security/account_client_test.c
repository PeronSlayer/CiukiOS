/* H12 (sec-user-04): the Control Panel's account client encodes exactly what
 * the production account service decodes (apps/accounts/protocol.c): every
 * management kind round-trips through acct_body_decode, and the client's
 * operation digest equals acct_management_digest, which RESERVE binds.
 * SPDX-License-Identifier: MIT */
#include "accounts.h"
#include "accounts_client.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static int round_trip(uint32_t wire, uint32_t flags, uint32_t uid, const char *name, const char *old, const char *pw,
                      const char *picture, unsigned expected_operation)
{
    uint8_t body[CPA_BODY], digest[32], service_digest[32];
    CHECK(!cpa_management_encode(wire, flags, uid, 77, name, old, pw, picture, 0x1234, body, digest));
    struct acct_request q;
    int e = acct_body_decode(2, wire, body, sizeof(body), 77, &q);
    if (e) { fprintf(stderr, "decode wire=%u flags=%#x: %d\n", wire, flags, e); return 1; }
    CHECK(q.operation == expected_operation && q.uid == uid && q.generation == 77 && q.client_operation_id == 0x1234);
    CHECK(!strcmp(q.name, name) && !strcmp(q.password, pw) && !strcmp(q.picture, picture));
    if (wire == 2) CHECK(!strcmp(q.old_password, old) && q.self_password);
    CHECK(!acct_management_digest(&q, service_digest) && !memcmp(digest, service_digest, 32));
    /* A different generation or secret is a different operation. */
    uint8_t other[CPA_BODY], other_digest[32];
    CHECK(!cpa_management_encode(wire, flags, uid, 78, name, old, pw, picture, 0x1234, other, other_digest));
    CHECK(memcmp(digest, other_digest, 32));
    acct_wipe(&q, sizeof(q));
    return 0;
}

/* fx-uaccounts: a busy service (EAGAIN before admission) answers LIST again
 * after the transport's pause; bounded; never without a pause. */
static unsigned busy_lists, list_calls, pauses;
static int busy_call(void *ctx, uint32_t op, uint64_t generation, const void *body, size_t n, void *reply, size_t cap,
                     size_t *used, int *status)
{
    (void)ctx; (void)generation; (void)body; (void)n;
    if (op != 6 || cap < 16) return -EINVAL;
    list_calls++; *used = 0; *status = 0;
    if (busy_lists) { busy_lists--; *status = -EAGAIN; return 0; }
    uint8_t *r = reply; memset(r, 0, 16 + 144); r[0] = 1; r[4] = 1; r[8] = 9;   /* one record, generation 9 */
    r[16] = 0xe8; r[17] = 0x03; r[20] = 3; r[24] = 3; memcpy(r + 32, "Alice", 6);
    *used = 16 + 144; return 0;
}
static int busy_self(void *ctx, uint32_t *uid, uint32_t groups[8], unsigned *count)
{ (void)ctx; *uid = 1000; groups[0] = 544; groups[1] = 545; *count = 2; return 0; }
static void busy_pause(void *ctx, unsigned ms) { (void)ctx; if (ms) pauses++; }
static int busy_read(const struct cpa_transport *t, unsigned busy, struct cpa_view *v)
{
    struct cpa_request q; memset(&q, 0, sizeof(q)); q.action = CPA_READ;
    memset(v, 0, sizeof(*v)); busy_lists = busy; list_calls = pauses = 0;
    return cpa_execute(t, &q, v);
}

int main(void)
{
    {
        struct cpa_transport t = { NULL, busy_call, busy_self, busy_pause }; struct cpa_view v;
        CHECK(!busy_read(&t, 3, &v) && list_calls == 4 && pauses == 3 && v.valid && v.count == 1 && v.generation == 9 &&
              v.records[0].uid == 1000 && !strcmp(v.records[0].name, "Alice") && v.self_admin);
        CHECK(busy_read(&t, 100, &v) == -EAGAIN && list_calls == 8 && pauses == 7 && !v.valid);
        t.pause = NULL;
        CHECK(busy_read(&t, 1, &v) == -EAGAIN && list_calls == 1 && !pauses);
    }
    if (round_trip(2, 0, 1000, "", "oldpassword", "newpassword", "", ACCT_PASSWORD)) return 1;          /* own password */
    if (round_trip(3, 1, 0, "Bob", "", "bobpass12", "", ACCT_CREATE)) return 1;                       /* Standard */
    if (round_trip(3, 3, 0, "Admin2", "", "adminpass1", "", ACCT_CREATE)) return 1;                   /* administrator */
    if (round_trip(4, 1024, 1001, "Robert", "", "", "", ACCT_UPDATE)) return 1;                        /* rename */
    if (round_trip(4, 512 | 2, 1001, "", "", "", "", ACCT_UPDATE)) return 1;                           /* type */
    if (round_trip(4, 256 | 1, 501, "", "", "", "", ACCT_UPDATE)) return 1;                            /* enable */
    if (round_trip(4, 2048, 501, "", "", "guestpass1", "", ACCT_UPDATE)) return 1;                    /* reset */
    if (round_trip(4, 4096, 1000, "", "", "", "tiles/dog.xrgb", ACCT_UPDATE)) return 1;               /* picture */
    if (round_trip(5, 0, 1001, "", "", "", "", ACCT_DELETE)) return 1;                                 /* delete */
    /* fx-accounts2: simple, blank and 127-byte passwords, Windows-like names. */
    char longest[CPA_SECRET]; memset(longest, 0, sizeof(longest)); memset(longest, 'p', CPA_PASSWORD_MAX);
    if (round_trip(3, 1, 0, "Mario Rossi", "", "1", "", ACCT_CREATE)) return 1;
    if (round_trip(3, 1, 0, "Nicol\xc3\xb2", "", "ciao", "", ACCT_CREATE)) return 1;
    if (round_trip(3, 3, 0, "Ospite di casa", "", "", "", ACCT_CREATE)) return 1;                    /* no password */
    if (round_trip(3, 1, 0, "Lungo", "", longest, "", ACCT_CREATE)) return 1;
    char unicode_secret[CPA_SECRET]={0};
    for(unsigned i=0;i<127;i++) memcpy(unicode_secret+4*i,"🐕",4);
    if(round_trip(3,1,0,"Unicode","",unicode_secret,"",ACCT_CREATE)) return 1;
    if (round_trip(2, 0, 1000, "", "vecchia", "", "", ACCT_PASSWORD)) return 1;                       /* remove own */
    if (round_trip(2, 0, 1000, "", longest, "perch\xc3\xa9", "", ACCT_PASSWORD)) return 1;
    if (round_trip(4, 2048, 501, "", "", "", "", ACCT_UPDATE)) return 1;           /* administrator removes another password */
    uint8_t body[CPA_BODY], digest[32];
    char long_name[40]; memset(long_name, 'a', sizeof(long_name) - 1); long_name[39] = 0;
    CHECK(cpa_management_encode(3, 1, 0, 1, long_name, "", "password1", "", 1, body, digest) == -EINVAL);
    char too_long[CPA_SECRET + 1]; memset(too_long, 'x', CPA_SECRET); too_long[CPA_SECRET] = 0;
    CHECK(cpa_management_encode(3, 1, 0, 1, "Bob", "", too_long, "", 1, body, digest) == -EINVAL);
    /* A version-1 body (312 bytes, 64-byte secrets) of the same change binds
     * the same receipt digest (LOOKUP/PROFILE clients keep version 1). */
    {
        struct acct_request q2, q1; uint8_t v1[ACCT_MANAGEMENT_V1_BYTES], d1[32], d2[32];
        CHECK(!cpa_management_encode(3, 1, 0, 5, "Bob", "", "ciao", "", 9, body, digest));
        memset(v1, 0, sizeof(v1)); memcpy(v1, body, 48); v1[0] = 1; memcpy(v1 + 48, "Bob", 3); memcpy(v1 + 144, "ciao", 4);
        v1[304] = 9;
        CHECK(!acct_body_decode(2, 3, body, CPA_BODY, 5, &q2) && !acct_body_decode(2, 3, v1, sizeof(v1), 5, &q1));
        CHECK(!acct_management_digest(&q1, d1) && !acct_management_digest(&q2, d2) && !memcmp(d1, d2, 32) && !memcmp(d2, digest, 32));
        uint8_t v2[ACCT_MANAGEMENT_V2_BYTES]={0};
        memcpy(v2,body,80); v2[0]=2;
        memcpy(v2+80,body+80,128); memcpy(v2+208,body+80+CPA_SECRET,128);
        memcpy(v2+336,body+80+2*CPA_SECRET,96); memcpy(v2+432,body+CPA_BODY-8,8);
        CHECK(!acct_body_decode(2,3,v2,sizeof(v2),5,&q1));
        CHECK(!acct_management_digest(&q1,d1) && !memcmp(d1,digest,32));
        v1[0] = 2; CHECK(acct_body_decode(2, 3, v1, sizeof(v1), 5, &q1) == -EINVAL);   /* version and size agree */
        body[0] = 1; CHECK(acct_body_decode(2, 3, body, CPA_BODY, 5, &q1) == -EINVAL);
        acct_wipe(&q1, sizeof(q1)); acct_wipe(&q2, sizeof(q2));
    }
    /* The page's name check before any request (Windows/MS-SAMR rules). */
    {
        struct cpa_view nv; memset(&nv, 0, sizeof(nv)); nv.valid = 1; nv.count = 2;
        nv.records[0].uid = 1000; snprintf(nv.records[0].name, CPA_NAME, "Nicol\xc3\xb2");
        nv.records[1].uid = 1001; snprintf(nv.records[1].name, CPA_NAME, "Mario Rossi");
        CHECK(!cpa_name_check(&nv, "Giulia Bianchi", 0) && !cpa_name_check(&nv, "Zo\xc3\xab", 0) && !cpa_name_check(&nv, "a.b", 0));
        CHECK(cpa_name_check(&nv, "NICOL\xc3\x92", 0) == -EEXIST && cpa_name_check(&nv, "mario rossi", 0) == -EEXIST);
        CHECK(!cpa_name_check(&nv, "mario rossi", 1001));                                  /* rename: its own name */
        CHECK(cpa_name_check(&nv, "guest", 0) == -EEXIST && cpa_name_check(&nv, "CIUKIUSER", 0) == -EEXIST);
        CHECK(cpa_name_check(&nv, "123456789012345678901", 0) == -ENAMETOOLONG && !cpa_name_check(&nv, "12345678901234567890", 0));
        CHECK(cpa_name_check(&nv, "a/b", 0) == -EILSEQ && cpa_name_check(&nv, "fine.", 0) == -EILSEQ &&
              cpa_name_check(&nv, " x", 0) == -EILSEQ && cpa_name_check(&nv, "a\tb", 0) == -EILSEQ && cpa_name_check(&nv, "", 0) == -EINVAL);
        char padded[CPA_NAME] = "  Anna  "; cpa_name_trim(padded); CHECK(!strcmp(padded, "Anna") && !padded[5] && !padded[31]);
    }
    /* Helpers: built-ins keep their name/type; nobody removes his own account. */
    struct cpa_view v; memset(&v, 0, sizeof(v)); v.valid = 1; v.self_uid = 1000; v.self_admin = 1; v.count = 3;
    v.records[0].uid = 500; v.records[1].uid = 501; v.records[2].uid = 1000;
    CHECK(cpa_allowed(&v, CPA_CREATE, NULL) && !cpa_allowed(&v, CPA_RENAME, &v.records[0]) && !cpa_allowed(&v, CPA_TYPE, &v.records[1]) &&
          !cpa_allowed(&v, CPA_DELETE, &v.records[2]) && !cpa_allowed(&v, CPA_ENABLE, &v.records[2]) &&
          cpa_allowed(&v, CPA_ENABLE, &v.records[1]) && cpa_allowed(&v, CPA_PASSWORD, &v.records[1]));
    v.self_admin = 0; v.self_uid = 501;
    CHECK(!cpa_allowed(&v, CPA_CREATE, NULL) && cpa_allowed(&v, CPA_PASSWORD, &v.records[1]) &&
          !cpa_allowed(&v, CPA_PASSWORD, &v.records[2]) && !cpa_allowed(&v, CPA_ENABLE, &v.records[1]));
    char secret[8] = "secret"; cpa_wipe(secret, sizeof(secret)); CHECK(!secret[0] && !secret[5]);
    printf("H12 account client codec: 9 management kinds decoded by the service, fx-accounts2 simple/blank/127-byte passwords and "
           "Windows-like names (version 2), version-1 digest equality, name check reasons, equal operation digests, bounds, "
           "role helpers, busy LIST asked again after a pause (bounded) PASS checks=%u\n", checks);
    return 0;
}
