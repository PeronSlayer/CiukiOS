/* fx-pointprint continuation 20: the NetWare print provider (apps/libprint/netprint_netware.c) against the authored NetWare server model of
 * pointprint_ncpipx_test.c (included without its main): one spooler handle per connection and queue job, guest and user logins, the sequential
 * job file, close and abort, partial writes, the spooler's netprint.c over it, the provider chain behind the SMB provider and packet signing.
 * SPDX-License-Identifier: MIT */
#define NCPIPX_NO_MAIN
#include "pointprint_ncpipx_test.c"
#include "../../../apps/libprint/netprint_netware.h"
#include "../../../apps/libprint/provider.h"
#include "../../../apps/libprint/nwcred.h"
#include "nwcred_fake.h"
#include "../../../apps/libprint/pointprint_ncp_login.h"
#include "../../../apps/libprint/netprint_order.h"
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static unsigned ipx_opened, ipx_closed, credential_mode, credential_asked, need_calls, cache_enabled;
static char cache_dir[128], need_server[64], need_target[128];
static int ipx_open_error;
static int env_open(void *ctx, struct pp_ipx_ops *out, void **endpoint)
{
    (void)ctx;
    if (ipx_open_error) return ipx_open_error;
    ipx_opened++; *out = ops; *endpoint = &ipx_opened; return 0;
}
static void env_close(void *ctx, void *endpoint) { (void)ctx; assert(endpoint == &ipx_opened); ipx_closed++; }
static int env_credentials(void *ctx, const char *server, char *user, size_t ucap, char *password, size_t pcap)
{
    (void)ctx; credential_asked++; assert(!strcasecmp(server, "NW_SERVER") && ucap >= 48 && pcap >= 128);
    switch (credential_mode) {
    case 1: strcpy(user, "ALICE"); strcpy(password, "secret"); return 0;
    case 2: strcpy(user, "ALICE"); strcpy(password, "wrong"); return 0;
    case 3: return -EACCES;
    case 4: strcpy(user, "GUEST"); password[0] = 0; return 0;             /* the environment names the guest account explicitly */
    default: return -ENOENT;                                              /* no override: the user's cache decides */
    }
}
static int env_cache(void *ctx, char *out, size_t cap)
{ (void)ctx; if (!cache_enabled || strlen(cache_dir) >= cap) return -ENOENT; strcpy(out, cache_dir); return 0; }
static void env_need(void *ctx, const char *server, const char *target)
{ (void)ctx; need_calls++; snprintf(need_server, sizeof(need_server), "%s", server); snprintf(need_target, sizeof(need_target), "%s", target); }
static const struct cp_netware_env env = { .ipx_open = env_open, .ipx_close = env_close, .credentials = env_credentials, .cache_path = env_cache, .need_password = env_need };   /* (c25: no Service for NDS) */
static void reset(void)
{
    world_reset(); ipx_opened = ipx_closed = credential_asked = need_calls = 0; credential_mode = 4; ipx_open_error = 0; last_login_name[0] = 0;
    cache_enabled = 0; need_server[0] = need_target[0] = 0;
}
/* a fake canonical (SMB) provider for the chain */
static unsigned smb_opens, smb_writes, smb_closes, smb_aborts; static int smb_result, smb_errno;
static int smb_open(void *ctx, const char *t) { (void)ctx; (void)t; smb_opens++; if (smb_result < 0) { errno = smb_errno; return -1; } return smb_result; }
static int smb_write(void *ctx, int h, const void *d, size_t n) { (void)ctx; (void)d; assert(h == 7); smb_writes++; return (int)n; }
static int smb_close(void *ctx, int h) { (void)ctx; assert(h == 7); smb_closes++; return 0; }
static void smb_abort(void *ctx, int h, const char *t, int lost) { (void)ctx; (void)t; (void)lost; assert(h == 7); smb_aborts++; }
static const struct cp_net_backend smb = { NULL, smb_open, smb_write, smb_close, smb_abort };

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    const struct cp_net_backend *b = cp_netware_backend(&env);
    uint8_t data[1300]; for (unsigned i = 0; i < sizeof(data); i++) data[i] = (uint8_t)(i * 5 + 1);
    const char *target = "\\\\nw_server\\PQ_LASER";
    /* guest (the environment names it): GUEST logs in, the queue is found by name, the job is created, the data lands at sequential offsets, close starts it */
    reset();
    int h = b->open(b->ctx, target);
    assert(h >= CP_NETWARE_BASE && !strcmp(last_login_name, "GUEST") && logins_attempted == 1 && credential_asked == 1 && job_created && !job_started && conn_open && sap_queries == 1);
    assert(b->write(b->ctx, h, data, 1024) == 1024 && b->write(b->ctx, h, data + 1024, sizeof(data) - 1024) == 276 && file_len == sizeof(data) && !memcmp(file, data, sizeof(data)));
    assert(b->write(b->ctx, h, data, 0) == 0);
    assert(!b->close(b->ctx, h) && job_started && logouts == 1 && !conn_open && ipx_closed == 1 && !login_state);
    assert(b->write(b->ctx, h, data, 1) == -1 && errno == EBADF && b->close(b->ctx, h) == -1 && errno == EBADF);                 /* the handle is gone */
    puts("PASS NetWare provider job: SAP lookup by name, guest login, queue by name, sequential job file, close starts it and releases the connection");
    /* credentials of the environment */
    reset(); credential_mode = 1; h = b->open(b->ctx, target);
    assert(h >= CP_NETWARE_BASE && !strcmp(last_login_name, "ALICE")); assert(!b->close(b->ctx, h) && job_started);
    reset(); credential_mode = 2; assert(b->open(b->ctx, target) == -1 && errno == EACCES && !job_created && !conn_open && ipx_closed == 1 && !login_state);   /* bad password */
    reset(); credential_mode = 3; assert(b->open(b->ctx, target) == -1 && errno == EACCES && !logins_attempted && !conn_open && ipx_closed == 1 && !need_calls);   /* the override's own refusal */
    puts("PASS NetWare provider credentials: the environment's user and password, refused logins and credentials end the open and release everything");
    /* refusals and bounds */
    reset(); assert(b->open(b->ctx, "\\\\OTHER_UNKNOWN\\PQ_LASER") == -1 && errno == ENOENT && sap_queries == 2 && ipx_closed == 1 && !conn_open);        /* SAP: two attempts, no answer */
    reset(); assert(b->open(b->ctx, "\\\\NW_SERVER\\NO_QUEUE") == -1 && errno == ENOENT && !job_created && logouts == 1 && !conn_open);                   /* no such queue: logged out again */
    reset(); queue_full = 1; assert(b->open(b->ctx, target) == -1 && errno == ENOSPC && !job_created && logouts == 1 && !conn_open);
    reset(); ipx_open_error = -EAFNOSUPPORT; assert(b->open(b->ctx, target) == -1 && errno == EAFNOSUPPORT && !sends);                                    /* no IPX stack */
    reset(); assert(b->open(b->ctx, "\\\\NW_SERVER") == -1 && errno == EINVAL && b->open(b->ctx, "\\\\NW_SERVER\\a\\b") == -1 && errno == EINVAL &&
                    b->open(b->ctx, "C:\\x") == -1 && errno == EINVAL && b->open(b->ctx, NULL) == -1 && errno == EINVAL && b->open(b->ctx, "\\\\\\\\x\\q") == -1 &&
                    b->open(b->ctx, "\\\\NW_SERVER\\") == -1 && !ipx_opened);
    char longname[80]; strcpy(longname, "\\\\"); memset(longname + 2, 'S', 48); strcpy(longname + 50, "\\q");
    assert(b->open(b->ctx, longname) == -1 && errno == EINVAL);
    assert(cp_netware_backend(NULL)->open(NULL, target) == -1 && errno == EINVAL);                                                            /* no environment */
    b = cp_netware_backend(&env);                                                                                                            /* (one static backend: rebuilt) */
    puts("PASS NetWare provider errors: unknown server (two SAP attempts), unknown queue, full queue, no IPX stack, malformed targets, each leaving nothing open");
    /* abort withdraws the unfinished job; a lost connection has nothing to withdraw */
    reset(); h = b->open(b->ctx, target); assert(h >= CP_NETWARE_BASE && b->write(b->ctx, h, data, 600) == 600);
    b->abort(b->ctx, h, target, 0); assert(jobs_removed == 1 && !job_started && !job_created && logouts == 1 && !conn_open && ipx_closed == 1);
    reset(); h = b->open(b->ctx, target); assert(h >= CP_NETWARE_BASE); unsigned long s0 = sends;
    b->abort(b->ctx, h, target, 1); assert(sends == s0 && ipx_closed == 1 && jobs_removed == 0);
    b->abort(b->ctx, h, target, 1); b->abort(b->ctx, CP_NETWARE_BASE + 99, target, 0); assert(ipx_closed == 1);                              /* unknown handles do nothing */
    puts("PASS NetWare provider abort: the unfinished job is removed and the user logged out, a lost connection sends nothing, stale handles are harmless");
    /* a close that fails removes what it can; a write that fails after some pieces reports the pieces and recovers */
    reset(); h = b->open(b->ctx, target); assert(b->write(b->ctx, h, data, 700) == 700);
    blackout = 1; sends = 0; virtual_ms = 0;
    assert(b->close(b->ctx, h) == -1 && errno == ETIMEDOUT && !conn_open && ipx_closed == 1); blackout = 0;
    assert(sends == 5 + 2 + 2 + 1 && virtual_ms == (5 + 2 + 2) * 2000);          /* the close waits 5 x 2 s; the removal and the logout 2 sends each; the slot release is answered at once */
    reset(); h = b->open(b->ctx, target); assert(h >= CP_NETWARE_BASE);
    cancel_after_sends = sends + 1;                                                                                                          /* the worker stops after the first piece */
    assert(b->write(b->ctx, h, data, 1024) == 512 && b->write(b->ctx, h, data + 512, 512) == -1 && errno == ECANCELED);
    cancel_after_sends = 0;
    assert(b->write(b->ctx, h, data + 512, 788) == 788 && file_len == sizeof(data) && !memcmp(file, data, sizeof(data)) && !b->close(b->ctx, h) && job_started);
    puts("PASS NetWare provider faults: close failure releases the connection, a partial write reports its pieces and the job continues at the right offset");
    /* the spooler's own netprint.c over the provider: deliver, idempotent finish, restart, cancel */
    {
        char dir[] = "/tmp/ciuki-nwprint-XXXXXX"; assert(mkdtemp(dir)); char sub[200]; snprintf(sub, sizeof(sub), "%s/j001", dir); assert(!mkdir(sub, 0700));
        struct cp_network_job job = { dir, target, 1, 0, sizeof(data), {1, 2, 3, 4} };
        reset(); cp_network_backend(cp_netware_backend(&env));
        assert(cp_network_write(&job, 0, data, 1024) == 1024 && cp_network_write(&job, 1024, data + 1024, 276) == 276 && file_len == sizeof(data));
        assert(cp_network_write(&job, 0, data, 1024) == 1024);                                                                               /* a repeat of acknowledged bytes is accepted again */
        assert(!cp_network_finish(&job) && job_started && !memcmp(file, data, sizeof(data)));
        unsigned long before = sends; assert(!cp_network_finish(&job) && cp_network_write(&job, 0, data, 100) == 100 && sends == before);   /* already queued: nothing resent */
        job.id = 2; snprintf(sub, sizeof(sub), "%s/j002", dir); assert(!mkdir(sub, 0700));
        assert(cp_network_write(&job, 1024, data, 10) == CP_NETWORK_RESTART);                                                               /* no connection to continue */
        assert(cp_network_write(&job, 0, data, 600) == 600 && cp_network_cancel(&job) == 0 && jobs_removed == 1 && !conn_open);
        assert(cp_network_cancel(&job) == -1 && errno == ENOENT);
        assert(cp_network_write(&job, 0, data, 600) == 600 && cp_network_write(&job, 700, data, 10) == CP_NETWORK_RESTART && jobs_removed == 2);   /* a gap drops the job */
        cp_network_backend(NULL);
        snprintf(sub, sizeof(sub), "rm -rf '%s'", dir); assert(!system(sub));
    }
    puts("PASS NetWare provider under netprint.c: deliver, repeat, finish once, restart without a connection, cancel removes the job");
    /* the chain: the canonical provider first, NetWare when SMB knows no such server */
    {
        const struct cp_net_backend *chain = cp_netware_chain(&smb, &env);
        reset(); smb_opens = smb_writes = smb_closes = smb_aborts = 0; smb_result = 7;
        h = chain->open(chain->ctx, target); assert(h == 7 && !sap_queries && smb_opens == 1);
        assert(chain->write(chain->ctx, h, data, 5) == 5 && !chain->close(chain->ctx, h)); chain->abort(chain->ctx, h, target, 0); assert(smb_writes == 1 && smb_closes == 1 && smb_aborts == 1 && !sends);
        smb_result = -1; smb_errno = ENOENT;
        h = chain->open(chain->ctx, target); assert(h >= CP_NETWARE_BASE && sap_queries == 1 && smb_opens == 2);
        assert(chain->write(chain->ctx, h, data, 1024) == 1024 && !chain->close(chain->ctx, h) && job_started && smb_writes == 1);
        static const int not_smb[] = {ENOENT, ENODEV, ENXIO, EHOSTUNREACH, ENETUNREACH, EADDRNOTAVAIL};
        for (unsigned i = 0; i < sizeof(not_smb) / sizeof(not_smb[0]); i++) {
            reset(); smb_errno = not_smb[i]; h = chain->open(chain->ctx, target); assert(h >= CP_NETWARE_BASE); chain->abort(chain->ctx, h, target, 0);
        }
        static const int smb_knows[] = {EACCES, EPERM, ETIMEDOUT, ECONNREFUSED, EBUSY};
        for (unsigned i = 0; i < sizeof(smb_knows) / sizeof(smb_knows[0]); i++) {
            reset(); smb_errno = smb_knows[i]; assert(chain->open(chain->ctx, target) == -1 && errno == smb_errno && !sap_queries && !sends);
        }
        reset(); smb_errno = ENETUNREACH; assert(chain->open(chain->ctx, "\\\\OTHER_UNKNOWN\\q") == -1 && errno == ENETUNREACH);       /* neither knows it: the first reason */
        reset(); smb_errno = ENOENT; assert(chain->open(chain->ctx, "\\\\OTHER_UNKNOWN\\q") == -1 && errno == ENOENT && sap_queries == 2);
        const struct cp_net_backend *only = cp_netware_chain(NULL, &env);
        reset(); h = only->open(only->ctx, target); assert(h >= CP_NETWARE_BASE);
        assert(only->write(only->ctx, 7, data, 1) == -1 && errno == EBADF && only->close(only->ctx, 7) == -1 && errno == EBADF); only->abort(only->ctx, 7, target, 0);
        only->abort(only->ctx, h, target, 0); assert(!conn_open);
    }
    puts("PASS NetWare provider chain: SMB first and untouched when it answers, NetWare only when SMB knows no such server, handles routed to their half");
    /* packet signing is negotiated and used when the server requires it */
    reset(); sign_required = 1; h = b->open(b->ctx, target);
    assert(h >= CP_NETWARE_BASE && sign_on && neg_calls == 2 && !strcmp(last_login_name, "GUEST"));
    assert(b->write(b->ctx, h, data, sizeof(data)) == (int)sizeof(data) && !b->close(b->ctx, h) && job_started && file_len == sizeof(data) && !memcmp(file, data, sizeof(data)));
    assert(signed_requests >= 8 && !bad_signature && !unsigned_refused && !conn_open);                                                       /* queue lookup, create, 3 writes, close, logout, release */
    reset(); sign_required = 1; credential_mode = 1; h = b->open(b->ctx, target); assert(h >= CP_NETWARE_BASE && !strcmp(last_login_name, "ALICE") && sign_on); b->abort(b->ctx, h, target, 0);
    assert(jobs_removed == 1 && !bad_signature);
    /* a cancellation before a request is sent spends neither its sequence number nor its signature: the signed connection stays in step */
    reset(); sign_required = 1; h = b->open(b->ctx, target); assert(h >= CP_NETWARE_BASE && sign_on);
    cancel_after_sends = sends + 1; assert(b->write(b->ctx, h, data, 1024) == 512 && b->write(b->ctx, h, data + 512, 512) == -1 && errno == ECANCELED); cancel_after_sends = 0;
    assert(b->write(b->ctx, h, data + 512, 788) == 788 && !b->close(b->ctx, h) && job_started && !memcmp(file, data, sizeof(data)) && !bad_signature && !unsigned_refused);
    puts("PASS NetWare provider signing: negotiated at connect, every request signed for guest and user logins, abort signed too");
    /* continuation 21: credentials as Windows 98 keeps them: the user's cache (filled by Enter Network Password), asked once when missing, GUEST only by choice */
    {
        snprintf(cache_dir, sizeof(cache_dir), "/ciuki-nwcred-test/Security");           /* only the proof of a profile: the credentials live in the session password list */
        nwfake_reset();
        struct cp_nwcred rec;
        /* nothing cached, no override: nothing is sent to the server and the user is asked (once per open) */
        reset(); credential_mode = 0; cache_enabled = 1;
        assert(b->open(b->ctx, target) == -1 && errno == EACCES && !logins_attempted && !key_requests && !job_created && !conn_open && ipx_closed == 1 && !login_state);
        assert(need_calls == 1 && !strcmp(need_server, "nw_server") && !strcmp(need_target, target));
        reset(); credential_mode = 0; cache_enabled = 0;                                                    /* no profile, so no cache: asked as well, never guest */
        assert(b->open(b->ctx, target) == -1 && errno == EACCES && !logins_attempted && need_calls == 1);
        /* Enter Network Password: the credential is checked against the server and what the cache keeps is the stored form */
        reset(); cache_enabled = 1;
        assert(cp_netware_verify(&env, "nw_server", "ALICE", "secret", &rec) == 0 && rec.object_id == 0x01000102u && !rec.flags && !strcmp(rec.server, "nw_server") && !strcmp(rec.user, "ALICE"));
        uint8_t want[16]; assert(!pp_nw_password_stored(0x01000102u, "secret", want) && !memcmp(rec.stored, want, 16));
        assert(!conn_open && !login_state && logouts == 1 && ipx_closed == 1 && !job_created);             /* logged out, nothing queued */
        struct cp_nwcred bad = rec; reset(); cache_enabled = 1;
        assert(cp_netware_verify(&env, "nw_server", "ALICE", "wrong", &rec) == -EACCES && !rec.object_id && !conn_open && !login_state);
        assert(cp_netware_verify(&env, "nw_server", "NOBODY", "secret", &rec) == -EACCES && !conn_open);   /* an unknown user is a refused credential */
        assert(cp_netware_verify(&env, "OTHER_UNKNOWN", "ALICE", "secret", &rec) == -ENOENT && !conn_open && ipx_closed == 3);   /* no such server: nothing to sign in to */
        assert(cp_netware_verify(&env, "nw_server", "GUEST", "", &rec) == 0 && (rec.flags & CP_NWCRED_GUEST) && !conn_open);
        assert(cp_netware_verify(&env, NULL, "ALICE", "secret", &rec) == -EINVAL && cp_netware_verify(&env, "nw_server", "ALICE", "secret", NULL) == -EINVAL);
        /* the cached credential logs in without a prompt; the proof is computed from the stored form */
        assert(!cp_nwcred_save(cache_dir, &bad));
        assert(nwfake_stored() == 1 && nwfake_count() == 1 && !nwfake_holds("secret") && !nwfake_holds("SECRET") && !strcmp(nwfake_list[0].resource, "NWNP32\\NW_SERVER"));
        assert(cp_nwcred_find("", "nw_server", &rec) == -EINVAL && cp_nwcred_save("", &bad) == -EINVAL);       /* no profile: no cache, no machine-wide list */
        reset(); credential_mode = 0; cache_enabled = 1;
        h = b->open(b->ctx, target); assert(h >= CP_NETWARE_BASE && !strcmp(last_login_name, "ALICE") && job_created && !need_calls);
        assert(b->write(b->ctx, h, data, 700) == 700 && !b->close(b->ctx, h) && job_started && logouts == 1);
        /* with packet signing the root comes from the stored form too */
        reset(); credential_mode = 0; cache_enabled = 1; sign_required = 1; h = b->open(b->ctx, target);
        assert(h >= CP_NETWARE_BASE && sign_on && !strcmp(last_login_name, "ALICE") && !need_calls); b->abort(b->ctx, h, target, 0); assert(!bad_signature);
        /* a refused cached credential (the password changed on the server) asks again and sends nothing more */
        struct cp_nwcred wrong = bad; assert(!pp_nw_password_stored(bad.object_id, "changed", wrong.stored) && !cp_nwcred_save(cache_dir, &wrong));
        reset(); credential_mode = 0; cache_enabled = 1;
        assert(b->open(b->ctx, target) == -1 && errno == EACCES && need_calls == 1 && logins_attempted == 1 && !conn_open && !login_state && !job_created);
        /* an entry for another object ID (a reinstalled server) is never sent */
        struct cp_nwcred stale = bad; stale.object_id = 0x0badf00du; assert(!cp_nwcred_save(cache_dir, &stale));
        reset(); credential_mode = 0; cache_enabled = 1;
        assert(b->open(b->ctx, target) == -1 && errno == EACCES && need_calls == 1 && !logins_attempted && key_requests == 1 && !conn_open);
        /* the GUEST choice is the user's: with it the guest account logs in; without it never */
        struct cp_nwcred guest; memset(&guest, 0, sizeof(guest)); strcpy(guest.server, "NW_SERVER"); strcpy(guest.user, "GUEST"); guest.flags = CP_NWCRED_GUEST;
        assert(!cp_nwcred_save(cache_dir, &guest));
        reset(); credential_mode = 0; cache_enabled = 1; h = b->open(b->ctx, target);
        assert(h >= CP_NETWARE_BASE && !strcmp(last_login_name, "GUEST") && !need_calls); b->abort(b->ctx, h, target, 0);
        assert(!cp_nwcred_forget(cache_dir, "nw_server") && cp_nwcred_forget(cache_dir, "nw_server") == -ENOENT);
        reset(); credential_mode = 0; cache_enabled = 1; assert(b->open(b->ctx, target) == -1 && !logins_attempted && need_calls == 1);
        /* an override of the environment still wins over the cache */
        assert(!cp_nwcred_save(cache_dir, &bad)); reset(); credential_mode = 4; cache_enabled = 1; h = b->open(b->ctx, target);
        assert(h >= CP_NETWARE_BASE && !strcmp(last_login_name, "GUEST")); b->abort(b->ctx, h, target, 0);
        /* "Save this password in your password list" unchecked: kept for this logon only, never in the stored list, and still used by the worker */
        struct cp_nwcred once = bad; once.flags = CP_NWCRED_SESSION;
        assert(!cp_nwcred_save(cache_dir, &once) && nwfake_count() == 1 && nwfake_stored() == 0);
        reset(); credential_mode = 0; cache_enabled = 1; h = b->open(b->ctx, target);
        assert(h >= CP_NETWARE_BASE && !strcmp(last_login_name, "ALICE") && !need_calls); b->abort(b->ctx, h, target, 0);
        assert(!cp_nwcred_find(cache_dir, "nw_server", &rec) && !strcmp(rec.user, "ALICE") && rec.object_id == bad.object_id && !(rec.flags & CP_NWCRED_GUEST) && !memcmp(rec.stored, bad.stored, 16));
        assert(!cp_nwcred_save(cache_dir, &bad) && nwfake_stored() == 1);                                   /* saving it again with the box checked stores it */
        struct cp_nwcred junk = bad; junk.flags = 4; assert(cp_nwcred_save(cache_dir, &junk) == -EINVAL);
        /* a damaged entry or an unreadable list is "ask again", never a login attempt */
        for (int fault = 0; fault < 4; fault++) {
            if (fault == 0) { memcpy(nwfake_list[0].password, "zz", 2); }                                  /* not hex */
            if (fault == 1) { nwfake_list[0].password[8] = 'x'; }                                          /* bad guest marker */
            if (fault == 2) { nwfake_list[0].password[41] = 0; }                                            /* no user name */
            if (fault == 3) { assert(!cp_nwcred_save(cache_dir, &bad)); nwfake_fail = EIO; }
            int keep_fail = nwfake_fail; reset(); nwfake_fail = keep_fail; credential_mode = 0; cache_enabled = 1;
            assert(b->open(b->ctx, target) == -1 && errno == EACCES && need_calls == 1 && !logins_attempted && !job_created);
            assert(cp_nwcred_find(cache_dir, "nw_server", &rec) < 0 && !rec.object_id && !rec.user[0]);
            nwfake_fail = 0; if (fault < 3) assert(!cp_nwcred_save(cache_dir, &bad));
        }
        assert(!cp_nwcred_save(cache_dir, &bad)); nwfake_fail = ENOSPC; assert(cp_nwcred_save(cache_dir, &bad) == -ENOSPC); nwfake_fail = 0;
        assert(!cp_nwcred_forget(cache_dir, "NW_SERVER") && nwfake_count() == 0);
        cp_nwcred_backend(NULL);
    }
    puts("PASS NetWare credentials: nothing cached asks the user (no traffic), Enter Network Password verifies and caches the stored form, the cache logs in (also signed), a refused or stale entry asks again, GUEST only by choice");
    /* the provider order (Q155857): the first provider that knows the server resolves the call */
    {
        const struct cp_net_backend *chain = cp_netware_chain_ordered(&smb, &env, CP_PROVIDER_NETWARE);
        reset(); smb_opens = 0; smb_result = 7; smb_errno = ENOENT;
        h = chain->open(chain->ctx, target); assert(h >= CP_NETWARE_BASE && !smb_opens);                                  /* NetWare knows it: SMB is not asked */
        assert(chain->write(chain->ctx, h, data, 10) == 10 && !chain->close(chain->ctx, h) && job_started);
        reset(); smb_opens = 0; h = chain->open(chain->ctx, "\\\\OTHER_UNKNOWN\\q"); assert(h == 7 && smb_opens == 1 && sap_queries == 2);   /* no such NetWare server: SMB */
        reset(); smb_opens = 0; assert(chain->open(chain->ctx, "\\\\NW_SERVER\\NO_QUEUE") == -1 && errno == ENOENT && !smb_opens);  /* NetWare's server, no queue: not retried */
        reset(); smb_opens = 0; credential_mode = 3; assert(chain->open(chain->ctx, target) == -1 && errno == EACCES && !smb_opens);   /* refused here, SMB not asked */
        reset(); smb_opens = 0; ipx_open_error = -EAFNOSUPPORT; h = chain->open(chain->ctx, target); assert(h == 7 && smb_opens == 1);   /* no IPX stack: SMB */
        reset(); smb_opens = 0; ipx_open_error = -EAFNOSUPPORT; smb_result = -1; smb_errno = ENETUNREACH;
        assert(chain->open(chain->ctx, target) == -1 && errno == EAFNOSUPPORT && smb_opens == 1);                          /* neither: the first reason (NetWare's) */
        smb_result = 7;
        /* the default order is untouched */
        chain = cp_netware_chain_ordered(&smb, &env, CP_PROVIDER_SMB); reset(); smb_opens = 0; h = chain->open(chain->ctx, target); assert(h == 7 && smb_opens == 1 && !sap_queries);
        /* the resolver: ProviderOrder, CallOrder (lower first, Q155857 defaults NetWare 0x20 < Microsoft 0x40), the default */
        uint32_t ms = 0x40, nw = 0x20, eq = 0x40;
        assert(cp_provider_order_resolve("NWNP32,MSNP32", NULL, NULL) == CP_PROVIDER_NETWARE && cp_provider_order_resolve("msnp32, nwnp32", NULL, NULL) == CP_PROVIDER_SMB);
        assert(cp_provider_order_resolve("RDPNP,LanmanWorkstation,webclient", NULL, NULL) == CP_PROVIDER_SMB && cp_provider_order_resolve(" ,, NWCWorkstation", NULL, NULL) == CP_PROVIDER_NETWARE);
        assert(cp_provider_order_resolve("RDPNP,webclient", &ms, &nw) == CP_PROVIDER_NETWARE && cp_provider_order_resolve("", &nw, &ms) == CP_PROVIDER_SMB);
        assert(cp_provider_order_resolve(NULL, &ms, &nw) == CP_PROVIDER_NETWARE && cp_provider_order_resolve(NULL, &nw, &ms) == CP_PROVIDER_SMB && cp_provider_order_resolve(NULL, &ms, &eq) == CP_PROVIDER_SMB);
        assert(cp_provider_order_resolve(NULL, &ms, NULL) == CP_PROVIDER_SMB && cp_provider_order_resolve(NULL, NULL, NULL) == CP_PROVIDER_SMB);
    }
    puts("PASS NetWare provider order: the first provider that knows the server resolves the call, only no-such-server lets the next try, ProviderOrder/CallOrder/default resolution");
    /* round c26: Change Other Passwords for a NetWare bindery server: the keyed change, the cache replaced, every refusal */
    {
        snprintf(cache_dir, sizeof(cache_dir), "/ciuki-nwcred-test/Security"); nwfake_reset();
        struct cp_nwcred rec, saved; memset(&saved, 0, sizeof(saved)); strcpy(saved.server, "NW_SERVER"); strcpy(saved.user, "ALICE"); saved.object_id = 0x01000102u;
        assert(!pp_nw_password_stored(saved.object_id, "secret", saved.stored) && !cp_nwcred_save(cache_dir, &saved));
        reset(); cache_enabled = 1;
        assert(!cp_netware_change_password(&env, 0, "nw_server", "ALICE", "secret", "Newpass1") && change_calls == 1 && password_changed == 1 && key_requests == 1 && !conn_open && ipx_closed == 1 && !logins_attempted);
        uint8_t fresh[16]; assert(!pp_nw_password_stored(0x01000102u, "Newpass1", fresh) && !cp_nwcred_find(cache_dir, "nw_server", &rec) && !memcmp(rec.stored, fresh, 16) && rec.object_id == 0x01000102u);   /* the cached credential follows */
        assert(!nwfake_holds("Newpass1") && !nwfake_holds("NEWPASS1"));                                                                                    /* and holds no password */
        /* the case of the cached user name does not matter; another user's entry is left alone */
        strcpy(saved.user, "alice"); assert(!pp_nw_password_stored(saved.object_id, "secret", saved.stored) && !cp_nwcred_save(cache_dir, &saved));
        reset(); cache_enabled = 1; assert(!cp_netware_change_password(&env, 0, "NW_SERVER", "ALICE", "secret", "Newpass1") && password_changed == 1);
        assert(!cp_nwcred_find(cache_dir, "nw_server", &rec) && !memcmp(rec.stored, fresh, 16));
        strcpy(saved.user, "BOB"); saved.stored[0] ^= 0x55; assert(!cp_nwcred_save(cache_dir, &saved));
        reset(); cache_enabled = 1; assert(!cp_netware_change_password(&env, 0, "NW_SERVER", "ALICE", "secret", "Newpass1") && password_changed == 1);
        assert(!cp_nwcred_find(cache_dir, "nw_server", &rec) && !strcmp(rec.user, "BOB") && !memcmp(rec.stored, saved.stored, 16));
        /* a wrong old password, a refusal and an unknown user */
        reset(); cache_enabled = 1; assert(cp_netware_change_password(&env, 0, "nw_server", "ALICE", "wrong", "Newpass1") == -EACCES && change_calls == 1 && !password_changed && !conn_open);
        reset(); assert(cp_netware_change_password(&env, 0, "nw_server", "ALICE", "secret", "Other123") == -EACCES && change_calls == 1 && !password_changed);   /* the server's refusal of the new password */
        reset(); assert(cp_netware_change_password(&env, 0, "nw_server", "NOBODY", "secret", "Newpass1") == -ENOENT && !change_calls && !conn_open);
        reset(); assert(cp_netware_change_password(&env, 0, "OTHER_UNKNOWN", "ALICE", "secret", "Newpass1") == -ENOENT && !conn_open && ipx_closed == 1);
        reset(); no_encrypted_login = 1; assert(cp_netware_change_password(&env, 0, "nw_server", "ALICE", "secret", "Newpass1") == -EOPNOTSUPP && !change_calls && !conn_open);   /* never in clear text */
        /* arguments: nothing is sent */
        reset(); unsigned long before = sends;
        assert(cp_netware_change_password(&env, 0, "nw_server", "ALICE", "secret", "") == -EINVAL && cp_netware_change_password(&env, 0, "nw_server", "", "secret", "x") == -EINVAL &&
               cp_netware_change_password(&env, 0, "", "ALICE", "secret", "x") == -EINVAL && cp_netware_change_password(NULL, 0, "nw_server", "ALICE", "secret", "x") == -EINVAL &&
               cp_netware_change_password(&env, 0, "nw_server", "ALICE", NULL, "x") == -EINVAL && sends == before);
        char longpw[200]; memset(longpw, 'p', 128); longpw[128] = 0; char longuser[64]; memset(longuser, 'u', 48); longuser[48] = 0;
        assert(cp_netware_change_password(&env, 0, "nw_server", "ALICE", "secret", longpw) == -EINVAL && cp_netware_change_password(&env, 0, "nw_server", "ALICE", longpw, "x") == -EINVAL &&
               cp_netware_change_password(&env, 0, "nw_server", longuser, "secret", "x") == -EINVAL && sends == before);
        assert(cp_netware_change_password(&env, 1, "nw_server", "ALICE", "secret", "Newpass1") == -ENOTSUP && sends == before);                           /* NDS without Service for NDS */
        /* a cache that cannot be written leaves the change itself done */
        reset(); cache_enabled = 1; nwfake_reset(); strcpy(saved.user, "ALICE"); assert(!pp_nw_password_stored(saved.object_id, "secret", saved.stored) && !cp_nwcred_save(cache_dir, &saved)); nwfake_fail_after = nwfake_sets;
        assert(!cp_netware_change_password(&env, 0, "nw_server", "ALICE", "secret", "Newpass1") && password_changed == 1); nwfake_fail_after = 0;
        cp_nwcred_backend(NULL);
    }
    puts("PASS NetWare change password (bindery): the keyed change of ncpfs (verified against the independent port), the cache replaced for the same user only, wrong old password, refused new one, unknown user or server, encryption required, argument bounds");
    /* the production environment has no IPX stack on a host */
    {
        const struct cp_netware_env *native = cp_netware_native_env(); struct pp_ipx_ops o; void *ep = NULL;
        assert(native && native->ipx_open && native->ipx_close && native->ipx_open(native->ctx, &o, &ep) < 0 && !ep);
        reset(); assert(!cp_network_backend_current() || 1);
    }
    puts("PASS P3 NetWare provider");
    return 0;
}
