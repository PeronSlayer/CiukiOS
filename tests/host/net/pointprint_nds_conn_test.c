/* SPDX-License-Identifier: MIT
 * fx-pointprint round c25: NDS on a connection end to end (apps/libprint/pointprint_nds_conn.c) against the directory-server models of the earlier tests combined: name resolution,
 * the server's own entry (DSV_GET_SERVER_ADDRESS), the password login, BeginAuthentication / FinishAuthentication with and without the signing key, signed traffic afterwards, the
 * context fallback of nds_login_auth, the change and verify password verbs, and the SAP lookup of the tree (type 0x0278). The model decodes every message itself; the script
 * test_pointprint_nds_conn.py recomputes the signing-key and change-password requests with an independent port. SPDX-License-Identifier: MIT */
#define NDS_LOGIN_MAIN_NAME nds_login_prior_main
#include "pointprint_nds_login_test.c"
#include "../../../apps/libprint/pointprint_nds_conn.c"

static const char sap_expected_tree[] = "CIUKI_TREE______________________";
static int c_queue_in_nds = 1; static unsigned c_queue_resolves;
/* round c26: how the directory answers for the print queue: 0 the entry is local; 1 a referral (a dead server, then servers[1]); 2 a remote entry on servers[1]; 3 an alias; 4 an alias that never ends;
 * 5 referral-and-entry with an ID; 6 referral-and-entry without one (then servers[1]); 7 a referral to dead servers only; 8 servers[0] and servers[1] refer to each other; 9 a remote entry on a non-IPX address. */
