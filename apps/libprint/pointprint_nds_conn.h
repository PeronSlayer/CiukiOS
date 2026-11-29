/* SPDX-License-Identifier: GPL-2.0-or-later
 * fx-pointprint round c25: NDS on a connection, end to end, as Microsoft Service for NetWare Directory Services gives Client for NetWare Networks: find the directory server by
 * its SAP type 0x0278, find out which entry is the server (DSV_GET_SERVER_ADDRESS), log the user in (the password login of pointprint_nds_login.h), authenticate the connection
 * (BeginAuthentication / FinishAuthentication of pointprint_nds_auth.h, with the signing key when the connection signs) and change or verify a password. The order of operations,
 * the messages and the fallbacks are ncpfs 2.2.6-9 (GPL-2.0-or-later; owner decision 2026-10-22, all licences allowed): lib/ndslib.c (nds_login_auth: the user is tried in the current
 * context first, then in the context of the server's own entry; NWDSAuthenticateConn: server name, BeginAuthentication, the user's public key, the login identity, the signing
 * key wrapped with rsa_crypt, FinishAuthentication, ncp_sign_start), lib/nwnet.c (__NWDSGetServerDN: DSV_GET_SERVER_ADDRESS 53 version 0 name form 0, NWDSBufDN), lib/ds/setkeys.c
 * (NWDSChangeObjectPassword: the password hashes of the change verbs are NOT upper-cased, unlike the login's; NWDSVerifyObjectPassword: DSV_VERIFY_PASSWORD 56 version 1) and
 * include/ncp/nwnet.h.in. Not here: following a referral to another directory server, typeless-name canonicalization (names are sent as typed), the NDS tree browser.
 *
 * Entropy is passed in by the caller (the print worker takes it from the kernel pool); every function says how much it uses. Secrets (the private key, the hashes, the password)
 * are wiped from every internal buffer; the caller's struct pp_nds_logon_result holds the session's private key until the caller wipes it. */
#ifndef CIUKI_LIBPRINT_NDS_CONN_H
#define CIUKI_LIBPRINT_NDS_CONN_H
#include "pointprint_nds.h"
#include "pointprint_nds_login.h"

#define PP_NDS_VERB_GET_SERVER_ADDRESS 53u
#define PP_NDS_VERB_CHANGE_PASSWORD 55u
#define PP_NDS_VERB_VERIFY_PASSWORD 56u
#define PP_SAP_DIRECTORY_SERVER 0x0278u      /* SAP service type of an NDS server: its name is the tree name padded with underscores to 32 characters */
#define PP_NDS_SIGN_ROOT 8u
/* BeginAuthentication seed, the signing root, rsa_crypt's random bytes, and FinishAuthentication's (4 + 3 modulus bytes, the largest accepted modulus being 256 bytes). */
#define PP_NDS_AUTH_ENTROPY (4u + PP_NDS_SIGN_ROOT + PP_NDS_WRAP_ENTROPY + 4u + 3u * 256u)
#define PP_NDS_LOGON_ENTROPY (PP_NDS_LOGIN_ENTROPY + PP_NDS_AUTH_ENTROPY)
#define PP_NDS_CHANGE_ENTROPY (PP_NDS_LOGIN_ENTROPY + PP_NDS_WRAP_ENTROPY)
#define PP_NDS_VERIFY_ENTROPY PP_NDS_WRAP_ENTROPY

/* Service for NDS configuration: the "Preferred Tree" (HKLM\System\CurrentControlSet\Services\VxD\NWREDIR\PreferredNDSTree), the "Default Name Context" (DefaultNameContext, same key)
 * and the preferred server (the Client for NetWare Networks "Preferred server", NWNP32\NetworkProvider\AuthenticatingAgent): netware_config.h. Empty strings: not set. */
struct pp_nds_config { char tree[PP_NDS_TREE_MAX + 1]; char context[PP_NDS_NAME_MAX]; char server[48]; };

