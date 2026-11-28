/* NetWare NCP packet signatures for Point and Print (continuation 20): the size and signature negotiation (NCP function 0x61), the
 * signature root derived at login, the 8-byte signature appended to each request and the check of each reply. A server that
 * "requires" signatures (signature level 3 of Novell's servers) refuses every later request of an unsigned connection.
 * Facts, all from ncpfs 2.2.6-9 (https://sources.debian.org/data/main/n/ncpfs/2.2.6-9/, GPL, notice in docs/licenses/ncpfs-2.2.6-9-NOTICES.txt):
 *   lib/ncpsign.c   nwsign (a modified MD4 transform of a 16-byte state over a 64-byte block, little-endian words, three rounds with the
 *                   constants 0 / 0x5a827999 / 0x6ed9eba1 and the third-round order 0,2,1,3), sign_init (24 login bytes = the 16-byte stored
 *                   password form and the 8-byte login key, then "Authorized NetWare Client", zero padded to 64, hashed from the fixed
 *                   initial state; the first 8 bytes of the hash are the root), __sign_packet and sign_verify_reply (a block of the root,
 *                   the little-endian total length, then the first 52 bytes of the packet after the six-byte header, zero padded; the
 *                   running 16-byte "last" value is replaced by the hash of every signed request, a reply is checked against the
 *                   current value without changing it; the signature is the first 8 bytes);
 *   lib/ncplib.c    do_ncp_call (a request is signed once, its retransmissions carry the same signature; the signature follows the
 *                   request, the reply's last 8 bytes are the signature; total length = bytes of the packet before the signature,
 *                   header included; the slot-release reply is not checked), ncp_negotiate_size_and_options (function 0x61: size, big-endian,
 *                   plus 8 when signing; one options byte, bit 1 = signatures; reply: size at offset 0, options at offset 4, at least 5 bytes),
 *                   ncp_renegotiate_siglevel (level 1: ask without, ask with when the server's answer has the bit; a server that still disagrees is
 *                   a conflict), ncp_negotiate_buffersize (function 0x21, no signatures), NCP_DEFAULT_BUFSIZE 1024, ncp_login_encrypted
 *                   (sign_init over the shuffled password and the login key, started after a successful or expired login), ncp_sign_stop (a no-op:
 *                   the signature state survives the logout).
 * Not verified against a real NetWare server (no capture in the repository: owner material 4). SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_NCP_SIGN_H
#define CIUKI_POINTPRINT_NCP_SIGN_H
#include <stddef.h>
#include <stdint.h>

#define PP_NCP_NEGOTIATE 0x61u        /* the NCP function "negotiate buffer size and signature options" */
#define PP_NCP_NEGOTIATE_LEGACY 0x21u /* "negotiate buffer size" of servers that lack it */
#define PP_NCP_BUFFER 1024u           /* NCP_DEFAULT_BUFSIZE */
#define PP_NCP_SIGN_OPTION 2u         /* bit 1 of the options byte */
#define PP_NCP_SIGN_LEN 8u

struct pp_ncp_sign { uint8_t root[8], last[16]; };

/* The signing hash: the 16-byte `state` over the 64-byte `block`. */
void pp_nw_sign_hash(const uint8_t state[16], const uint8_t block[64], uint8_t out[16]);
/* sign_init: the 8-byte root of 16 stored-password bytes and the 8 login key bytes. */
void pp_nw_sign_root(const uint8_t stored[16], const uint8_t key[8], uint8_t root[8]);
/* Starts a connection's signing (the running value takes the fixed initial state). */
void pp_ncp_sign_start(struct pp_ncp_sign *, const uint8_t root[8]);
/* The signature of a request whose packet after the six-byte header is `packet` (`size` bytes, function code first); `total` is the
 * request's whole length before the signature (header included). Updates the running value. */
void pp_ncp_sign_request(struct pp_ncp_sign *, const uint8_t *packet, size_t size, uint32_t total, uint8_t sig[PP_NCP_SIGN_LEN]);
/* 0 when `sig` is the signature of a reply (the packet after its six-byte header, `total` bytes before the signature); the running value is not changed. */
int pp_ncp_sign_verify(const struct pp_ncp_sign *, const uint8_t *packet, size_t size, uint32_t total, const uint8_t sig[PP_NCP_SIGN_LEN]);

/* Request body of function 0x61 (after the function code): size (+8 when `sign`), options. Returns the length or -EINVAL / -ENOSPC. */
int pp_ncp_negotiate_body(uint8_t *out, size_t cap, unsigned size, int sign);
/* The reply: the negotiated size (the requested one when the server answers 0 or more) and the options byte. -EMSGSIZE under 5 bytes. */
int pp_ncp_parse_negotiate(const uint8_t *reply, size_t n, unsigned requested, unsigned *size, unsigned *options);
#endif