static unsigned c_queue_mode, c_resolves_on[2];
static unsigned c_server_addrs, c_changes, c_verifies, c_auth_complete, c_resolves, c_resolve_fallback;
static int c_server_dn_form;                     /* 0 normal, 1 odd length, 2 no terminator, 3 non-ASCII, 4 truncated */
static uint8_t c_sign_root[8]; static unsigned c_sign_seen;
static uint8_t c_last_change[2048]; static size_t c_last_change_n; static uint8_t c_last_verify[2048]; static size_t c_last_verify_n;
static const char c_server[] = "CN=SRV1.O=ACME";
static void c_sign_start(void) { pp_ncp_sign_start(&srv_sign, c_sign_root); sign_on = 1; }
static void put_ipx_addr(uint8_t *p, const uint8_t net[4], const uint8_t node[6], unsigned socket) { memcpy(p, net, 4); memcpy(p + 4, node, 6); p[10] = (uint8_t)(socket >> 8); p[11] = (uint8_t)socket; }
static size_t put_server_entry(uint8_t *out, int index)          /* one server: one IPX address; index -1 is a server nobody answers for */
{
    static const uint8_t dead_net[4] = {0, 0, 0, 9}, dead_node[6] = {0, 0, 0, 0, 0, 9};
    wr(out, 1); wr(out + 4, 0); wr(out + 8, 12);
    if (index < 0) put_ipx_addr(out + 12, dead_net, dead_node, 0x0451); else put_ipx_addr(out + 12, servers[index].net, servers[index].node, 0x0451);
    return 24;
}
static size_t put_servers(uint8_t *out, const int *list, unsigned count)
{
    wr(out, count); size_t at = 4;
    for (unsigned i = 0; i < count; i++) at += put_server_entry(out + at, list[i]);
    return at;
}
static size_t put_alias(uint8_t *out, const char *name)
{
    size_t chars = strlen(name) + 1, bytes = 2 * chars, padded = (bytes + 3) & ~(size_t)3;
    wr(out, (uint32_t)bytes); memset(out + 4, 0, padded);
    for (size_t i = 0; i < chars; i++) out[4 + 2 * i] = (uint8_t)name[i];
    return 4 + padded;
}
/* The answer for the queue in the modes above (returns 1 when it answered). */
static int queue_modes(const char *name, uint8_t *out, size_t *out_len, int32_t *code)
{
    if (!strncasecmp(name, "PQ_", 3)) c_resolves_on[cur_server < 2 ? cur_server : 0]++;
    static const int dead_then_b[2] = {-1, 1}, dead_only[2] = {-1, -1}, to_b[1] = {1}, to_a[1] = {0};
    *code = 0;
    if (!strcasecmp(name, "PQ_REAL.OU=OPS.O=ACME") && c_queue_mode == 3) { wr(out, 1); out[4] = 0; out[5] = 0x12; out[6] = 0x34; out[7] = 0x56; *out_len = 8; c_queue_resolves++; return 1; }
    if (strcasecmp(name, "PQ_LASER.OU=SALES.O=ACME") || !c_queue_mode) return 0;
    size_t at = 0;
    switch (c_queue_mode) {
    case 1: if (cur_server == 1) return 0; wr(out, 4); wr(out + 4, 0); at = 8 + put_servers(out + 8, dead_then_b, 2); break;
    case 2: if (cur_server == 1) return 0;
            wr(out, 2); out[4] = 0; out[5] = 0x12; out[6] = 0x34; out[7] = 0x56; wr(out + 8, 0); wr(out + 12, 1); wr(out + 16, 0); wr(out + 20, 12); put_ipx_addr(out + 24, servers[1].net, servers[1].node, 0x0451); at = 36; break;
    case 3: wr(out, 3); at = 4 + put_alias(out + 4, "PQ_REAL.OU=OPS.O=ACME"); break;
    case 4: wr(out, 3); at = 4 + put_alias(out + 4, "PQ_LASER.OU=SALES.O=ACME"); break;
    case 5: wr(out, 6); wr(out + 4, 0); out[8] = 0; out[9] = 0x12; out[10] = 0x34; out[11] = 0x56; at = 12; break;
    case 6: if (cur_server == 1) return 0; wr(out, 6); wr(out + 4, 0); memset(out + 8, 0xff, 4); at = 12 + put_servers(out + 12, to_b, 1); break;
    case 7: wr(out, 4); wr(out + 4, 0); at = 8 + put_servers(out + 8, dead_only, 2); break;
    case 8: wr(out, 4); wr(out + 4, 0); at = 8 + put_servers(out + 8, cur_server == 0 ? to_b : to_a, 1); break;
    case 9: wr(out, 2); out[4] = 0; out[5] = 0x12; out[6] = 0x34; out[7] = 0x56; wr(out + 8, 0); wr(out + 12, 1); wr(out + 16, 1); wr(out + 20, 4); memset(out + 24, 7, 4); at = 28; break;   /* a UDP address */
    default: return 0;
    }
    *out_len = at; return 1;
}
static void model_resolve(const uint8_t *m, size_t n, uint8_t *out, size_t *out_len, int32_t *code)
{
    assert(n >= 12 + 4 + 8 + 8 && rd(m) == 0 && rd(m + 4) == 0x11 && rd(m + 8) == 0);
    uint32_t bytes = rd(m + 12); char name[300]; assert(bytes >= 2 && bytes % 2 == 0 && bytes / 2 < sizeof(name));
    for (uint32_t i = 0; i < bytes / 2; i++) { assert(m[16 + 2 * i + 1] == 0); name[i] = (char)m[16 + 2 * i]; }
    c_resolves++;
    if (queue_modes(name, out, out_len, code)) return;
    uint32_t id = 0;
    if (!strcasecmp(name, c_server)) id = l_server;
    else if (!strcasecmp(name, "ALICE.O=ACME") || !strcasecmp(name, "CN=ALICE.O=ACME")) { id = l_user; c_resolve_fallback++; }
    else if (!strcasecmp(name, "ALICE.OU=SALES.O=ACME")) id = 0;                                  /* the configured context has no ALICE */
    else if (!strcasecmp(name, "PQ_LASER.OU=SALES.O=ACME") && c_queue_in_nds) { id = QUEUE_ID; c_queue_resolves++; }                 /* the print queue object (c25 provider test) */
    else if (!strcasecmp(name, "CN=ALIAS.O=ACME")) id = 0;
    *code = -601; *out_len = 0;
    if (!strcasecmp(name, "CN=REMOTE.O=ACME")) { wr(out, 2); out[4] = 0x01; out[5] = out[6] = 0; out[7] = 0x31; wr(out + 8, 0); *out_len = 12; *code = 0; return; }   /* an entry on another server */
    if (!strcasecmp(name, "CN=ALIAS2.O=ACME")) { wr(out, 3); *out_len = 4; *code = 0; return; }
    if (!id) return;
    wr(out, 1); out[4] = (uint8_t)(id >> 24); out[5] = (uint8_t)(id >> 16); out[6] = (uint8_t)(id >> 8); out[7] = (uint8_t)id; *out_len = 8; *code = 0;
}
static int c_password_verb(uint32_t verb, const uint8_t *m, size_t n, int32_t *code)
{
    *code = -669;
    if (n < 12 + 8 + 4 + 16 + 12 || rd(m) != (verb == PP_NDS_VERB_VERIFY_PASSWORD ? 1u : 0u) || nl_rd32be(m + 4) != l_user || rd(m + 8) != n - 12) return 1;
    uint8_t plain[1200]; size_t pn = 0;
    if (model_unwrap(m + 12, n - 12, plain, &pn)) return 1;
    uint8_t cur[16]; memcpy(cur, l_stored, 16);
    if (verb == PP_NDS_VERB_VERIFY_PASSWORD) {
        c_verifies++; memcpy(c_last_verify, m, n); c_last_verify_n = n;
        uint8_t seed[8]; size_t sn = 0;
        if (pn != 28 || model_decrypt_sk(cur, 16, plain, pn, seed, &sn) || sn != 4 || memcmp(seed, l_seed, 4)) return 1;
        *code = 0; return 1;
    }
    c_changes++; memcpy(c_last_change, m, n); c_last_change_n = n;
    if (pn < 40 + 12 || memcmp(plain, l_seed, 4) || memcmp(plain + 4, cur, 16)) return 1;       /* the old password's hash, under this login's seed */
    uint32_t newlen = rd(plain + 20); uint8_t *newhash = plain + 24; (void)newlen;
    uint8_t key[PP_NDS_KEY_MAX_BYTES]; size_t kn = 0;
    if (model_decrypt_sk(newhash, 16, plain + 40, pn - 40, key, &kn) || kn < 8 || rd(key) != 1 || rd16(key + 4) != 2) return 1;       /* the user's key under the new password */
    struct pp_nds_key uk; assert(!pp_nds_key_parse(usr_priv, usr_priv_n, &uk));
    if (rd16(key + 6) != uk.len || kn != 8 + uk.len || memcmp(key + 8, uk.chunks, uk.len)) return 1;
    memcpy(l_stored, newhash, 16); *code = 0; return 1;
}
static int conn_verb(uint32_t verb, const uint8_t *m, size_t n, uint8_t *out, size_t *out_len, int32_t *code)
{
    *code = 0; *out_len = 0;
    if (verb == PP_NDS_VERB_RESOLVE_NAME) { model_resolve(m, n, out, out_len, code); return 1; }
    if (verb == PP_NDS_VERB_GET_SERVER_ADDRESS) {
        c_server_addrs++;
        if (n != 8 || rd(m) != 0 || rd(m + 4) != 0) { *code = -306; return 1; }
        size_t chars = sizeof(c_server);                                                              /* with the NUL */
        uint32_t len = (uint32_t)(2 * chars); if (c_server_dn_form == 1) len--; 
        wr(out, len); memset(out + 4, 0, 2 * chars + 16);
        for (size_t i = 0; i < chars; i++) out[4 + 2 * i] = (uint8_t)c_server[i];
        if (c_server_dn_form == 2) out[4 + 2 * chars - 2] = 'X';
        if (c_server_dn_form == 3) out[4 + 2 * 3 + 1] = 1;
        size_t at = 4 + len; at = (at + 3) & ~(size_t)3;
        wr(out + at, 1); wr(out + at + 4, 0); wr(out + at + 8, 12); at += 12 + 12;                    /* one network address, not read */
        *out_len = c_server_dn_form == 4 ? 6 : at; return 1;
    }
    if (verb == PP_NDS_VERB_CHANGE_PASSWORD || verb == PP_NDS_VERB_VERIFY_PASSWORD) return c_password_verb(verb, m, n, code);
    if (verb == PP_NDS_VERB_FINISH_AUTH) {
        int r = auth_verb(verb, m, n, out, out_len, code);
        if (*code == 0) {
            c_auth_complete++;
            if (m_signbuf_n) {                                                                        /* the server unwraps the signing root with its private key and signs from the next request on */
                uint8_t root[64]; size_t rn = 0; assert(!model_unwrap(m_signbuf, m_signbuf_n, root, &rn) && rn == 8);
                memcpy(c_sign_root, root, 8); c_sign_seen++; nds_after_reply = c_sign_start;
            }
        }
        return r;
    }
    if (login_verb(verb, m, n, out, out_len, code)) return 1;
    return auth_verb(verb, m, n, out, out_len, code);
}
static void c_reset(void)
{
    world_reset(); nds_reset(); nds_extra_verb = conn_verb;
    c_server_addrs = c_changes = c_verifies = c_auth_complete = c_resolves = c_resolve_fallback = c_queue_resolves = 0; c_queue_in_nds = 1; c_server_dn_form = 0; c_sign_seen = 0; c_queue_mode = 0; c_resolves_on[0] = c_resolves_on[1] = 0;
    l_begins = l_finishes = l_reads = l_dn_reads = l_expired = l_tamper = l_wrong_server_key = 0; m_begins = m_finishes = m_tamper_begin = m_wrong_user_key = 0;
    memset(c_last_change, 0, sizeof(c_last_change)); c_last_change_n = c_last_verify_n = 0;
    assert(!pp_nds_password_hash(l_pseudo, "SECR3T!", 0, l_stored));
}