/* DSV_GET_SERVER_ADDRESS: the request (version 0, name form 0) and the server's own distinguished name from its reply (counted UTF-16LE with its terminator, then the address list,
 * which is not read). dn is ASCII; a name with any other character, an odd or unterminated length or one over PP_NDS_NAME_MAX is -EPROTO. */
int pp_nds_server_address_message(uint8_t out[8]);
int pp_nds_server_dn_parse(const uint8_t *reply, size_t n, char dn[PP_NDS_NAME_MAX]);
int pp_nds_server_dn(struct pp_ncpc *, char dn[PP_NDS_NAME_MAX], int32_t *nds_code);

/* The SAP name of a tree: upper-case, padded with '_' to 32 characters. -EINVAL for an empty, over-long or non-printable name. And the lookup of the nearest directory server of the tree. */
int pp_nds_sap_tree_name(const char *tree, char out[PP_NDS_TREE_MAX + 1]);
int pp_sap_find_tree(const struct pp_ipx_ops *, const char *tree, unsigned attempts, unsigned timeout_ms, struct pp_sap_server *out);

/* The first context fallback of nds_login_auth: `user` in the context of the server's entry (the server's DN from its first '.' on, appended). -EINVAL when it does not apply. */
int pp_nds_server_context_name(const char *server_dn, const char *user, char out[PP_NDS_NAME_MAX]);

/* NWDSAuthenticateConn on a connection that holds the session of a password login. entropy: PP_NDS_AUTH_ENTROPY bytes. On success the connection is authenticated and, when
 * the server requires signatures (c->sign_wanted), signing has started with a fresh root. 0, -EACCES (refused), -EPROTO (a reply that does not verify), the transport's errors. */
int pp_nds_authenticate(struct pp_ncpc *, const struct pp_nds_session *login, uint32_t server_entry, const uint8_t *entropy, size_t entropy_len, int32_t *nds_code);

struct pp_nds_logon_result {
    struct pp_nds_session session;   /* the user's private key and login data: wipe when done */
    uint32_t user_entry, server_entry;
    char user_dn[PP_NDS_NAME_MAX];   /* the complete name that resolved */
    int grace;                       /* the password has expired and a grace login was used */
    int fell_back;                   /* the user was found in the server's context, not the current one */
};
/* The whole NDS logon of nds_login_auth: complete `user` with cfg's context, find the server's entry, resolve the user (current context first, then the server's), password login,
 * authenticate the connection. entropy: PP_NDS_LOGON_ENTROPY bytes. 0 (with grace set for an expired password), -ENOENT (no such user in either context), -EACCES, -EPROTO,
 * -EINVAL, the transport's. *nds_code is the directory's result of the step that failed. `out` is cleared on a failure. */
int pp_nds_logon(struct pp_ncpc *, const struct pp_nds_config *cfg, const char *user, const char *password, const uint8_t *entropy, size_t entropy_len,
                 struct pp_nds_logon_result *out, int32_t *nds_code);

/* NWDSChangeObjectPassword and NWDSVerifyObjectPassword for the user's entry on a connection (a connection to the server that holds the entry; no authentication needed: the old
 * password is the proof). Neither upper-cases the password. entropy: PP_NDS_CHANGE_ENTROPY / PP_NDS_VERIFY_ENTROPY bytes. 0 (a grace login of the old password still changes it:
 * *grace is set), -EACCES for a wrong old password (NDS -669), -EPROTO, -EINVAL. */
int pp_nds_change_password(struct pp_ncpc *, uint32_t user_entry, uint32_t server_entry, const char *old_password, const char *new_password, const uint8_t *entropy, size_t entropy_len,
                           int *grace, int32_t *nds_code);
int pp_nds_verify_password(struct pp_ncpc *, uint32_t user_entry, uint32_t server_entry, const char *password, const uint8_t *entropy, size_t entropy_len, int32_t *nds_code);
#endif
