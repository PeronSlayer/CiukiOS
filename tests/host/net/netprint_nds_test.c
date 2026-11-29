/* SPDX-License-Identifier: MIT
 * fx-pointprint round c25: Microsoft Service for NetWare Directory Services behind the NetWare print provider (apps/libprint/netprint_netware.c, netprint_nds.c, nwcred.c) against the
 * combined directory-server and NetWare server models of the NDS connection test: the NDS logon of the cached credential (password login and authentication of the connection), the
 * queue found as an NDS object in the name context, the fallbacks to the bindery (no Service for NDS, a bindery-only server, another tree, no NDS credential, a user the tree does not
 * know, a queue the directory does not know), the tree found by its SAP type 0x0278, packet signing after the NDS authentication, the NDS credential in the password list, the
 * configuration reader, and the Enter Network Password check (cp_netware_verify_nds). SPDX-License-Identifier: MIT */
#define NDS_CONN_MAIN_NAME nds_conn_prior_main
#include "pointprint_nds_conn_test.c"
#include "../../../apps/libprint/netprint_netware.h"
#include "../../../apps/libprint/netprint_nds.h"
#include "../../../apps/libprint/nwcred.h"
#include "nwcred_fake.h"
#include <unistd.h>

static const char *pv_pref_server = "";
static unsigned pv_opened, pv_closed, pv_randoms, pv_need, pv_cfg_mode, pv_bindery_mode, pv_fail_random;
static int pv_open(void *ctx, struct pp_ipx_ops *out, void **endpoint) { (void)ctx; pv_opened++; *out = ops; *endpoint = &pv_opened; return 0; }
static void pv_close(void *ctx, void *endpoint) { (void)ctx; assert(endpoint == &pv_opened); pv_closed++; }
static int pv_random(void *ctx, void *buf, size_t n)
{
    (void)ctx; pv_randoms++;
    if (pv_fail_random) return -EIO;
    uint8_t *p = buf; for (size_t i = 0; i < n; i++) p[i] = (uint8_t)(i * 131 + 17);
    return 0;
}
static int pv_nds_config(void *ctx, struct pp_nds_config *out)
{
    (void)ctx; memset(out, 0, sizeof(*out));
    if (pv_cfg_mode == 0) return -ENOENT;
    strcpy(out->tree, pv_cfg_mode == 2 ? "OTHER_TREE" : "CIUKI_TREE"); strcpy(out->context, "OU=SALES.O=ACME"); snprintf(out->server, sizeof(out->server), "%s", pv_pref_server);
    return 0;
}
static int pv_credentials(void *ctx, const char *server, char *user, size_t ucap, char *password, size_t pcap)
{
    (void)ctx; (void)server; (void)ucap; (void)pcap;
    if (pv_bindery_mode == 1) { strcpy(user, "GUEST"); password[0] = 0; return 0; }
    return -ENOENT;
}
static int pv_cache(void *ctx, char *out, size_t cap) { (void)ctx; strcpy(out, "/profile/Settings/Security"); return cap > 26 ? 0 : -ENOENT; }
static void pv_need_password(void *ctx, const char *server, const char *target) { (void)ctx; (void)server; (void)target; pv_need++; }
static const struct cp_netware_env pv_env = { .ipx_open = pv_open, .ipx_close = pv_close, .credentials = pv_credentials, .cache_path = pv_cache, .need_password = pv_need_password,
                                              .random = pv_random, .nds_config = pv_nds_config };
