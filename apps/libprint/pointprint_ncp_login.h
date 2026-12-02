/* NetWare bindery login for Point and Print: NCP function 23 subfunction 23 "Get Login Key" and 24 "Keyed Object Login", and
 * the password encryption they use. The password never travels: the client proves it with an 8-byte value derived from the
 * 16-byte form the server stores (keyed by the bindery object ID) and the login key of this connection (so a captured proof
 * is useless on the next connection). Wire layouts and call order: ncpfs 2.2.6-9 lib/ncplib.c ncp_get_encryption_key
 * (NCPC_SFN(23,23), an 8-byte reply), ncp_get_bindery_object_id (23/53), ncp_login_encrypted (23/24: 8 proof bytes, object type
 * big-endian, Pascal object name), ncp_login_object (the order get key, get object ID, login; a server that refuses the key
 * request is a plain-text server and is NOT retried with 23/20 here, which would put the password on the wire); the
 * algorithm: pointprint_ncp_login.c. A completion code 0xDF (NWE_PASSWORD_EXPIRED in ncpfs include/ncp/ncplib.h) means the
 * login succeeded with an expired password. Packet signing (ncpsign.c, negotiated after the login when the server requires
 * it) is not implemented: a server that demands signatures refuses the next request. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_NCP_LOGIN_H
#define CIUKI_POINTPRINT_NCP_LOGIN_H
#include <stddef.h>
#include <stdint.h>

#define PP_NCP_SUB_LOGIN_KEY 23u
#define PP_NCP_SUB_KEYED_LOGIN 24u
#define PP_NCP_SUB_KEYED_CHANGE_PASSWORD 75u   /* round c26: "Keyed Change Password" (23/75) */
#define PP_NW_PASSWORD 127u        /* the longest NetWare password */
#define PP_NCP_LOGIN_NAME 47u      /* the longest object name (a bindery name field is 48 bytes with its NUL) */
#define PP_NCP_PASSWORD_EXPIRED 0xdfu

/* shuffle: the 16 bytes a server stores for `buf` (trailing zero bytes ignored), keyed by the 4 bytes `lon`. */
void pp_nw_shuffle(const uint8_t lon[4], const uint8_t *buf, size_t len, uint8_t out[16]);
/* nw_encrypt: the 8 bytes sent for the stored form `buf` and the connection's 8-byte login key. */
void pp_nw_encrypt(const uint8_t key[8], const uint8_t buf[16], uint8_t out[8]);
/* The 16 bytes a server stores for a user's password (upper-cased, shuffled with the object ID, big-endian): the input of the proof and of the
 * packet-signature root. -EINVAL, -ENAMETOOLONG (over 127 characters). */
int pp_nw_password_stored(uint32_t object_id, const char *password, uint8_t stored[16]);
/* The whole proof for a user: the password upper-cased (ASCII), shuffled with the object ID (big-endian) and encrypted with
 * the key. -EINVAL, -ENAMETOOLONG (over 127 characters). The temporaries are wiped. */
int pp_nw_login_proof(uint32_t object_id, const char *password, const uint8_t key[8], uint8_t proof[8]);

/* Request bodies (the bytes after function code 23). Return the body length or -EINVAL / -ENAMETOOLONG / -ENOSPC. The keyed
 * login body holds the proof, never the password. */
int pp_ncp_login_key_body(uint8_t *out, size_t cap);
int pp_ncp_parse_login_key(const uint8_t *reply, size_t n, uint8_t key[8]);   /* -EMSGSIZE under 8 bytes */
int pp_ncp_keyed_login_body(uint8_t *out, size_t cap, uint16_t type, const char *name, uint32_t object_id,
                            const uint8_t key[8], const char *password);
/* The same body from the 16-byte stored form of the password (pp_nw_password_stored) instead of the password: what the per-user credential cache
 * of continuation 21 keeps (apps/libprint/nwcred.h). */
int pp_ncp_keyed_login_body_stored(uint8_t *out, size_t cap, uint16_t type, const char *name,
                                   const uint8_t key[8], const uint8_t stored[16]);
/* Round c26 (Change Other Passwords for a NetWare bindery server): ncpfs 2.2.6-9 lib/ncplib.c ncp_change_login_passwd and lib/nwcrypt.c newpassencrypt (GPL-2.0-or-later; owner decision 2026-10-22).
 * The body of "Keyed Change Password" (the bytes after function code 23): the old stored form encrypted with the connection's login key (8 bytes), the object type (big-endian) and name
 * (Pascal string), a length byte (min(len(new), 63) xor the first two bytes of the old stored form, & 0x7f, | 0x40) and the 16-byte new stored form run through newpassencrypt
 * with the old stored form as the key (two blocks of 8). Neither password travels in the clear and the old one is not recoverable from the body without the login key. Passwords are
 * upper-cased as pp_nw_password_stored does. -EINVAL, -ENAMETOOLONG, -ENOSPC. */
int pp_ncp_change_password_body(uint8_t *out, size_t cap, uint16_t type, const char *name, uint32_t object_id, const uint8_t key[8], const char *old_password, const char *new_password);
/* newpassencrypt of one 8-byte block: `old` (8 bytes, rotated in place and restored by the sixteenth round), `block` (8 bytes) and the result in `out` (may be `block`). */
void pp_nw_new_password_block(uint8_t old[8], const uint8_t block[8], uint8_t out[8]);
#endif
