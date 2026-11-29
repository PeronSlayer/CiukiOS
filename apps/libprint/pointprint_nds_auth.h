/* SPDX-License-Identifier: GPL-2.0-or-later
 * fx-pointprint continuation 23: NDS authentication, the RSA exchange of Novell Directory Services as ncpfs 2.2.6-9 (GPL-2.0-or-later; owner decision 2026-10-22, all
 * licences allowed) implements it in lib/ndslib.c (nds_beginauth2, gen_auth_data, NWDSAuthenticateConn), lib/ndscrypt.c
 * (the two hashes and the block cipher, tables included) and lib/nwnet.c (__NWDSBeginAuthenticationV0,
 * __NWDSFinishAuthenticationV0); the verbs are DSV_BEGIN_AUTHENTICATION 59 and DSV_FINISH_AUTHENTICATION 60 (include/ncp/nwnet.h.in).
 * The big-number arithmetic is BearSSL's i31 core (third_party/bearssl, MIT) instead of ncpfs' PGP-derived mpilib; the layouts, the hashes and the order of operations are ncpfs'.
 *
 * What is here: the primitives; the key blobs ("1 0 0 0 3 0 1 0" header, tagged chunks NN/EN/PN/QN/DP/DQ/CR/MA, little-endian numbers); the client side of the authentication exchange
 * (verify the server's proof of its private key, build the Guillou-Quisquater style proof of the user's private key). What is not: the login that turns the password into the user's private
 * key (__NWDSGetPrivateKey: BeginLogin/FinishLogin with the RSA-wrapped password proof of rsa_crypt2), reading the "Public Key" attributes (an NDS read, attribute syntax decoding), the
 * user's distinguished name from the directory, packet signing, and linking this into the print worker; the callers supply those inputs (see docs/design/printing-point-and-print.md,
 * "Continuation 23"). */
#ifndef CIUKI_LIBPRINT_NDS_AUTH_H
#define CIUKI_LIBPRINT_NDS_AUTH_H
#include <stddef.h>
#include <stdint.h>

#define PP_NDS_VERB_BEGIN_LOGIN 57u
#define PP_NDS_VERB_FINISH_LOGIN 58u
#define PP_NDS_VERB_BEGIN_AUTH 59u
#define PP_NDS_VERB_FINISH_AUTH 60u
#define PP_NDS_KEY_MAX_BYTES 600u           /* a key blob: NDS keys are 512 to 1024 bits; the largest this code accepts is 2048-bit moduli with their chunks */
#define PP_NDS_AUTH_MAX_MODULUS 256u        /* bytes: 2048 bits */

/* ---- primitives (lib/ndscrypt.c) ---- */
/* nwhash1: the 8-bit hash with a hashlen-byte state; the caller zeroes the state first (nwhash1init) and may call it repeatedly. */
void pp_nds_hash1(uint8_t *hash, unsigned hashlen, const uint8_t *data, size_t n);
/* nwhash2: the 16-byte digest over a 0x42-byte state: init, block (any number of times), end; the digest is state[0..15]. */
#define PP_NDS_HASH2_STATE 0x42u
void pp_nds_hash2_init(uint8_t state[PP_NDS_HASH2_STATE]);
void pp_nds_hash2_block(uint8_t state[PP_NDS_HASH2_STATE], const uint8_t *data, size_t n);
void pp_nds_hash2_end(uint8_t state[PP_NDS_HASH2_STATE]);
/* nwencryptblock / nwdecryptblock: the 64-bit block cipher in a chain with a zero start value (block i encrypts plaintext_i xor ciphertext_(i-1)); only whole 8-byte blocks are
 * processed; in and out may be the same buffer. */
void pp_nds_encrypt_blocks(const uint8_t key[8], const uint8_t *in, size_t n, uint8_t *out);
void pp_nds_decrypt_blocks(const uint8_t key[8], const uint8_t *in, size_t n, uint8_t *out);

