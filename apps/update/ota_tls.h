/* SPDX-License-Identifier: MIT
 * fx-updatedist: how the update client reads a TLS failure, shared by
 * ota_native.c and the host test (tests/host/update/ota_test.c).
 * Round 2: the TLS layer refused the clock (CIUKI_TLS_CLOCK: no qualified
 * real-time clock reading after 2026-01-01, so the certificates' validity
 * cannot be checked and the connection is not made) or the verifier had no
 * time (BR_ERR_X509_TIME_UNKNOWN): OTA_CLOCK, which CiukiOS Update words as
 * "check the date and time". The expiry check is never skipped: a missing
 * clock is reported, not ignored. Every failure other than a date is OTA_TLS.
 * Round 3 (review finding 5): a certificate outside its validity at this
 * computer's date (BearSSL BR_ERR_X509_EXPIRED, "certificate is expired or
 * not yet valid", which tls.c reports as CIUKI_TLS_DATE) is OTA_CLOCK only
 * when the client's own check of the date shows that this computer's clock
 * is wrong: the clock is before a moment known to have passed (the issue
 * time of the last signed feed this computer accepted, never before
 * 2026-01-01), or before the notBefore of the certificate the server
 * presented (a server does not present a certificate before its issue).
 * Otherwise the server's certificate is at fault (it expired, or another
 * certificate of its chain did): OTA_CERTIFICATE, with its own message and
 * the ordinary hourly retry. A clock running ahead past the certificate's
 * notAfter cannot be told from an expired certificate without another time
 * source; the OTA_CERTIFICATE text also says to correct a wrong date.
 * Sources: BearSSL bearssl_x509.h (third_party/bearssl/inc), X.509 status
 * codes 53 and 54; RFC 5280 4.1.2.5 (Validity: UTCTime YYMMDDHHMMSSZ, years
 * 50-99 are 19xx, GeneralizedTime YYYYMMDDHHMMSSZ from 2050). */
#ifndef CIUKI_OTA_TLS_H
#define CIUKI_OTA_TLS_H
#include "ota.h"
#include "../../sdk/netsurf/port/tls.h"

/* 2026-01-01T00:00:00Z: the earliest date the TLS layer accepts (tls.c ciuki_tls_clock). */
#define OTA_TLS_EARLIEST 1767225600LL

static inline bool ota_tls_date_failure(enum ciuki_tls_error err, int engine)
{ return err == CIUKI_TLS_DATE || engine == BR_ERR_X509_EXPIRED; }
/* The first reading, before the date check: a date failure counts as the
 * server's certificate until ota_tls_date finds the clock wrong. */
static inline int ota_tls_failure(enum ciuki_tls_error err, int engine)
{
    if (err == CIUKI_TLS_CLOCK || engine == BR_ERR_X509_TIME_UNKNOWN) return -OTA_CLOCK;
    if (ota_tls_date_failure(err, engine)) return -OTA_CERTIFICATE;
    return -OTA_TLS;
}

/* ---- the certificate's validity (RFC 5280 4.1.2.5), bounded DER walk ---- */
static inline bool ota_der(const unsigned char **p, size_t *n, unsigned tag, const unsigned char **value, size_t *bytes)
{
    if (*n < 2 || (*p)[0] != tag) return false;
    size_t at = 2, len = (*p)[1];
    if (len & 0x80u) {
        unsigned k = (unsigned)(len & 0x7fu);
        if (!k || k > 4 || *n < 2u + k) return false;
        len = 0;
        for (unsigned i = 0; i < k; i++) len = (len << 8) | (*p)[2 + i];
        at += k;
    }
    if (len > *n - at) return false;
    *value = *p + at; *bytes = len;
    *p += at + len; *n -= at + len;
    return true;
}
static inline bool ota_der_time(const unsigned char *p, size_t n, unsigned tag, int64_t *out)
{
    unsigned digits = tag == 0x17 ? 12u : tag == 0x18 ? 14u : 0u;
    if (!digits || n != digits + 1u || p[digits] != 'Z') return false;
    unsigned v[7] = {0}, k = 0;
    for (unsigned i = 0; i < digits; i++) if (p[i] < '0' || p[i] > '9') return false;
    int64_t year;
    if (tag == 0x17) { year = (p[0] - '0') * 10 + (p[1] - '0'); year += year >= 50 ? 1900 : 2000; k = 2; }
    else { year = (p[0] - '0') * 1000 + (p[1] - '0') * 100 + (p[2] - '0') * 10 + (p[3] - '0'); k = 4; }
    for (unsigned f = 0; f < 5; f++, k += 2) v[f] = (unsigned)((p[k] - '0') * 10 + (p[k + 1] - '0'));
    if (v[0] < 1 || v[0] > 12 || v[1] < 1 || v[1] > 31 || v[2] > 23 || v[3] > 59 || v[4] > 60) return false;
    *out = update_feed_days(year, v[0], v[1]) * 86400 + (int64_t)v[2] * 3600 + (int64_t)v[3] * 60 + v[4];
    return true;
}
/* notBefore and notAfter of a DER certificate, as UTC seconds. */
static inline bool ota_x509_validity(const unsigned char *der, size_t n, int64_t *not_before, int64_t *not_after)
{
    const unsigned char *cert, *tbs, *v; size_t cn, tn, vn;
    if (!der || !ota_der(&der, &n, 0x30, &cert, &cn) || !ota_der(&cert, &cn, 0x30, &tbs, &tn)) return false;
    if (tn && tbs[0] == 0xa0 && !ota_der(&tbs, &tn, 0xa0, &v, &vn)) return false;     /* [0] version */
    if (!ota_der(&tbs, &tn, 0x02, &v, &vn) || !ota_der(&tbs, &tn, 0x30, &v, &vn) ||       /* serial, signature */
        !ota_der(&tbs, &tn, 0x30, &v, &vn)) return false;                                  /* issuer */
    const unsigned char *validity; size_t vl;
    if (!ota_der(&tbs, &tn, 0x30, &validity, &vl) || vl < 2) return false;
    unsigned t0 = validity[0];
    if (!ota_der(&validity, &vl, t0, &v, &vn) || !ota_der_time(v, vn, t0, not_before)) return false;
    unsigned t1 = vl ? validity[0] : 0;
    if (!ota_der(&validity, &vl, t1, &v, &vn) || !ota_der_time(v, vn, t1, not_after) || vl) return false;
    return true;
}
/* The client's own check of the date after a certificate date failure:
 * now (this computer's UTC seconds), known (a moment known to have passed:
 * the last accepted feed's issue time, or 0), leaf (the server's first
 * certificate, NULL when not received). -OTA_CLOCK or -OTA_CERTIFICATE. */
static inline int ota_tls_date(int64_t now, int64_t known, const unsigned char *leaf, size_t bytes)
{
    int64_t not_before = 0, not_after = 0;
    if (now < OTA_TLS_EARLIEST || now < known) return -OTA_CLOCK;
    if (leaf && ota_x509_validity(leaf, bytes, &not_before, &not_after) && now < not_before) return -OTA_CLOCK;
    return -OTA_CERTIFICATE;
}
#endif