static const char *const dir = "/profile/Settings/Security";
static void pv_reset(void)
{
    c_reset(); nwfake_reset(); pv_opened = pv_closed = pv_randoms = pv_need = 0; pv_cfg_mode = 1; pv_bindery_mode = 1; pv_fail_random = 0; pv_pref_server = "";
}
static void pv_save_nds(const char *user, const char *password)
{
    struct cp_ndscred c; memset(&c, 0, sizeof(c)); strcpy(c.tree, "ciuki_tree"); strcpy(c.user, user); strcpy(c.password, password);
    assert(!cp_nwcred_save_nds(dir, &c));
}
static int cfg_value(void *ctx, const char *key, const char *value, int kind, void *out, size_t cap)
{
    const char **v = ctx; (void)kind;
    const char *text = NULL;
    if (!strcmp(key, CP_NDS_KEY)) text = !strcmp(value, CP_NDS_TREE_VALUE) ? v[0] : !strcmp(value, CP_NDS_CONTEXT_VALUE) ? v[1] : NULL;       /* round c26: the Windows 98 keys */
    else if (!strcmp(key, CP_NW_PROVIDER_KEY) && !strcmp(value, CP_NW_SERVER_VALUE)) text = v[2];
    if (!text) return -ENOENT;
    snprintf(out, cap, "%s", text);                                                                                                        /* at most cap - 1 characters and the NUL, as the registry reader does */
    return 0;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    assert(argc >= 2); conn_model_setup(argv[1]);
    const struct cp_net_backend *b = cp_netware_backend(&pv_env);
    uint8_t data[1300]; for (unsigned i = 0; i < sizeof(data); i++) data[i] = (uint8_t)(i * 5 + 1);
    const char *target = "\\\\nw_server\\PQ_LASER";

    /* ---- the configuration ---- */
    {   const char *v[3] = { "CIUKI_TREE", ".OU=SALES.O=ACME", "" }; struct cp_order_reader r = { v, cfg_value }; struct pp_nds_config cfg;
        assert(!cp_nds_config_read(&r, &cfg) && !strcmp(cfg.tree, "CIUKI_TREE") && !strcmp(cfg.context, "OU=SALES.O=ACME") && !cfg.server[0]);
        v[2] = " NW_SERVER "; assert(!cp_nds_config_read(&r, &cfg) && !strcmp(cfg.server, "NW_SERVER")); v[2] = "bad server"; assert(!cp_nds_config_read(&r, &cfg) && !cfg.server[0]); v[2] = "";      /* the preferred server: trimmed, a bad name is none */
        v[0] = "  my tree  "; assert(cp_nds_config_read(&r, &cfg) == -ENOENT && !cfg.tree[0]);                                 /* a space inside: not a tree name */
        v[0] = "  CIUKI_TREE\t"; v[1] = "  OU=SALES.O=ACME "; assert(!cp_nds_config_read(&r, &cfg) && !strcmp(cfg.tree, "CIUKI_TREE") && !strcmp(cfg.context, "OU=SALES.O=ACME"));
        v[1] = ""; assert(!cp_nds_config_read(&r, &cfg) && !cfg.context[0]);                                                    /* no context: the tree root */
        v[1] = "OU=A..O=B"; assert(!cp_nds_config_read(&r, &cfg) && !cfg.context[0]);                                           /* a context that is not a name is ignored */
        v[1] = "OU=SALES.O=ACME."; assert(!cp_nds_config_read(&r, &cfg) && !cfg.context[0]);
        v[0] = ""; assert(cp_nds_config_read(&r, &cfg) == -ENOENT);
        v[0] = "THIS_TREE_NAME_IS_FAR_TOO_LONG_FOR_NDS"; assert(cp_nds_config_read(&r, &cfg) == -ENOENT);
        assert(cp_nds_config_read(NULL, &cfg) == -ENOENT && cp_nds_config_read(&r, NULL) == -EINVAL);
        struct cp_order_reader none = { NULL, NULL }; assert(cp_nds_config_read(&none, &cfg) == -ENOENT); }
    puts("PASS NDS configuration: PreferredNDSTree and DefaultNameContext (VxD\\NWREDIR) and AuthenticatingAgent (NWNP32\\NetworkProvider) from HKLM (trimmed, a leading period dropped), no tree or a bad tree is no Service for NDS, a bad context is the root");

    /* ---- the credential in the password list ---- */
    {   nwfake_reset(); struct cp_ndscred c, back; memset(&c, 0, sizeof(c)); strcpy(c.tree, "ciuki_tree"); strcpy(c.user, "alice.OU=SALES.O=ACME"); strcpy(c.password, "Secr3t!");
        assert(!cp_nwcred_save_nds(dir, &c) && nwfake_stored() == 2 && nwfake_count() == 2);                                    /* round c26: the password and the user name are two entries */
        assert(!cp_nwcred_find_nds(dir, "CIUKI_TREE", &back) && !strcmp(back.tree, "CIUKI_TREE") && !strcmp(back.user, c.user) && !strcmp(back.password, c.password));
        struct nwfake_entry *pwe = NULL, *ue = NULL;
        for (int i = 0; i < NWFAKE_MAX; i++) if (nwfake_list[i].used) { if (!strcasecmp(nwfake_list[i].resource, "NWNP32\\NDS\\CIUKI_TREE")) pwe = &nwfake_list[i]; if (!strcasecmp(nwfake_list[i].resource, "NWNP32\\NDSUSER\\CIUKI_TREE")) ue = &nwfake_list[i]; }
        assert(pwe && ue && !strcmp(pwe->password, c.password) && !strcmp(ue->password, c.user) && !strcmp(pwe->user, c.user) && !strcmp(ue->user, c.user));
        assert(!cp_nwcred_save_nds(dir, &c) && nwfake_count() == 2);                                                              /* replaces */
        struct cp_ndscred s = c; s.flags = CP_NWCRED_SESSION; strcpy(s.tree, "OTHER"); assert(!cp_nwcred_save_nds(dir, &s) && nwfake_count() == 4 && nwfake_stored() == 2);
        assert(cp_nwcred_find_nds(dir, "nobody", &back) == -ENOENT && !back.user[0]);
        assert(cp_nwcred_find_nds("", "CIUKI_TREE", &back) == -EINVAL && cp_nwcred_find_nds(dir, "a\\b", &back) == -EINVAL && cp_nwcred_find_nds(dir, "CIUKI_TREE", NULL) == -EINVAL);
        struct cp_ndscred bad = c; bad.flags = 4; assert(cp_nwcred_save_nds(dir, &bad) == -EINVAL);
        bad = c; bad.user[0] = 0; assert(cp_nwcred_save_nds(dir, &bad) == -EINVAL);
        bad = c; strcpy(bad.user, "a\nb"); assert(cp_nwcred_save_nds(dir, &bad) == -EINVAL);
        bad = c; strcpy(bad.password, "tab\there"); assert(cp_nwcred_save_nds(dir, &bad) == -EINVAL && cp_nwcred_save_nds("rel", &c) == -EINVAL);
        bad = c; strcpy(bad.tree, "a/b"); assert(cp_nwcred_save_nds(dir, &bad) == -EINVAL);
        /* round c26: no bound on the sum, each field holds 127 characters (the longest NetWare password) */
        bad = c; memset(bad.user, 'u', 127); bad.user[127] = 0; memset(bad.password, 'p', 127); bad.password[127] = 0; assert(!cp_nwcred_save_nds(dir, &bad));
        assert(!cp_nwcred_find_nds(dir, "CIUKI_TREE", &back) && strlen(back.user) == 127 && strlen(back.password) == 127 && back.user[126] == 'u' && back.password[126] == 'p');
        memset(bad.user, 'u', 128); assert(cp_nwcred_save_nds(dir, &bad) == -EINVAL);                                            /* 128 characters (no room for the terminator) */
        bad = c; memset(bad.password, 'p', 128); assert(cp_nwcred_save_nds(dir, &bad) == -EINVAL);
        assert(!cp_nwcred_save_nds(dir, &c));
        /* damaged entries */
        ue->password[0] = 0; assert(cp_nwcred_find_nds(dir, "CIUKI_TREE", &back) == -EIO && !back.user[0] && !back.password[0]);                                   /* an empty user entry */
        strcpy(ue->password, c.user); strcpy(pwe->password, c.password); assert(!cp_nwcred_find_nds(dir, "CIUKI_TREE", &back));
        memset(ue, 0, sizeof(*ue)); assert(cp_nwcred_find_nds(dir, "CIUKI_TREE", &back) == -EIO);                                                                  /* a password without its user entry */
        /* the c25 form (user, a line feed and the password in one entry, no user entry) is still read */
        strcpy(pwe->password, "alice\nlegacy pw"); assert(!cp_nwcred_find_nds(dir, "CIUKI_TREE", &back) && !strcmp(back.user, "alice") && !strcmp(back.password, "legacy pw"));
        strcpy(pwe->password, "\nonly a password"); assert(cp_nwcred_find_nds(dir, "CIUKI_TREE", &back) == -EIO);
        assert(!cp_nwcred_save_nds(dir, &c) && !cp_nwcred_find_nds(dir, "CIUKI_TREE", &back) && !strcmp(back.password, c.password));                              /* and the next save replaces it with the two entries */
        /* a failure between the two writes leaves no new user with an old password */
        { int before = nwfake_count(); nwfake_fail_after = nwfake_sets + 1; struct cp_ndscred nu = c; strcpy(nu.user, "bob"); assert(cp_nwcred_save_nds(dir, &nu) == -EIO); nwfake_fail_after = 0;
          assert(nwfake_count() == before - 1 && cp_nwcred_find_nds(dir, "CIUKI_TREE", &back) == -EIO); assert(!cp_nwcred_save_nds(dir, &c)); }
        assert(!cp_nwcred_forget_nds(dir, "ciuki_tree") && cp_nwcred_forget_nds(dir, "ciuki_tree") == -ENOENT && cp_nwcred_forget_nds("", "x") == -EINVAL && nwfake_count() == 2);   /* both entries go */
        nwfake_fail = EIO; assert(cp_nwcred_find_nds(dir, "OTHER", &back) == -EIO && cp_nwcred_save_nds(dir, &c) == -EIO); nwfake_fail = 0;
        cp_nwcred_backend(NULL); }
    puts("PASS NDS credential: tree, user name and password in the password list (two entries per tree, 127 characters each, session flag, replaced, forgotten, the c25 form read), bad names refused, damaged entries are -EIO");

    /* ---- the print path through NDS ---- */
    pv_reset(); pv_save_nds("alice", "secr3t!");
    int h = b->open(b->ctx, target);
    assert(h >= CP_NETWARE_BASE && c_auth_complete == 1 && logins_attempted == 0 && key_requests == 0 && c_queue_resolves == 1 && bindery_lookups == 0 && job_created && !job_started && pv_randoms == 1);
    assert(m_signbuf_n == 0 && !strcmp(last_login_name, ""));
    assert(b->write(b->ctx, h, data, 1024) == 1024 && b->write(b->ctx, h, data + 1024, sizeof(data) - 1024) == 276 && file_len == sizeof(data) && !memcmp(file, data, sizeof(data)));
    assert(!b->close(b->ctx, h) && job_started && logouts == 1 && !conn_open && pv_closed == 1);
    puts("PASS NDS print: the cached tree credential logs in and authenticates the connection, the queue is the NDS object in the name context, the job is written and started, the connection released");

    /* the tree credential is the user's and the typed password is not kept anywhere else */
    assert(nwfake_holds("secr3t!") && nwfake_count() == 2);                                                                    /* the one NDS entry holds it (the list is sealed in the kernel); nothing else is created */

    /* a queue the directory does not know is looked up in the bindery on the same authenticated connection */
    pv_reset(); pv_save_nds("alice", "secr3t!"); c_queue_in_nds = 0;
    h = b->open(b->ctx, target); assert(h >= CP_NETWARE_BASE && c_auth_complete == 1 && c_queue_resolves == 0 && bindery_lookups == 1 && !logins_attempted); assert(!b->close(b->ctx, h));
    puts("PASS NDS print fallbacks (queue): a queue that is not an NDS object is found in the bindery emulation of the authenticated connection");

    /* signing: the server requires signatures; they start with the NDS authentication and every later call is signed */
    pv_reset(); pv_save_nds("alice", "secr3t!"); sign_required = 1;
    h = b->open(b->ctx, target);
    assert(h >= CP_NETWARE_BASE && c_sign_seen == 1 && sign_on && signed_requests >= 2 && !unsigned_refused && !bad_signature);
    assert(b->write(b->ctx, h, data, 500) == 500 && !b->close(b->ctx, h) && job_started && file_len == 500 && !bad_signature);
    sign_on = 0; sign_required = 0;
    puts("PASS NDS print signing: with a server that requires signatures the NDS authentication starts them and the queue calls, the write and the close are signed and verified");

    /* no NDS credential: the bindery path decides (guest here) */
    pv_reset(); h = b->open(b->ctx, target);
    assert(h >= CP_NETWARE_BASE && nds_pings == 1 && c_auth_complete == 0 && logins_attempted == 1 && !strcmp(last_login_name, "GUEST") && bindery_lookups == 2); assert(!b->close(b->ctx, h));       /* (the guest's object ID and the queue's) */
    /* no credential at all: the user is asked (Enter Network Password) */
    pv_reset(); pv_bindery_mode = 0; assert(b->open(b->ctx, target) == -1 && errno == EACCES && pv_need == 1 && !conn_open && pv_closed == 1 && !logins_attempted);
    /* a refused NDS password: ask again, nothing else tried */
    pv_reset(); pv_bindery_mode = 0; pv_save_nds("alice", "wrong");
    assert(b->open(b->ctx, target) == -1 && errno == EACCES && pv_need == 1 && !conn_open && c_auth_complete == 0 && l_finishes == 1 && !logins_attempted);
    /* a user the tree does not know is a bindery user: the bindery path with its own credentials */
    pv_reset(); pv_save_nds("nobody", "secr3t!"); h = b->open(b->ctx, target);
    assert(h >= CP_NETWARE_BASE && c_auth_complete == 0 && logins_attempted == 1 && !strcmp(last_login_name, "GUEST")); assert(!b->close(b->ctx, h));
    puts("PASS NDS print fallbacks (login): no NDS credential, a refused password (asked again, not tried as a bindery user) and a user the tree does not know");

    /* Service for NDS is not in use, or not for this server */
    pv_reset(); pv_cfg_mode = 0; pv_save_nds("alice", "secr3t!"); h = b->open(b->ctx, target);
    assert(h >= CP_NETWARE_BASE && nds_pings == 0 && nds_requests == 0 && logins_attempted == 1); assert(!b->close(b->ctx, h));         /* nothing NDS is sent without a preferred tree */
    pv_reset(); pv_cfg_mode = 2; pv_save_nds("alice", "secr3t!"); h = b->open(b->ctx, target);
    assert(h >= CP_NETWARE_BASE && nds_pings == 1 && nds_requests == 0 && logins_attempted == 1); assert(!b->close(b->ctx, h));         /* a server of another tree */
    pv_reset(); nds_enabled = 0; pv_save_nds("alice", "secr3t!"); h = b->open(b->ctx, target);
    assert(h >= CP_NETWARE_BASE && nds_pings == 1 && nds_requests == 0 && logins_attempted == 1); assert(!b->close(b->ctx, h));         /* a bindery-only server */
    pv_reset(); pv_fail_random = 1; pv_save_nds("alice", "secr3t!"); assert(b->open(b->ctx, target) == -1 && errno == EIO && !conn_open && c_auth_complete == 0 && !logins_attempted);
    puts("PASS NDS print fallbacks (server): no preferred tree, another tree and a bindery-only server use the bindery as before; no entropy ends the open");

    /* the tree is found by its SAP type 0x0278 when the name is the preferred tree */
    pv_reset(); pv_save_nds("alice", "secr3t!");
    h = b->open(b->ctx, "\\\\ciuki_tree\\PQ_LASER"); assert(h >= CP_NETWARE_BASE && tree_sap_queries_seen >= 1 && c_auth_complete == 1 && job_created); assert(!b->close(b->ctx, h) && job_started);
    pv_reset(); pv_cfg_mode = 0; assert(b->open(b->ctx, "\\\\ciuki_tree\\PQ_LASER") == -1 && errno == ENOENT && tree_sap_queries_seen == 0);        /* no Service for NDS: not a server name */
    pv_reset(); pv_cfg_mode = 2; assert(b->open(b->ctx, "\\\\ciuki_tree\\PQ_LASER") == -1 && errno == ENOENT && tree_sap_queries_seen == 0);
    puts("PASS NDS discovery in the provider: the preferred tree's name is resolved by SAP type 0x0278; without the service or for another tree it is an unknown server");

    /* ---- round c26: following the directory (aliases, remote entries, referrals) and the preferred server ---- */
#define PV_START(mode) do { pv_reset(); pv_save_nds("alice", "secr3t!"); c_queue_mode = (mode); allow_servers = 2; drop_unknown = 1; } while (0)
    /* a referral: the first server listed is down, the second is servers[1], which holds the queue */
    PV_START(1); h = b->open(b->ctx, target);
    assert(h >= CP_NETWARE_BASE && c_auth_complete == 2 && conns_to_server[0] == 1 && conns_to_server[1] == 1 && conns_to_server[2] > 0 && create_server == 1 && c_resolves_on[0] == 1 && c_resolves_on[1] == 1 && logouts == 1);
    assert(b->write(b->ctx, h, data, 700) == 700 && !b->close(b->ctx, h) && job_started && file_len == 700 && logouts == 2 && !conn_open && pv_closed == 1);                                   /* the job is on the server that holds the queue */
    /* a remote entry: the ID is the queue's entry on servers[1]; that server is not asked to resolve it */
    PV_START(2); h = b->open(b->ctx, target);
    assert(h >= CP_NETWARE_BASE && c_auth_complete == 2 && create_server == 1 && c_resolves_on[0] == 1 && c_resolves_on[1] == 0 && logouts == 1); assert(!b->close(b->ctx, h) && job_started && !conn_open);
    /* an alias is resolved on the same connection; no other server is involved */
    PV_START(3); h = b->open(b->ctx, target);
    assert(h >= CP_NETWARE_BASE && c_auth_complete == 1 && create_server == 0 && c_resolves_on[0] == 2 && conns_to_server[1] == 0 && c_queue_resolves == 1); assert(!b->close(b->ctx, h));
    /* an alias that never ends: ncpfs' 64 levels, then the open fails (and nothing is queued) */
    PV_START(4); assert(b->open(b->ctx, target) == -1 && errno == EDEADLK && c_resolves_on[0] == 64 && !job_created && !conn_open && pv_closed == 1 && logouts == 1);
    /* referral-and-entry carrying the ID is the answer; without one it is a referral */
    PV_START(5); h = b->open(b->ctx, target); assert(h >= CP_NETWARE_BASE && create_server == 0 && conns_to_server[1] == 0 && c_auth_complete == 1); assert(!b->close(b->ctx, h));
    PV_START(6); h = b->open(b->ctx, target); assert(h >= CP_NETWARE_BASE && create_server == 1 && c_resolves_on[1] == 1 && c_auth_complete == 2); assert(!b->close(b->ctx, h));
    /* every referred server is down: the open fails with the last reason, the connection and the endpoint are released */
    PV_START(7); assert(b->open(b->ctx, target) == -1 && errno == ETIMEDOUT && !job_created && !conn_open && pv_closed == 1 && conns_to_server[1] == 0);
    /* two servers that refer to each other: eight servers are followed, then the open fails */
    PV_START(8); assert(b->open(b->ctx, target) == -1 && errno == EDEADLK && conns_to_server[0] + conns_to_server[1] == 1 + PP_NDS_REFERRAL_HOPS && !job_created && !conn_open && pv_closed == 1);
    /* a remote entry with no IPX address cannot be followed: the bindery of the connection decides */
    PV_START(9); h = b->open(b->ctx, target); assert(h >= CP_NETWARE_BASE && create_server == 0 && c_auth_complete == 1 && bindery_lookups == 1 && conns_to_server[1] == 0); assert(!b->close(b->ctx, h));
    /* the referred servers are down because servers[1] does not answer either */
    pv_reset(); pv_save_nds("alice", "secr3t!"); c_queue_mode = 1; allow_servers = 1; drop_unknown = 1;                     /* servers[1] is down too: the referral has nobody to go to */
    assert(b->open(b->ctx, target) == -1 && errno == ETIMEDOUT && !job_created && !conn_open && pv_closed == 1);
    puts("PASS NDS referrals in the provider: a referral (a dead server skipped), a remote entry, aliases (64 levels), referral-and-entry, every server down, servers that refer to each other, a non-IPX address left to the bindery");

    /* the preferred server answers for its tree (Windows 98: the server the client connects to first), the tree's SAP type 0x0278 otherwise */
    pv_reset(); pv_save_nds("alice", "secr3t!"); pv_pref_server = "NW_SERVER";
    h = b->open(b->ctx, "\\\\ciuki_tree\\PQ_LASER"); assert(h >= CP_NETWARE_BASE && tree_sap_queries_seen == 0 && c_auth_complete == 1 && create_server == 0); assert(!b->close(b->ctx, h));
    pv_reset(); pv_save_nds("alice", "secr3t!"); pv_pref_server = "OTHER"; allow_servers = 2;
    h = b->open(b->ctx, "\\\\ciuki_tree\\PQ_LASER"); assert(h >= CP_NETWARE_BASE && tree_sap_queries_seen == 0 && c_auth_complete == 1 && create_server == 1 && conns_to_server[0] == 0); assert(!b->close(b->ctx, h));
    pv_reset(); pv_save_nds("alice", "secr3t!"); pv_pref_server = "NO_SUCH_SRV";
    h = b->open(b->ctx, "\\\\ciuki_tree\\PQ_LASER"); assert(h >= CP_NETWARE_BASE && tree_sap_queries_seen >= 1 && c_auth_complete == 1 && create_server == 0); assert(!b->close(b->ctx, h));       /* a preferred server nobody advertises */
    pv_reset(); pv_pref_server = "NW_SERVER"; nds_enabled = 0;                                                                   /* a preferred server that is no directory server (here nothing is): the tree's SAP server is asked for, then the bindery */
    h = b->open(b->ctx, "\\\\ciuki_tree\\PQ_LASER"); assert(h >= CP_NETWARE_BASE && tree_sap_queries_seen >= 1 && nds_pings == 2 && c_auth_complete == 0); assert(!b->close(b->ctx, h) && !conn_open);
    pv_reset(); pv_save_nds("alice", "secr3t!"); pv_pref_server = "NW_SERVER";
    h = b->open(b->ctx, target); assert(h >= CP_NETWARE_BASE && tree_sap_queries_seen == 0); assert(!b->close(b->ctx, h));                   /* a named server is used as named: the preferred server is not consulted */
    puts("PASS NDS preferred server: it answers for the tree's name when it belongs to the tree, else the tree's SAP type 0x0278 server does; a named server is used as named");

    /* ---- round c26: Change Other Passwords for Service for NDS ---- */
    {   struct cp_ndscred cached;
        pv_reset(); pv_save_nds("alice", "SECR3T!"); unsigned long s0c = sends;
        assert(!cp_netware_change_password(&pv_env, 1, "nw_server", "alice", "SECR3T!", "NEWPASS9") && c_changes == 1 && c_auth_complete == 1 && l_finishes >= 1 && !conn_open && pv_closed == 1 && logouts == 1 && sends > s0c);
        assert(!cp_nwcred_find_nds(dir, "CIUKI_TREE", &cached) && !strcmp(cached.user, "alice") && !strcmp(cached.password, "NEWPASS9"));                                  /* the cached credential follows the change */
        assert(!nwfake_holds("SECR3T!") && nwfake_holds("NEWPASS9"));
        /* the old password is no longer the password: the logon that proves it is refused and nothing is changed */
        pv_closed = 0; unsigned changes = c_changes;
        assert(cp_netware_change_password(&pv_env, 1, "nw_server", "alice", "SECR3T!", "ANOTHER1") == -EACCES && c_changes == changes && !conn_open && pv_closed == 1);
        assert(!cp_nwcred_find_nds(dir, "CIUKI_TREE", &cached) && !strcmp(cached.password, "NEWPASS9"));                                                                 /* the cache is untouched by a refusal */
        /* the tree's name finds a directory server by SAP type 0x0278; a cache entry of another user is left alone */
        pv_reset(); pv_save_nds("bob", "whatever"); assert(!cp_netware_change_password(&pv_env, 1, "ciuki_tree", "alice", "SECR3T!", "NEWPASS9") && tree_sap_queries_seen >= 1 && c_changes == 1);
        assert(!cp_nwcred_find_nds(dir, "CIUKI_TREE", &cached) && !strcmp(cached.user, "bob") && !strcmp(cached.password, "whatever"));
        /* a user the tree does not know is a refusal; an unknown server is not; a user of the server's own context is found as at logon */
        pv_reset(); assert(cp_netware_change_password(&pv_env, 1, "nw_server", "nobody", "x", "y") == -EACCES && !c_changes && !conn_open);
        pv_reset(); assert(cp_netware_change_password(&pv_env, 1, "unknown_srv", "alice", "SECR3T!", "NEWPASS9") == -ENOENT && !conn_open);
        /* no Service for NDS, another tree, a bindery-only server: nothing is changed (and without Service for NDS nothing is even sent) */
        pv_reset(); pv_cfg_mode = 0; s0c = sends; assert(cp_netware_change_password(&pv_env, 1, "nw_server", "alice", "SECR3T!", "NEWPASS9") == -ENOTSUP && sends == s0c && !pv_opened);
        pv_reset(); pv_cfg_mode = 2; assert(cp_netware_change_password(&pv_env, 1, "nw_server", "alice", "SECR3T!", "NEWPASS9") == -ENOTSUP && !conn_open && pv_closed == 1 && !c_changes);
        pv_reset(); nds_enabled = 0; assert(cp_netware_change_password(&pv_env, 1, "nw_server", "alice", "SECR3T!", "NEWPASS9") == -ENOTSUP && !conn_open && !c_changes);
        /* no entropy is our failure, not a refused password */
        pv_reset(); pv_fail_random = 1; assert(cp_netware_change_password(&pv_env, 1, "nw_server", "alice", "SECR3T!", "NEWPASS9") == -EIO && !conn_open && !c_changes && !l_begins);
        /* bounds: names up to 127 characters for a directory user, passwords 127, the new one not empty */
        pv_reset(); s0c = sends;
        char big[200]; memset(big, 'x', 199); big[199] = 0; big[128] = 0;
        assert(cp_netware_change_password(&pv_env, 1, "nw_server", "alice", "SECR3T!", "") == -EINVAL && cp_netware_change_password(&pv_env, 1, "nw_server", "alice", "SECR3T!", big) == -EINVAL &&
               cp_netware_change_password(&pv_env, 1, "nw_server", big, "SECR3T!", "x") == -EINVAL && sends == s0c);
        /* the change verbs keep ncpfs' rule: the typed case is what the directory hashes (no upper-casing), the logon upper-cases: the second login of the verb, which fetches the key under the old hash, is refused for a lower-case old password */
        pv_reset(); assert(cp_netware_change_password(&pv_env, 1, "nw_server", "alice", "secr3t!", "NEWPASS9") == -EACCES && l_finishes == 2 && !c_changes && !conn_open);
    }
    puts("PASS NDS change password: the logon proves the old password, the directory's change verb, the cache follows for the same user only, refusals, other trees, bindery-only servers, no entropy, bounds, and ncpfs' case rule");

    /* ---- Enter Network Password for an NDS tree ---- */
    struct cp_ndscred out;
    pv_reset(); assert(!cp_netware_verify_nds(&pv_env, "nw_server", "alice", "secr3t!", &out) && !strcmp(out.tree, "CIUKI_TREE") && !strcmp(out.user, "alice") && !strcmp(out.password, "secr3t!") && !out.flags);
    assert(c_auth_complete == 1 && logouts == 1 && !conn_open && pv_closed == 1 && logins_attempted == 0);
    pv_reset(); assert(cp_netware_verify_nds(&pv_env, "nw_server", "alice", "wrong", &out) == -EACCES && !out.user[0] && !out.password[0] && !conn_open);
    pv_reset(); assert(cp_netware_verify_nds(&pv_env, "nw_server", "nobody", "secr3t!", &out) == -EACCES && !out.user[0]);                                             /* an unknown user is a refused credential */
    pv_reset(); pv_cfg_mode = 0; unsigned long s0 = sends; assert(cp_netware_verify_nds(&pv_env, "nw_server", "alice", "secr3t!", &out) == -ENOTSUP && sends == s0 && !pv_opened);   /* nothing is sent */
    pv_reset(); pv_cfg_mode = 2; assert(cp_netware_verify_nds(&pv_env, "nw_server", "alice", "secr3t!", &out) == -ENOTSUP && !conn_open && pv_closed == 1);              /* the server belongs to another tree */
    pv_reset(); nds_enabled = 0; assert(cp_netware_verify_nds(&pv_env, "nw_server", "alice", "secr3t!", &out) == -ENOTSUP && !conn_open);                               /* a bindery-only server */
    pv_reset(); assert(cp_netware_verify_nds(&pv_env, "unknown_srv", "alice", "secr3t!", &out) == -ENOENT && !conn_open);
    pv_reset(); assert(!cp_netware_verify_nds(&pv_env, "ciuki_tree", "alice", "secr3t!", &out) && tree_sap_queries_seen >= 1);                                          /* the tree by its SAP type */
    pv_reset(); assert(cp_netware_verify_nds(&pv_env, "nw_server", "", "x", &out) == -EINVAL && cp_netware_verify_nds(&pv_env, "", "alice", "x", &out) == -EINVAL &&
                       cp_netware_verify_nds(&pv_env, "nw_server", "alice", NULL, &out) == -EINVAL && cp_netware_verify_nds(NULL, "nw_server", "alice", "x", &out) == -EINVAL);
    pv_reset(); l_expired = 1; assert(!cp_netware_verify_nds(&pv_env, "nw_server", "alice", "secr3t!", &out));                                                            /* a grace login still counts */
    char big[200]; memset(big, 'x', 199); big[199] = 0; pv_reset(); assert(cp_netware_verify_nds(&pv_env, "nw_server", "alice", big, &out) == -EINVAL);
    pv_reset(); sign_required = 1; assert(!cp_netware_verify_nds(&pv_env, "nw_server", "alice", "secr3t!", &out) && c_sign_seen == 1 && !bad_signature && logouts == 1); sign_on = 0; sign_required = 0;
    puts("PASS NDS Enter Network Password check: the tree's own logon, the record the list keeps, refused users and passwords, bindery-only servers and unset services leave it to the bindery check, the tree by SAP type, grace logins, signing");
    puts("PASS P3 NDS in the NetWare provider");
    return 0;
}
