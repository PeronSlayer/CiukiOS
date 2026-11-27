/* fx-ota: package signature verification with BearSSL 0.6 (third_party/
 * bearssl, MIT): ECDSA over P-256 with SHA-256, DER-encoded signature
 * (br_ecdsa_i31_vrfy_asn1 on br_ec_p256_m31; bearssl_ec.h). The signed
 * message is the manifest text; the kernel hashes it with its own SHA-256
 * (lib/sha256.c, FIPS 180-4). The sources compiled into the kernel are the
 * list in lib/bearssl/build.py. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/update.h>
#include <ciuki/update_key.h>
#include <ciuki/sha256.h>
#include "fs_port.h"
#include <bearssl_ec.h>

int update_verify_signature_key(const uint8_t *manifest, size_t n, const uint8_t *sig, size_t sig_len,
                                const uint8_t *q, size_t qlen)
{
    if (!manifest || !n || !sig || !sig_len || sig_len > UPDATE_SIGNATURE_MAX || !q || qlen != CIUKI_UPDATE_KEY_BYTES || q[0] != 0x04)
        return -FS_EINVAL;
    uint8_t digest[32];
    sha256(manifest, n, digest);
    br_ec_public_key pk = { .curve = BR_EC_secp256r1, .q = (unsigned char *)q, .qlen = qlen };
    return br_ecdsa_i31_vrfy_asn1(&br_ec_p256_m31, digest, sizeof(digest), &pk, sig, sig_len) == 1 ? 0 : -FS_EILSEQ;
}
int update_verify_signature(const uint8_t *manifest, size_t n, const uint8_t *sig, size_t sig_len)
{
    return update_verify_signature_key(manifest, n, sig, sig_len, ciuki_update_public_key, CIUKI_UPDATE_KEY_BYTES);
}
