/* The user's password list at rest (fx-pointprint c23). SPDX-License-Identifier: MIT
 *
 * Windows 98 keeps USERNAME.PWL encrypted with a key derived from the logon password (the cipher is RC4 over MD5-derived keys; Microsoft published no format
 * specification, so byte compatibility is neither possible nor wanted: owner decision 2026-11-28). CiukiOS keeps PWL<uid>.PWL sealed with a key the ACCOUNT
 * service derived from the logon password and handed to the kernel for the session (CIUKI_NETWORK_LOGON_KEY): without that logon the file is unreadable.
 *
 * Construction, only from SHA-256 (src/kernel/lib/sha256.c; RFC 2104 HMAC, NIST SP 800-38A's counter idea with HMAC-SHA-256 as the PRF, and
 * encrypt-then-MAC per Bellare/Namprempre):
 *   enc = HMAC(master, "CiukiOS PWL v2 encrypt"), mac = HMAC(master, "CiukiOS PWL v2 authenticate")  (the master key is never used directly)
 *   keystream block i = HMAC(enc, nonce || be32(i)); ciphertext = plaintext xor keystream
 *   tag = HMAC(mac, magic || uid || count || nonce || ciphertext)
 * File layout (little endian): magic u32 "PWL2", uid u32, count u32, nonce[16], ciphertext[count * entry], tag[32]. */
#ifndef CIUKI_PWL_CRYPT_H
#define CIUKI_PWL_CRYPT_H
#include <stddef.h>
#include <stdint.h>
#define PWL_MAGIC_V1 0x314c5750u /* "PWL1": the plaintext list of the first kernel (read once, rewritten sealed) */
#define PWL_MAGIC_V2 0x324c5750u /* "PWL2" */
#define PWL_KEY_BYTES 32u
#define PWL_NONCE_BYTES 16u
#define PWL_TAG_BYTES 32u
#define PWL_HEADER_BYTES 28u /* magic, uid, count, nonce */
/* Bytes of a sealed file for n bytes of entries. */
#define PWL_SEALED_BYTES(n) ((size_t)PWL_HEADER_BYTES + (size_t)(n) + PWL_TAG_BYTES)
/* Seal count entries of entry_bytes each into out (capacity cap). The caller supplies a fresh random nonce for every file. 0, or -EINVAL / -ENOSPC. */
int pwl_seal(const uint8_t key[PWL_KEY_BYTES], const uint8_t nonce[PWL_NONCE_BYTES], uint32_t uid, uint32_t count, size_t entry_bytes,
             const void *entries, void *out, size_t cap, size_t *out_bytes);
/* Open a sealed file: 0 and the entries (cap bytes at most) when the tag verifies under key for this uid and the length matches count * entry_bytes;
 * -EACCES for a wrong key, another user's file or tampering (nothing is released), -EINVAL for a file that is not a PWL2 file or is malformed. */
int pwl_open(const uint8_t key[PWL_KEY_BYTES], uint32_t uid, size_t entry_bytes, uint32_t max_count, const void *in, size_t in_bytes,
             void *entries, size_t cap, uint32_t *count);
#endif
