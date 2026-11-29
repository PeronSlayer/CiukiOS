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
    strcpy(out->tree, pv_cfg_mode == 2 ? "OTHER_TREE" : "CIUKI_TREE"); strcpy(out->context, "OU=SALES.O=ACME");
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
    c_reset(); nwfake_reset(); pv_opened = pv_closed = pv_randoms = pv_need = 0; pv_cfg_mode = 1; pv_bindery_mode = 1; pv_fail_random = 0;
}
static void pv_save_nds(const char *user, const char *password)
{
    struct cp_ndscred c; memset(&c, 0, sizeof(c)); strcpy(c.tree, "ciuki_tree"); strcpy(c.user, user); strcpy(c.password, password);
    assert(!cp_nwcred_save_nds(dir, &c));
}
static int cfg_value(void *ctx, const char *key, const char *value, int kind, void *out, size_t cap)
{
    const char **v = ctx; (void)kind;
    if (strcmp(key, CP_NDS_KEY)) return -ENOENT;
    const char *text = !strcmp(value, CP_NDS_TREE_VALUE) ? v[0] : !strcmp(value, CP_NDS_CONTEXT_VALUE) ? v[1] : NULL;
    if (!text) return -ENOENT;
    snprintf(out, cap + 1, "%s", text);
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
    {   const char *v[2] = { "CIUKI_TREE", ".OU=SALES.O=ACME" }; struct cp_order_reader r = { v, cfg_value }; struct pp_nds_config cfg;
        assert(!cp_nds_config_read(&r, &cfg) && !strcmp(cfg.tree, "CIUKI_TREE") && !strcmp(cfg.context, "OU=SALES.O=ACME"));
        v[0] = "  my tree  "; assert(cp_nds_config_read(&r, &cfg) == -ENOENT && !cfg.tree[0]);                                 /* a space inside: not a tree name */
        v[0] = "  CIUKI_TREE\t"; v[1] = "  OU=SALES.O=ACME "; assert(!cp_nds_config_read(&r, &cfg) && !strcmp(cfg.tree, "CIUKI_TREE") && !strcmp(cfg.context, "OU=SALES.O=ACME"));
        v[1] = ""; assert(!cp_nds_config_read(&r, &cfg) && !cfg.context[0]);                                                    /* no context: the tree root */
        v[1] = "OU=A..O=B"; assert(!cp_nds_config_read(&r, &cfg) && !cfg.context[0]);                                           /* a context that is not a name is ignored */
        v[1] = "OU=SALES.O=ACME."; assert(!cp_nds_config_read(&r, &cfg) && !cfg.context[0]);
        v[0] = ""; assert(cp_nds_config_read(&r, &cfg) == -ENOENT);
        v[0] = "THIS_TREE_NAME_IS_FAR_TOO_LONG_FOR_NDS"; assert(cp_nds_config_read(&r, &cfg) == -ENOENT);
        assert(cp_nds_config_read(NULL, &cfg) == -ENOENT && cp_nds_config_read(&r, NULL) == -EINVAL);
        struct cp_order_reader none = { NULL, NULL }; assert(cp_nds_config_read(&none, &cfg) == -ENOENT); }
    puts("PASS NDS configuration: PreferredTree and NameContext from HKLM (trimmed, a leading period dropped), no tree or a bad tree is no Service for NDS, a bad context is the root");

    /* ---- the credential in the password list ---- */
    {   nwfake_reset(); struct cp_ndscred c, back; memset(&c, 0, sizeof(c)); strcpy(c.tree, "ciuki_tree"); strcpy(c.user, "alice.OU=SALES.O=ACME"); strcpy(c.password, "Secr3t!");
        assert(!cp_nwcred_save_nds(dir, &c) && nwfake_stored() == 1 && nwfake_count() == 1);
        assert(!cp_nwcred_find_nds(dir, "CIUKI_TREE", &back) && !strcmp(back.tree, "CIUKI_TREE") && !strcmp(back.user, c.user) && !strcmp(back.password, c.password));
        assert(!strcasecmp(nwfake_list[0].resource, "NWNP32\\NDS\\CIUKI_TREE") && !strcmp(nwfake_list[0].user, c.user));
        assert(!cp_nwcred_save_nds(dir, &c) && nwfake_count() == 1);                                                              /* replaces */
        struct cp_ndscred s = c; s.flags = CP_NWCRED_SESSION; strcpy(s.tree, "OTHER"); assert(!cp_nwcred_save_nds(dir, &s) && nwfake_count() == 2 && nwfake_stored() == 1);
        assert(cp_nwcred_find_nds(dir, "nobody", &back) == -ENOENT && !back.user[0]);
        assert(cp_nwcred_find_nds("", "CIUKI_TREE", &back) == -EINVAL && cp_nwcred_find_nds(dir, "a\\b", &back) == -EINVAL && cp_nwcred_find_nds(dir, "CIUKI_TREE", NULL) == -EINVAL);
        struct cp_ndscred bad = c; bad.flags = 4; assert(cp_nwcred_save_nds(dir, &bad) == -EINVAL);
        bad = c; bad.user[0] = 0; assert(cp_nwcred_save_nds(dir, &bad) == -EINVAL);
        bad = c; strcpy(bad.user, "a\nb"); assert(cp_nwcred_save_nds(dir, &bad) == -EINVAL);
        bad = c; strcpy(bad.password, "tab\there"); assert(cp_nwcred_save_nds(dir, &bad) == -EINVAL);
        bad = c; strcpy(bad.tree, "a/b"); assert(cp_nwcred_save_nds(dir, &bad) == -EINVAL && cp_nwcred_save_nds("rel", &c) == -EINVAL);
        bad = c; memset(bad.user, 'u', 60); bad.user[60] = 0; memset(bad.password, 'p', 70); bad.password[70] = 0; assert(cp_nwcred_save_nds(dir, &bad) == -ENAMETOOLONG);   /* user + password must fit one field */
        bad = c; memset(bad.user, 'u', 60); bad.user[60] = 0; memset(bad.password, 'p', 65); bad.password[65] = 0; assert(!cp_nwcred_save_nds(dir, &bad));
        struct nwfake_entry *e = &nwfake_list[0]; for (int i = 0; i < NWFAKE_MAX; i++) if (nwfake_list[i].used && !strcasecmp(nwfake_list[i].resource, "NWNP32\\NDS\\CIUKI_TREE")) e = &nwfake_list[i];
        strcpy(e->password, "no separator");
        assert(cp_nwcred_find_nds(dir, "CIUKI_TREE", &back) == -EIO && !back.user[0] && !back.password[0]);               /* a damaged entry */
        strcpy(e->password, "\nonly a password"); assert(cp_nwcred_find_nds(dir, "CIUKI_TREE", &back) == -EIO);
        assert(!cp_nwcred_forget_nds(dir, "ciuki_tree") && cp_nwcred_forget_nds(dir, "ciuki_tree") == -ENOENT && cp_nwcred_forget_nds("", "x") == -EINVAL);
        nwfake_fail = EIO; assert(cp_nwcred_find_nds(dir, "OTHER", &back) == -EIO && cp_nwcred_save_nds(dir, &c) == -EIO); nwfake_fail = 0;
        cp_nwcred_backend(NULL); }
    puts("PASS NDS credential: tree, user name and password in the password list (one entry per tree, session flag, replaced, forgotten), bad names and over-long pairs refused, damaged entries are -EIO");

    /* ---- the print path through NDS ---- */
    pv_reset(); pv_save_nds("alice", "secr3t!");
    int h = b->open(b->ctx, target);
    assert(h >= CP_NETWARE_BASE && c_auth_complete == 1 && logins_attempted == 0 && key_requests == 0 && c_queue_resolves == 1 && bindery_lookups == 0 && job_created && !job_started && pv_randoms == 1);
    assert(m_signbuf_n == 0 && !strcmp(last_login_name, ""));
    assert(b->write(b->ctx, h, data, 1024) == 1024 && b->write(b->ctx, h, data + 1024, sizeof(data) - 1024) == 276 && file_len == sizeof(data) && !memcmp(file, data, sizeof(data)));
    assert(!b->close(b->ctx, h) && job_started && logouts == 1 && !conn_open && pv_closed == 1);
    puts("PASS NDS print: the cached tree credential logs in and authenticates the connection, the queue is the NDS object in the name context, the job is written and started, the connection released");

    /* the tree credential is the user's and the typed password is not kept anywhere else */
    assert(nwfake_holds("secr3t!") && nwfake_count() == 1);                                                                    /* the one NDS entry holds it (the list is sealed in the kernel); nothing else is created */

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
