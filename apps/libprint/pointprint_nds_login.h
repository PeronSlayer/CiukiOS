/* SPDX-License-Identifier: GPL-2.0-or-later
 * fx-pointprint continuation 24: the NDS password login and the attribute reads the authentication needs. ncpfs 2.2.6-9 (GPL-2.0-or-later; owner decision 2026-10-22, all licences
 * allowed) is the source of the layouts and of the order of operations: lib/ndslib.c (__NWEncryptWithSK, rsa_crypt2, __NWDSGetPrivateKey, get_public_key, nds_read_pk),
 * lib/ds/setkeys.c (nds_login, __NWDSHashPasswordUpper), lib/nwnet.c (__NWDSBeginLoginV0, __NWDSFinishLoginV2, __NWDSGetObjectDNUnicode, NWDSGetDSIRaw),
 * lib/ds/dsread.c (__NWDSReadV1), lib/ncplib.c (ncp_send_nds_frag: an NDS result of -1..-255 is the NCP error 0x89xx; -223 is NWE_PASSWORD_EXPIRED, a grace login).
 * The hashes, the block cipher and the RSA arithmetic are pointprint_nds_auth.[ch]; the password shuffle is pointprint_ncp_login.[ch] (the bindery one: ncpfs uses one
 * shuffle for both).
 *
 * The login: BeginLogin (verb 57) gives the "pseudo" object ID the password is shuffled with and a 4-byte seed; the client wraps its proof (the seed encrypted with the
 * shuffled password, plus 1024 random bytes) with the server's public key (rsa_crypt2) and sends it with FinishLogin (verb 58); the server answers with the user's
 * private key, sealed twice (once for this exchange, once with the password), and 8 bytes of login data. Wrong passwords are refused by the server (-669); a reply
 * that does not decrypt, check and parse step by step is -EPROTO. The attribute read is DSV_READ version 1 for one attribute of an entry ("Public Key", an octet
 * string: the key blob follows a header whose length the value carries).
 *
 * Entropy is passed in by the caller (the print worker takes it from the kernel pool): PP_NDS_LOGIN_ENTROPY bytes for a login. The functions never block and never
 * allocate more than the bounded buffers named here; secrets are wiped. */
#ifndef CIUKI_LIBPRINT_NDS_LOGIN_H
#define CIUKI_LIBPRINT_NDS_LOGIN_H
#include "pointprint_nds.h"
#include "pointprint_nds_auth.h"
#include <stddef.h>
#include <stdint.h>

#define PP_NDS_VERB_READ_ENTRY_INFO 2u
#define PP_NDS_VERB_READ 3u
#define PP_NDS_ERR_PASSWORD_EXPIRED (-223)   /* ncpfs NWE_PASSWORD_EXPIRED (NWE_SERVER_ERROR | 0xDF): the login worked, grace logins remain */
#define PP_NDS_SYNTAX_OCTET_STRING 9u
#define PP_NDS_DSI_ENTRY_DN 0x00002000u
#define PP_NDS_NO_MORE_ITERATIONS 0xffffffffu
#define PP_NDS_SK_MAX(n) ((size_t)(n) + 12u + 8u + 5u)   /* bytes pp_nds_encrypt_sk writes for n input bytes (at most) */
#define PP_NDS_WRAP_MAX 1200u                            /* the most pp_nds_wrap takes (the login proof is 1064 bytes) */
#define PP_NDS_WRAP_ENTROPY 33u                          /* rsa_crypt2: 28 key bytes and 5 filler bytes */
#define PP_NDS_LOGIN_RANDOM (4u + 1024u)                 /* the login proof: 4 + 1024 random bytes */
#define PP_NDS_LOGIN_ENTROPY (PP_NDS_LOGIN_RANDOM + PP_NDS_WRAP_ENTROPY)
#define PP_NDS_LOGIN_MESSAGE_MAX 1300u                   /* a FinishLogin request body */
#define PP_NDS_LOGIN_REPLY_MAX 1600u                     /* the largest FinishLogin reply this code accepts (a 2048-bit key is 600 bytes, sealed twice) */
#define PP_NDS_READ_REPLY_MAX 4096u

/* __NWEncryptWithSK: the data is padded (filler 1..8 bytes, each holding the filler count), a 5-byte nwhash1 follows, the whole is encrypted with the 8-byte hash of ten
 * passes of nwhash1 over hashsrc, and a 12-byte header (1, 1, 6, encrypted length, plain length) is put in front. 0 and *olen, -EINVAL, -ENOSPC. */
int pp_nds_encrypt_sk(const uint8_t *hashsrc, size_t hashlen, const uint8_t *in, size_t n, uint8_t *out, size_t cap, size_t *olen);

/* rsa_crypt2: the wrapped form of `in` for the server whose public key blob is given: a fixed 8-byte head, the length, a fixed 16-byte head, the 56-byte block
 * (11, 28 random bytes, filler, two hashes, 5 random bytes) raised to the server's exponent, the length of the data, and the data encrypted with the 28 random bytes
 * (pp_nds_encrypt_sk). rnd is PP_NDS_WRAP_ENTROPY random bytes. 0 and *olen, -EPROTO (bad key), -EINVAL, -ENOSPC. */