/* The key fixtures and the models' shared state (for the provider test that includes this file). */
static void conn_model_setup(const char *fixture)
{
    load_fixture(fixture); load_login_fixture(fixture);
    memcpy(m_logindata, l_logindata, 8); m_entry = l_user; m_sig_bytes = 56;                           /* the authentication model signs for the 448-bit server key of the login model */
    memcpy(srv_pub, lsrv_pub, lsrv_pub_n); srv_pub_n = lsrv_pub_n; memcpy(srv_priv, lsrv_priv, lsrv_priv_n); srv_priv_n = lsrv_priv_n;
}
#ifdef NDS_CONN_MAIN_NAME      /* the provider test includes this file and brings its own main */
#define main NDS_CONN_MAIN_NAME
#endif
int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    assert(argc >= 2); conn_model_setup(argv[1]);
    uint8_t ent[PP_NDS_LOGON_ENTROPY]; for (unsigned i = 0; i < sizeof(ent); i++) ent[i] = (uint8_t)(i * 131 + 17);
    struct pp_ncpc c; memset(&c, 0, sizeof(c)); struct pp_ipx_addr addr; memset(&addr, 0, sizeof(addr)); memcpy(addr.network, servers[0].net, 4); memcpy(addr.node, servers[0].node, 6); addr.socket = 0x0451;
    int32_t code;
