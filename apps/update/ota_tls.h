/* SPDX-License-Identifier: MIT
 * fx-updatedist round 2: how the update client reads a TLS failure, shared
 * by ota_native.c and the host test (tests/host/update/ota_test.c). The
 * clock's failures are OTA_CLOCK, which CiukiOS Update words as "check the
 * date and time": the TLS layer refused the clock (CIUKI_TLS_CLOCK: no
 * qualified real-time clock reading after 2026-01-01, so the certificates'
 * validity cannot be checked and the connection is not made), the server's
 * certificate is not valid at that date (BearSSL BR_ERR_X509_EXPIRED,
 * "certificate is expired or not yet valid", which tls.c reports as
 * CIUKI_TLS_DATE), or the verifier had no time (BR_ERR_X509_TIME_UNKNOWN).
 * The expiry check is never skipped: a missing clock is reported, not
 * ignored. Every other failure is OTA_TLS. Source: BearSSL bearssl_x509.h
 * (third_party/bearssl/inc), X.509 status codes 53 and 54. */
#ifndef CIUKI_OTA_TLS_H
#define CIUKI_OTA_TLS_H
#include "ota.h"
#include "../../sdk/netsurf/port/tls.h"

static inline int ota_tls_failure(enum ciuki_tls_error err, int engine)
{
    if (err == CIUKI_TLS_CLOCK || err == CIUKI_TLS_DATE ||
        engine == BR_ERR_X509_EXPIRED || engine == BR_ERR_X509_TIME_UNKNOWN) return -OTA_CLOCK;
    return -OTA_TLS;
}
#endif