int pp_nds_wrap(const uint8_t *server_key, size_t server_key_len, const uint8_t *in, size_t n, const uint8_t rnd[PP_NDS_WRAP_ENTROPY], uint8_t *out, size_t cap, size_t *olen);

/* The 16-byte hash of a password as NDS login uses it: the password upper-cased (login only; the password-change verbs do not) and shuffled with the pseudo object ID
 * the server gave in BeginLogin. 0, -EINVAL, -ENAMETOOLONG. */
int pp_nds_password_hash(uint32_t pseudo_id, const char *password, int upper, uint8_t out[16]);

/* BeginLogin (verb 57): version 0 and the entry ID (big endian on the wire), 8 bytes; the reply is the pseudo ID (big endian) and the 4-byte seed. */
int pp_nds_begin_login_message(uint32_t object_id, uint8_t out[8]);
int pp_nds_begin_login_parse(const uint8_t *reply, size_t n, uint32_t *pseudo_id, uint8_t seed[4]);

/* What the client keeps between FinishLogin's request and its reply. */
struct pp_nds_login {
    uint8_t pwd[16];                 /* the password hash */
    uint8_t proof[PP_NDS_SK_MAX(4)]; /* crypt1strc: the seed encrypted with the password hash (28 bytes) */
    size_t proof_len;
    uint8_t random[PP_NDS_LOGIN_RANDOM];
};
/* FinishLogin (verb 58) request body for the entry: version 2, flags (0 when the login data is wanted, 1 when not), the entry ID, the wrapped proof. entropy is
 * PP_NDS_LOGIN_ENTROPY bytes. Returns the length, or -EINVAL, -EPROTO (bad server key), -ENOSPC. st is cleared on failure. */
int pp_nds_finish_login_message(struct pp_nds_login *st, const uint8_t *server_key, size_t server_key_len, uint32_t object_id, const uint8_t pwd[16], const uint8_t seed[4],
                                int want_logindata, const uint8_t *entropy, size_t entropy_len, uint8_t *out, size_t cap);
/* The FinishLogin reply: the 8 bytes of login data, then the length-prefixed sealed key. Opens both layers (the exchange's, then the password's), checks each hash and
 * the echo of the random bytes, and returns the user's private key blob in key (with its "1 0 0 0 3 0 1 0" header) and its length. A key that does not check is -EPROTO. */
int pp_nds_finish_login_parse(const struct pp_nds_login *st, const uint8_t *reply, size_t n, uint8_t logindata[8], uint8_t *key, size_t key_cap, size_t *key_len);

/* The public key inside a "Public Key" attribute value (get_public_key): the key blob starts at 0x1a + the 16-bit length at byte 10; its MA chunk is checked. 0 and the
 * location of the blob (blob_len includes the 10-byte header), -EPROTO. */
int pp_nds_public_key_find(const uint8_t *value, size_t n, const uint8_t **blob, size_t *blob_len);

/* DSV_READ version 1 for one attribute of an entry, values only, typeless names: the request body. Attribute names are ASCII here (schema names). Returns the length. */
int pp_nds_read_attr_message(uint32_t entry_id, const char *attribute, uint8_t *out, size_t cap);
/* Its reply: 8 bytes (iteration handle, info type), the attribute count, then per attribute its syntax, name and values. Returns the first value of the one octet-string
 * attribute with the given name: 0 and its place in the reply, -EPROTO for a different shape. */
int pp_nds_read_attr_parse_octets(const uint8_t *reply, size_t n, const char *attribute, const uint8_t **value, size_t *value_len);

/* DSV_READ_ENTRY_INFO (verb 2) for the distinguished name of an entry: the request body (16 bytes), and the reply parsed to the name as UTF-16LE with its terminator
 * (`name` receives it; the length is returned), the login identity of FinishAuthentication. */
int pp_nds_entry_dn_message(uint32_t entry_id, uint8_t out[16]);
int pp_nds_entry_dn_parse(const uint8_t *reply, size_t n, uint8_t *name, size_t cap);

/* ---- on a connection ---- */
struct pp_nds_session {
    uint8_t private_key[PP_NDS_KEY_MAX_BYTES];
    size_t private_len;
    uint8_t logindata[8];
    uint32_t user_entry;
    int grace;                       /* the password has expired and a grace login was used */
};
/* Read the "Public Key" attribute of an entry and return its key blob (copied into key). */
int pp_nds_read_public_key(struct pp_ncpc *, uint32_t entry_id, uint8_t *key, size_t key_cap, size_t *key_len, int32_t *nds_code);
/* The whole login: BeginLogin on the user's entry, the server's public key from its entry, FinishLogin. entropy is PP_NDS_LOGIN_ENTROPY bytes. 0; -EACCES for a refused
 * password (NDS -669 and its kin); -EPROTO for a reply that does not verify; *nds_code is the directory's result of the step that failed. The password is wiped
 * from every internal buffer. */
int pp_nds_login(struct pp_ncpc *, uint32_t user_entry, uint32_t server_entry, const char *password, const uint8_t *entropy, size_t entropy_len, struct pp_nds_session *out,
                 int32_t *nds_code);
/* The user's distinguished name (UTF-16LE with terminator) from the directory. */
int pp_nds_entry_dn(struct pp_ncpc *, uint32_t entry_id, uint8_t *name, size_t cap, int32_t *nds_code);
#endif