#define FRESH() do { if (c.open && conn_open) pp_ncpc_close(&c); c_reset(); assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0)); } while (0)

    /* ---- the server's own entry ---- */
    {   uint8_t m[8]; assert(pp_nds_server_address_message(m) == 8 && !rd(m) && !rd(m + 4) && pp_nds_server_address_message(NULL) == -EINVAL);
        uint8_t reply[64]; char dn[PP_NDS_NAME_MAX]; memset(reply, 0, sizeof(reply)); wr(reply, 10); for (unsigned i = 0; i < 4; i++) reply[4 + 2 * i] = (uint8_t)"CN=A"[i]; reply[4 + 2 * 4] = 0; wr(reply + 14, 0);
        assert(!pp_nds_server_dn_parse(reply, 18, dn) && !strcmp(dn, "CN=A"));
        for (size_t i = 0; i < 18; i++) assert(pp_nds_server_dn_parse(reply, i, dn) == (i < 14 ? -EPROTO : 0));                                /* every truncation into the name (the address list is not read) */
        wr(reply, 9); assert(pp_nds_server_dn_parse(reply, 18, dn) == -EPROTO); wr(reply, 10);                                          /* odd length */
        reply[4 + 8] = 'X'; assert(pp_nds_server_dn_parse(reply, 18, dn) == -EPROTO); reply[4 + 8] = 0;                                  /* no terminator */
        reply[5] = 1; assert(pp_nds_server_dn_parse(reply, 18, dn) == -EPROTO); reply[5] = 0;                                            /* not ASCII */
        reply[4] = 7; assert(pp_nds_server_dn_parse(reply, 18, dn) == -EPROTO); reply[4] = 'C';                                          /* a control character */
        wr(reply, 0x40000000u); assert(pp_nds_server_dn_parse(reply, 18, dn) == -EPROTO && !dn[0]); wr(reply, 10);
        assert(pp_nds_server_dn_parse(NULL, 18, dn) == -EPROTO && pp_nds_server_dn_parse(reply, 18, NULL) == -EPROTO);
        FRESH();
        assert(!pp_nds_server_dn(&c, dn, &code) && !strcmp(dn, c_server) && c_server_addrs == 1);
        for (int form = 1; form <= 4; form++) { c_server_dn_form = form; int fe = pp_nds_server_dn(&c, dn, &code); if (fe != -EPROTO || dn[0]) fprintf(stderr, "form %d e=%d dn=%s\n", form, fe, dn); assert(fe == -EPROTO && !dn[0]); }
        c_server_dn_form = 0; pp_ncpc_close(&c); }
    puts("PASS NDS server DN: DSV_GET_SERVER_ADDRESS request, the name of the reply, every truncation and malformed shape refused");

    /* ---- names, the tree on SAP ---- */
    {   char out[PP_NDS_NAME_MAX], sap[PP_NDS_TREE_MAX + 1];
        assert(!pp_nds_sap_tree_name("ciuki_tree", sap) && !strcmp(sap, "CIUKI_TREE______________________") && strlen(sap) == 32);
        assert(!pp_nds_sap_tree_name("T", sap) && strlen(sap) == 32 && sap[0] == 'T' && sap[1] == '_');
        char full[PP_NDS_TREE_MAX + 1]; memset(full, 'a', PP_NDS_TREE_MAX); full[PP_NDS_TREE_MAX] = 0; assert(!pp_nds_sap_tree_name(full, sap) && !strcmp(sap, "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"));
        char over[PP_NDS_TREE_MAX + 2]; memset(over, 'a', PP_NDS_TREE_MAX + 1); over[PP_NDS_TREE_MAX + 1] = 0;
        assert(pp_nds_sap_tree_name(over, sap) == -EINVAL && pp_nds_sap_tree_name("", sap) == -EINVAL && pp_nds_sap_tree_name(NULL, sap) == -EINVAL && pp_nds_sap_tree_name("a b", sap) == -EINVAL);
        assert(!pp_nds_server_context_name("CN=SRV1.OU=SALES.O=ACME", "ALICE", out) && !strcmp(out, "ALICE.OU=SALES.O=ACME"));
        assert(!pp_nds_server_context_name("CN=SRV1.O=ACME", "ALICE.R", out) && !strcmp(out, "ALICE.R.O=ACME"));
        assert(pp_nds_server_context_name("CN=SRV1", "ALICE", out) == -EINVAL && pp_nds_server_context_name("CN=SRV1.O=ACME", ".ALICE.O=ACME", out) == -EINVAL &&
               pp_nds_server_context_name("CN=SRV1.O=ACME", "ALICE.", out) == -EINVAL && pp_nds_server_context_name("CN=SRV1.O=ACME", "", out) == -EINVAL);
        char longuser[PP_NDS_NAME_MAX]; memset(longuser, 'a', PP_NDS_NAME_MAX - 5); longuser[PP_NDS_NAME_MAX - 5] = 0;
        assert(pp_nds_server_context_name("CN=SRV1.O=ACME", longuser, out) == -ENAMETOOLONG);
        c_reset(); struct pp_sap_server s;
        assert(!pp_sap_find_tree(&ops, "ciuki_tree", 2, 500, &s) && s.type == 0x0278 && !strcmp(s.name, sap_expected_tree) && !memcmp(s.address.node, servers[0].node, 6) && tree_sap_queries_seen >= 1);
        assert(pp_sap_find_tree(&ops, "other", 1, 500, &s) == -ENOENT && pp_sap_find_tree(&ops, "", 1, 500, &s) == -EINVAL);
        assert(!pp_sap_find(&ops, PP_SAP_DIRECTORY_SERVER, NULL, 1, 500, &s) && !strcmp(s.name, sap_expected_tree)); }
    puts("PASS NDS discovery: the tree name padded with underscores for SAP type 0x0278, the nearest directory server and the tree by name, the server-context name of nds_login_auth");

    /* ---- the logon: login and authentication ---- */
    struct pp_nds_config cfg; memset(&cfg, 0, sizeof(cfg)); strcpy(cfg.tree, "CIUKI_TREE"); strcpy(cfg.context, "OU=SALES.O=ACME");
    struct pp_nds_logon_result *r = calloc(1, sizeof(*r)); assert(r);
    FRESH();
    assert(!pp_nds_logon(&c, &cfg, "alice", "SECR3T!", ent, sizeof(ent), r, &code) && code == 0);
    assert(r->user_entry == l_user && r->server_entry == l_server && r->fell_back == 1 && !strcmp(r->user_dn, "alice.O=ACME") && !r->grace && r->session.private_len > 10);
    assert(l_begins == 1 && l_finishes == 1 && m_begins == 1 && m_finishes == 1 && c_auth_complete == 1 && c_resolves == 3);                            /* the server, the user in the configured context, the user in the server context */
    assert(l_reads == 3 && l_dn_reads == 1 && !c.sign_active);                                                                                      /* the server key twice (login, authentication), the user key once */
    assert(m_login_name_n == 2 * 16 && m_login_name[0] == 'C' && !memcmp(m_signbuf, "", 0) && m_signbuf_n == 0);                                      /* the directory's DN of the user; no signing key */
    puts("PASS NDS logon: server entry, user resolved in the server's context after the configured one, password login, BeginAuthentication, FinishAuthentication; no signing key without signing");
    /* a complete name needs no fallback; a refused password; an unknown user; typed names */
    FRESH();
    assert(!pp_nds_logon(&c, &cfg, ".CN=ALICE.O=ACME", "SECR3T!", ent, sizeof(ent), r, &code) && !r->fell_back && !strcmp(r->user_dn, "CN=ALICE.O=ACME") && c_resolves == 2);
    FRESH(); assert(pp_nds_logon(&c, &cfg, "alice", "WRONG", ent, sizeof(ent), r, &code) == -EACCES && code == -669 && !r->user_entry && !r->session.private_len && !c_auth_complete);
    FRESH(); assert(pp_nds_logon(&c, &cfg, "nobody", "SECR3T!", ent, sizeof(ent), r, &code) == -ENOENT && code == -601 && !l_begins);
    FRESH(); assert(pp_nds_logon(&c, &cfg, "alice.", "SECR3T!", ent, sizeof(ent), r, &code) == 0 && !r->fell_back && !strcmp(r->user_dn, "alice.O=ACME") && c_resolves == 2);   /* a trailing period removes one object of the context */
    FRESH(); assert(pp_nds_logon(&c, &cfg, "bob.", "SECR3T!", ent, sizeof(ent), r, &code) == -ENOENT && !l_begins && c_resolves == 2);                            /* and no server-context fallback after it */
    FRESH(); assert(pp_nds_logon(&c, &cfg, ".CN=REMOTE.O=ACME", "SECR3T!", ent, sizeof(ent), r, &code) == -EXDEV && !l_begins);                      /* an entry on another server is not followed */
    FRESH(); assert(pp_nds_logon(&c, &cfg, ".CN=ALIAS2.O=ACME", "SECR3T!", ent, sizeof(ent), r, &code) == -EXDEV && !l_begins);
    FRESH(); assert(pp_nds_logon(&c, &cfg, "alice", "SECR3T!", ent, PP_NDS_LOGON_ENTROPY - 1, r, &code) == -EINVAL && pp_nds_logon(&c, &cfg, NULL, "x", ent, sizeof(ent), r, &code) == -EINVAL &&
           pp_nds_logon(&c, &cfg, "alice", NULL, ent, sizeof(ent), r, &code) == -EINVAL && !l_begins);
    FRESH(); c_server_dn_form = 1; assert(pp_nds_logon(&c, &cfg, "alice", "SECR3T!", ent, sizeof(ent), r, &code) == -EPROTO && !l_begins);        /* a server that does not name itself */
    FRESH(); l_expired = 1; assert(!pp_nds_logon(&c, &cfg, "alice", "SECR3T!", ent, sizeof(ent), r, &code) && r->grace == 1 && c_auth_complete == 1); /* a grace login still authenticates */
    FRESH(); m_wrong_user_key = 1; assert(pp_nds_logon(&c, &cfg, "alice", "SECR3T!", ent, sizeof(ent), r, &code) == -EACCES && code == -669 && !r->session.private_len);   /* the directory refuses the proof */
    FRESH(); m_tamper_begin = 1; assert(pp_nds_logon(&c, &cfg, "alice", "SECR3T!", ent, sizeof(ent), r, &code) == -EPROTO && !c_auth_complete);       /* a server that does not hold its private key */
    FRESH(); l_wrong_server_key = 1;                                                                                  /* the directory answers the server's Public Key read with another (too large) key */
    { uint8_t save[PP_NDS_KEY_MAX_BYTES]; size_t sn = srv_pub_n; memcpy(save, srv_pub, sn); memcpy(srv_pub, usr_pub, usr_pub_n); srv_pub_n = usr_pub_n;
      assert(pp_nds_logon(&c, &cfg, "alice", "SECR3T!", ent, sizeof(ent), r, &code) == -EPROTO && !c_auth_complete && !r->session.private_len);
      memcpy(srv_pub, save, sn); srv_pub_n = sn; }
    puts("PASS NDS logon refusals: wrong password, unknown user, no fallback for a trailing period, entries on other servers, short entropy, an unnamed server, a bad server proof, a refused identity; grace login");
    pp_ncpc_close(&c);

    /* ---- signing: the signing root travels wrapped; signed traffic follows ---- */
    c_reset(); sign_required = 1; int signing = 0;
    assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0) && !pp_ncpc_negotiate(&c, &signing) && signing == 1 && c.sign_wanted && !c.sign_active);
    assert(!pp_nds_logon(&c, &cfg, "alice", "SECR3T!", ent, sizeof(ent), r, &code) && c.sign_active && c_sign_seen == 1 && m_signbuf_n > 70);
    assert(!memcmp(c.sign.root, c_sign_root, 8) && !memcmp(c.sign.root, ent + PP_NDS_LOGIN_ENTROPY + 4, 8));                                          /* the root the client picked is the one the server unwrapped */
    unsigned signed_before = signed_requests;
    char dn[PP_NDS_NAME_MAX]; assert(!pp_nds_server_dn(&c, dn, &code) && !strcmp(dn, c_server) && signed_requests == signed_before + 1);                    /* a signed request, a verified reply */
    hexdump("sign_signbuf", m_signbuf, m_signbuf_n); hexdump("sign_rnd", ent + PP_NDS_LOGIN_ENTROPY + 4 + 8, PP_NDS_WRAP_ENTROPY); hexdump("sign_root", c_sign_root, 8);
    pp_ncpc_close(&c); sign_required = 0; sign_on = 0;
    puts("PASS NDS signing: the connection requires signatures; the signing root is wrapped for the server in FinishAuthentication, unwrapped by it, and signing starts after the reply with that root");

    /* ---- change and verify the password ---- */
    uint8_t cent[PP_NDS_CHANGE_ENTROPY]; for (unsigned i = 0; i < sizeof(cent); i++) cent[i] = (uint8_t)(i * 71 + 9);
    FRESH(); int grace = 9;
    assert(!pp_nds_verify_password(&c, l_user, l_server, "SECR3T!", cent, PP_NDS_VERIFY_ENTROPY, &code) && c_verifies == 1);
    assert(pp_nds_verify_password(&c, l_user, l_server, "secr3t!", cent, PP_NDS_VERIFY_ENTROPY, &code) == -EACCES && code == -669 && c_verifies == 2);       /* the verify verb does not upper-case */
    assert(pp_nds_verify_password(&c, l_user, l_server, "x", cent, PP_NDS_VERIFY_ENTROPY - 1, &code) == -EINVAL);
    hexdump("verify_request", c_last_verify, c_last_verify_n);
    
    assert(!pp_nds_change_password(&c, l_user, l_server, "SECR3T!", "NEWPASS9", cent, sizeof(cent), &grace, &code) && grace == 0 && c_changes == 1 && l_begins == 3);
    hexdump("change_request", c_last_change, c_last_change_n); hexdump("change_entropy", cent, sizeof(cent)); hexdump("change_login_request", l_last_request, l_last_request_n);
    assert(pp_nds_change_password(&c, l_user, l_server, "SECR3T!", "ANOTHER1", cent, sizeof(cent), &grace, &code) == -EACCES && code == -669 && c_changes == 1);   /* the old password is no longer the password */
    assert(!pp_nds_verify_password(&c, l_user, l_server, "NEWPASS9", cent, PP_NDS_VERIFY_ENTROPY, &code));                                                        /* the new one verifies */
    assert(!pp_nds_change_password(&c, l_user, l_server, "NEWPASS9", "SECR3T!", cent, sizeof(cent), &grace, &code) && c_changes == 2);                          /* and back */
    l_expired = 1; assert(!pp_nds_change_password(&c, l_user, l_server, "SECR3T!", "NEWPASS9", cent, sizeof(cent), &grace, &code) && grace == 1); l_expired = 0;    /* an expired password can be changed */
    assert(pp_nds_change_password(&c, l_user, l_server, "SECR3T!", "", cent, sizeof(cent), &grace, &code) == -EINVAL && pp_nds_change_password(&c, l_user, l_server, "SECR3T!", "x", cent, 10, &grace, &code) == -EINVAL);
    char longpw[200]; memset(longpw, 'x', 199); longpw[199] = 0; assert(pp_nds_change_password(&c, l_user, l_server, "SECR3T!", longpw, cent, sizeof(cent), &grace, &code) == -ENAMETOOLONG);
    /* after the change the login with the new password works, with the old one it does not (the model keeps the stored hash) */
    FRESH(); l_begins = 0;
    assert(!pp_nds_change_password(&c, l_user, l_server, "SECR3T!", "NEWPASS9", cent, sizeof(cent), &grace, &code));
    assert(!pp_nds_logon(&c, &cfg, "alice", "newpass9", ent, sizeof(ent), r, &code) && pp_nds_logon(&c, &cfg, "alice", "secr3t!", ent, sizeof(ent), r, &code) == -EACCES);
    puts("PASS NDS password verbs: verify (version 1) and change (the old password proves itself, the key re-sealed under the new hash, nothing upper-cased), refusals, grace, then login with the new password");
    pp_ncpc_close(&c);
    free(r);
    puts("PASS P3 NDS connection");
    return 0;
}
#ifdef NDS_CONN_MAIN_NAME
#undef main
#endif
