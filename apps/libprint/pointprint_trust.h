/* Authenticode (PKCS #7 / SpcIndirectDataContent) verification of PE images for Point and Print.
 * Bounded CiukiOS implementation over BearSSL 0.6 RSA and hashes; algorithm and policy references:
 * printing-point-and-print.md, "Continuation 16: Authenticode". No allocation, no I/O, no execution.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_TRUST_H
#define CIUKI_POINTPRINT_TRUST_H
#include "pointprint.h"
#include "pointprint_package.h"

/* A trust anchor: one DER certificate. Anchors are trusted by identity (their own signature is not checked),
 * as in a Windows root store. The default table is pp_trust_default_roots(). */
struct pp_trust_root {
    const uint8_t *der;
    size_t size;
};
enum pp_trust_reason {
    PP_TRUST_OK = 0,
    PP_TRUST_NO_SIGNATURE,        /* PE without a certificate table: PP_UNSIGNED */
    PP_TRUST_MALFORMED_PE,        /* the certificate table does not describe bytes inside a valid PE */
    PP_TRUST_MALFORMED_SIGNATURE, /* WIN_CERTIFICATE / PKCS #7 / certificate structure is not valid */
    PP_TRUST_UNSUPPORTED_ENCODING,/* BER indefinite lengths, tag numbers above 30 */
    PP_TRUST_UNSUPPORTED_ALGORITHM, /* digest/signature/key algorithm outside the supported set */
    PP_TRUST_DIGEST_MISMATCH,     /* the PE (or the signed attributes) hash differs from the signed digest */
    PP_TRUST_BAD_SIGNATURE,       /* an RSA signature does not verify */
    PP_TRUST_SIGNER_NOT_FOUND,    /* the signer's certificate is not in the message */
    PP_TRUST_UNTRUSTED_ROOT,      /* no chain to a trust anchor */
    PP_TRUST_CERT_EXPIRED,
    PP_TRUST_CERT_NOT_YET_VALID,
    PP_TRUST_BAD_USAGE,           /* the signer certificate is not for code signing */
    PP_TRUST_BAD_CA               /* an issuer is not a CA that may sign certificates */
};
struct pp_trust_result {
    enum pp_signature signature;  /* PP_UNSIGNED, PP_VERIFIED, PP_INVALID_SIGNATURE or PP_UNVERIFIED */
    enum pp_trust_reason reason;
    char signer[96];              /* the signer certificate's common name (printable ASCII), or empty */
    char root[96];                /* the trust anchor's common name when the chain was built */
    int64_t signing_time;         /* UTC seconds of the verified timestamp, else 0 */
    unsigned timestamped;         /* 1 when a valid countersignature fixed the validity time */
    unsigned digest;              /* PP_TRUST_MD5/SHA1/SHA256/SHA384/SHA512 of the image hash */
};
enum { PP_TRUST_MD5 = 1, PP_TRUST_SHA1 = 2, PP_TRUST_SHA256 = 3, PP_TRUST_SHA384 = 4, PP_TRUST_SHA512 = 5 };

/* Verify the Authenticode signature of one PE image (PE32 or PE32+). `now` is the UTC time against which
 * certificate validity is judged, unless a valid countersignature (the Authenticode timestamp) names an
 * earlier signing time inside the chain's validity: then that time is used, as WinVerifyTrust does for a
 * timestamped signature. The result is only a statement about these bytes: nothing is installed or executed.
 * Returns 0 with *out filled for every well-posed input (a missing or invalid signature is a result, not an
 * error); -EINVAL when the image is not a PE or arguments are NULL. *out is cleared first. */
int pp_trust_pe(const uint8_t *image, size_t size, const struct pp_trust_root *roots, size_t root_count,
                int64_t now, struct pp_trust_result *out);
/* The signature state of a whole staged package, as the policy table of printing-point-and-print.md uses it:
 *   - every PE image is verified with pp_trust_pe; a code file (driver/config module or .dll/.drv/.exe/.vxd/.386/.sys/
 *     .ocx/.cpl) that is not a PE (a Win16 NE driver) cannot carry an Authenticode signature and counts as unsigned;
 *     documents, INF, help and data files are ignored;
 *   - any PE with an invalid signature: PP_INVALID_SIGNATURE (reason of that file);
 *   - a catalog (.cat) in the package, or a signature in an unsupported form: PP_UNVERIFIED, because the Windows
 *     catalog (signed hash list) verifier is not implemented: "never report Signed without successful verification";
 *   - every PE verified and no unsigned file that could have been signed: PP_VERIFIED;
 *   - otherwise PP_UNSIGNED (including a package whose files are all NE drivers).
 * files_pe/files_signed count the inspected images. Reads each file through pp_package_read. */
struct pp_trust_package {
    enum pp_signature signature;
    enum pp_trust_reason reason;
    unsigned pe_files, verified_files, unsigned_files, catalogs;
    unsigned first_bad;           /* index of the first file that decided an INVALID/UNVERIFIED outcome */
    char signer[96];
};
int pp_trust_package_check(const struct pp_package *, const struct pp_trust_root *roots, size_t root_count,
                           int64_t now, struct pp_trust_package *out);
/* Parse one anchor as the verifier does: 0 and its subject common name (empty when it has none), or -EPROTO /
 * -ENOTSUP when the verifier would skip it. For diagnostics and tests. */
int pp_trust_root_name(const struct pp_trust_root *, char name[96], int *rsa, int *ca);
/* The period roots (see third_party/pointprint-roots/README.md). */
const struct pp_trust_root *pp_trust_default_roots(size_t *count);
#endif