/* ---- key blobs ---- */
struct pp_nds_key { const uint8_t *chunks; size_t len; const uint8_t *blob; size_t blob_len; };
/* 0, or -EPROTO when the header is not 1,0,0,0,3,0,1,0 or the length does not fit in n bytes. */
int pp_nds_key_parse(const uint8_t *blob, size_t n, struct pp_nds_key *out);
/* A chunk by its two-letter tag: its data and length (the two length bytes are added, as ncpfs does). -ENOENT when absent. */
int pp_nds_key_chunk(const struct pp_nds_key *k, const char tag[2], const uint8_t **data, size_t *len);
/* The "MA" check: the chunk equals the 8-byte nwhash1 of the blob from byte 10 over length-20 bytes. 1 when it matches. */
int pp_nds_key_check(const uint8_t *blob, size_t n);
/* ncpfs' bit count of a little-endian number (it counts base-4 digits of the top byte, not bits; kept because the block sizes derive from it). */
int pp_nds_countbits(const uint8_t *buf, int n);

/* ---- RSA over key blobs ---- */
/* out = in ^ EN mod NN for the public key blob, little-endian, in and out of `bytes` bytes (modexpkey). 0, -EPROTO (bad key), -EINVAL (in does not fit or is not below the modulus). */
int pp_nds_rsa_public(const uint8_t *key_blob, size_t key_len, const uint8_t *in, uint8_t *out, size_t bytes);

/* ---- the authentication exchange (nds_beginauth2, gen_auth_data, __NWDSFinishAuthenticationV0) ---- */
/* BeginAuthentication request body: version 0, the entry id (big endian on the wire), the 4-byte seed. 12 bytes. */
int pp_nds_begin_auth_message(uint32_t object_id, const uint8_t seed[4], uint8_t out[12]);
/* Verify the BeginAuthentication reply with the server's public key: the 4-byte authentication id, then the server's signed structure (checked with the public key, two hashes
 * and the seed echoed under the session key). 0 and authid, -EPROTO for any structural or cryptographic mismatch. ncpfs accepts the final block when either the hash or the seed
 * matches; so does this. */
int pp_nds_begin_auth_parse(const uint8_t *reply, size_t n, const uint8_t *server_key, size_t server_key_len, const uint8_t seed[4], uint8_t authid[4]);
/* The FinishAuthentication request body for the user's keys. login_name is the user's distinguished name as the directory returns it (UTF-16LE with its terminator), logindata
 * the 8 bytes of the login, rnd the entropy (4 + 3 * modulus bytes + 4 bytes). Returns the length or a negative errno. */
int pp_nds_finish_auth_message(const uint8_t *user_public, size_t user_public_len, const uint8_t *user_private, size_t user_private_len, const uint8_t authid[4],
                               const uint8_t logindata[8], const uint8_t *login_name, size_t login_name_len, const uint8_t *rnd, size_t rnd_len, uint8_t *out, size_t cap);
/* The same with the signature key of a signing connection (c25): `signbuf` is what ncpfs' NWDSAuthenticateConn puts in front of the identity when the connection signs (SIGNATURES, conn->sign_wanted):
 * the 8-byte signing root wrapped for the server with rsa_crypt (pp_nds_wrap), or empty (NULL, 0). */
int pp_nds_finish_auth_message_sk(const uint8_t *user_public, size_t user_public_len, const uint8_t *user_private, size_t user_private_len, const uint8_t authid[4],
                                  const uint8_t logindata[8], const uint8_t *login_name, size_t login_name_len, const uint8_t *rnd, size_t rnd_len,
                                  const uint8_t *signbuf, size_t signbuf_len, uint8_t *out, size_t cap);
/* Bytes of entropy pp_nds_finish_auth_message wants for a modulus of that many bytes (0 on a bad key). */
size_t pp_nds_finish_auth_entropy(const uint8_t *user_public, size_t user_public_len);
#endif
