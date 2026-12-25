/* Authenticode verification, authored for CiukiOS from:
 *  - Microsoft, "Windows Authenticode Portable Executable Signature Format" (the PE image hash, the
 *    WIN_CERTIFICATE table, SpcIndirectDataContent) and RFC 2315 (PKCS #7 SignedData, SignerInfo,
 *    authenticated attributes: the signature is over the DER of the attributes with a SET OF tag),
 *  - RFC 5280 (certificate fields, basicConstraints, keyUsage, extendedKeyUsage, UTCTime/GeneralizedTime),
 *  - the algorithm structure of Wine 10.0 dlls/wintrust/softpub.c + dlls/crypt32 (msg.c, chain.c): the
 *    signer is found by issuer+serial, the chain is built from the message's certificates to a root, and a
 *    countersignature (szOID_RSA_counterSign) supplies the signing time. Wine itself is not linked: it needs
 *    the full crypt32/advapi32/bcrypt stack, so this is a bounded implementation like the P5 DLLs.
 * RSA PKCS #1 v1.5 and the hashes are BearSSL 0.6 (MIT). No allocation, no I/O. SPDX-License-Identifier: MIT */
#include "pointprint_trust.h"
#include <bearssl.h>
#include <errno.h>
#include <string.h>

#define MAX_CERTS 16u
#define MAX_CHAIN 8u
#define RSA_MAX_BYTES 512u /* 4096 bit: BearSSL's BR_MAX_RSA_SIZE; larger keys are unsupported, not malformed */

struct der { uint8_t tag; const uint8_t *value; size_t len; const uint8_t *whole; size_t whole_len; };
/* Next element of a definite-length DER/BER sequence. */
static int der_next(const uint8_t **p, const uint8_t *end, struct der *it)
{
    const uint8_t *q = *p;
    if (end - q < 2) return -EPROTO;
    if ((q[0] & 0x1f) == 0x1f) return -ENOTSUP; /* multi-byte tag numbers */
    it->tag = q[0];
    size_t len = q[1], head = 2;
    if (len == 0x80) return -ENOTSUP; /* indefinite length (BER) */
    if (len > 0x80) {
        unsigned n = (unsigned)(len & 0x7f);
        if (n > 4 || (size_t)(end - q) < 2 + n) return -EPROTO;
        len = 0;
        for (unsigned i = 0; i < n; i++) len = (len << 8) | q[2 + i];
        head += n;
        if (n > 1 && !q[2]) return -EPROTO; /* not minimal */
    }
    if (len > (size_t)(end - q) - head) return -EPROTO;
    it->value = q + head; it->len = len; it->whole = q; it->whole_len = head + len;
    *p = q + head + len;
    return 0;
}
/* Walk the children of `parent`; expect(tag) = next child must have this tag. */
struct cur { const uint8_t *p, *end; };
static struct cur children(const struct der *d) { return (struct cur){d->value, d->value + d->len}; }
static int next_tag(struct cur *c, uint8_t tag, struct der *out)
{
    int e = der_next(&c->p, c->end, out);
    if (e) return e;
    return out->tag == tag ? 0 : -EPROTO;
}
static int more(const struct cur *c) { return c->p < c->end; }

/* ---- object identifiers (content bytes) ---- */
#define OID(name, ...) static const uint8_t name[] = {__VA_ARGS__}
OID(oid_signed_data, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x07, 0x02);
OID(oid_spc_indirect, 0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0x37, 0x02, 0x01, 0x04);
OID(oid_content_type, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x09, 0x03);
OID(oid_message_digest, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x09, 0x04);
OID(oid_signing_time, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x09, 0x05);
OID(oid_counter_sign, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x09, 0x06);
OID(oid_rsa, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01);
OID(oid_md5_rsa, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x04);
OID(oid_sha1_rsa, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x05);
OID(oid_sha256_rsa, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b);
OID(oid_sha384_rsa, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0c);
OID(oid_sha512_rsa, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0d);
OID(oid_oiw_md5_rsa, 0x2b, 0x0e, 0x03, 0x02, 0x03);
OID(oid_oiw_sha1_rsa, 0x2b, 0x0e, 0x03, 0x02, 0x1d);
OID(oid_md5, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x02, 0x05);
OID(oid_sha1, 0x2b, 0x0e, 0x03, 0x02, 0x1a);
OID(oid_sha256, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01);
OID(oid_sha384, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x02);
OID(oid_sha512, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x03);
OID(oid_basic, 0x55, 0x1d, 0x13);
OID(oid_key_usage, 0x55, 0x1d, 0x0f);
OID(oid_eku, 0x55, 0x1d, 0x25);
OID(oid_eku_any, 0x55, 0x1d, 0x25, 0x00);
OID(oid_eku_code, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x03);
OID(oid_eku_whql, 0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0x37, 0x0a, 0x03, 0x05);
OID(oid_eku_whql_ext, 0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0x37, 0x0a, 0x03, 0x06);
OID(oid_cn, 0x55, 0x04, 0x03);
OID(oid_eku_timestamp, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x08);
OID(oid_eku_ms_timestamp, 0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0x37, 0x0a, 0x03, 0x02);
#define IS(d, o) ((d).len == sizeof(o) && !memcmp((d).value, (o), sizeof(o)))

/* ---- hashes ---- */
struct halg {
    unsigned id, out;
    const unsigned char *rsa_oid; /* BearSSL: length byte then the OID content, DigestInfo algorithm */
};
static const unsigned char br_md5_oid[] = {0x08, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x02, 0x05};
static const struct halg halg_table[5] = {
    {PP_TRUST_MD5, 16, br_md5_oid},
    {PP_TRUST_SHA1, 20, BR_HASH_OID_SHA1},
    {PP_TRUST_SHA256, 32, BR_HASH_OID_SHA256},
    {PP_TRUST_SHA384, 48, BR_HASH_OID_SHA384},
    {PP_TRUST_SHA512, 64, BR_HASH_OID_SHA512},
};
static const struct halg *halg_by_oid(const struct der *d)
{
    if (IS(*d, oid_md5)) return &halg_table[0];
    if (IS(*d, oid_sha1)) return &halg_table[1];
    if (IS(*d, oid_sha256)) return &halg_table[2];
    if (IS(*d, oid_sha384)) return &halg_table[3];
    if (IS(*d, oid_sha512)) return &halg_table[4];
    return NULL;
}
/* The hash a signature algorithm names; NULL with *plain set for rsaEncryption (hash given elsewhere). */
static const struct halg *halg_of_signature(const struct der *d, int *plain)
{
    struct der alias = *d; *plain = 0;
    if (IS(*d, oid_rsa)) { *plain = 1; return NULL; }
    if (IS(*d, oid_md5_rsa) || IS(*d, oid_oiw_md5_rsa)) { alias.value = oid_md5; alias.len = sizeof(oid_md5); }
    else if (IS(*d, oid_sha1_rsa) || IS(*d, oid_oiw_sha1_rsa)) { alias.value = oid_sha1; alias.len = sizeof(oid_sha1); }
    else if (IS(*d, oid_sha256_rsa)) { alias.value = oid_sha256; alias.len = sizeof(oid_sha256); }
    else if (IS(*d, oid_sha384_rsa)) { alias.value = oid_sha384; alias.len = sizeof(oid_sha384); }
    else if (IS(*d, oid_sha512_rsa)) { alias.value = oid_sha512; alias.len = sizeof(oid_sha512); }
    else return NULL;
    return halg_by_oid(&alias);
}
/* Direct per-hash calls: the vtable's generic function pointers have other types than the functions behind them. */
struct hctx {
    union { br_md5_context md5; br_sha1_context sha1; br_sha256_context sha256; br_sha384_context sha384; br_sha512_context sha512; } c;
    const struct halg *a;
};
static void h_init(struct hctx *h, const struct halg *a)
{
    h->a = a;
    switch (a->id) {
    case PP_TRUST_MD5: br_md5_init(&h->c.md5); break;
    case PP_TRUST_SHA1: br_sha1_init(&h->c.sha1); break;
    case PP_TRUST_SHA256: br_sha256_init(&h->c.sha256); break;
    case PP_TRUST_SHA384: br_sha384_init(&h->c.sha384); break;
    default: br_sha512_init(&h->c.sha512); break;
    }
}
static void h_update(struct hctx *h, const void *p, size_t n)
{
    if (!n) return;
    switch (h->a->id) {
    case PP_TRUST_MD5: br_md5_update(&h->c.md5, p, n); break;
    case PP_TRUST_SHA1: br_sha1_update(&h->c.sha1, p, n); break;
    case PP_TRUST_SHA256: br_sha256_update(&h->c.sha256, p, n); break;
    case PP_TRUST_SHA384: br_sha384_update(&h->c.sha384, p, n); break;
    default: br_sha512_update(&h->c.sha512, p, n); break;
    }
}
static void h_out(struct hctx *h, uint8_t *out)
{
    switch (h->a->id) {
    case PP_TRUST_MD5: br_md5_out(&h->c.md5, out); break;
    case PP_TRUST_SHA1: br_sha1_out(&h->c.sha1, out); break;
    case PP_TRUST_SHA256: br_sha256_out(&h->c.sha256, out); break;
    case PP_TRUST_SHA384: br_sha384_out(&h->c.sha384, out); break;
    default: br_sha512_out(&h->c.sha512, out); break;
    }
}

/* ---- time ---- */
static int64_t days_from_civil(int64_t y, unsigned m, unsigned d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}
static int two(const uint8_t *p, unsigned *v)
{ if (p[0] < '0' || p[0] > '9' || p[1] < '0' || p[1] > '9') return -EPROTO; *v = (unsigned)(p[0] - '0') * 10 + (unsigned)(p[1] - '0'); return 0; }
/* UTCTime YYMMDDHHMM[SS]Z (tag 0x17, 1950-2049) or GeneralizedTime YYYYMMDDHHMM[SS]Z (tag 0x18). */
static int parse_time(const struct der *d, int64_t *out)
{
    const uint8_t *p = d->value; size_t n = d->len; unsigned v[7] = {0}; int64_t year;
    if (d->tag == 0x17) {
        if ((n != 11 && n != 13) || p[n - 1] != 'Z') return -EPROTO;
        if (two(p, &v[0])) return -EPROTO;
        year = v[0] >= 50 ? 1900 + v[0] : 2000 + v[0]; p += 2; n -= 2;
    } else if (d->tag == 0x18) {
        if ((n != 13 && n != 15) || p[n - 1] != 'Z') return -EPROTO;
        if (two(p, &v[0]) || two(p + 2, &v[1])) return -EPROTO;
        year = (int64_t)v[0] * 100 + v[1]; p += 4; n -= 4;
    } else return -EPROTO;
    unsigned mo, da, hh, mi, ss = 0;
    if (two(p, &mo) || two(p + 2, &da) || two(p + 4, &hh) || two(p + 6, &mi)) return -EPROTO;
    if (n == 11 && two(p + 8, &ss)) return -EPROTO;
    if (mo < 1 || mo > 12 || da < 1 || da > 31 || hh > 23 || mi > 59 || ss > 60) return -EPROTO;
    *out = days_from_civil(year, mo, da) * 86400 + (int64_t)hh * 3600 + (int64_t)mi * 60 + ss;
    return 0;
}

/* ---- certificates ---- */
struct cert {
    const uint8_t *der; size_t der_len;
    const uint8_t *tbs; size_t tbs_len;
    const uint8_t *issuer; size_t issuer_len;
    const uint8_t *subject; size_t subject_len;
    const uint8_t *serial; size_t serial_len;
    int64_t not_before, not_after;
    const uint8_t *n; size_t nlen;
    const uint8_t *e; size_t elen;
    struct der sig_alg;     /* the signatureAlgorithm OID */
    const uint8_t *sig; size_t sig_len;
    int has_basic, ca, has_key_usage, key_cert_sign, has_eku, eku_code, eku_timestamp;
    char name[96];
    int rsa;
};
static void name_of(const uint8_t *dn, size_t len, char out[96])
{
    /* The last CN found in the Name (RDNSequence): a printable ASCII subset, else "?" per character. */
    out[0] = 0;
    const uint8_t *np = dn; struct der name_seq;
    if (der_next(&np, dn + len, &name_seq) || name_seq.tag != 0x30) return;
    struct cur c = children(&name_seq); struct der rdn;
    while (more(&c) && !der_next(&c.p, c.end, &rdn)) {
        if (rdn.tag != 0x31) continue;
        struct cur r = children(&rdn); struct der atv;
        while (more(&r) && !der_next(&r.p, r.end, &atv)) {
            struct cur a = children(&atv); struct der oid, val;
            if (atv.tag != 0x30 || der_next(&a.p, a.end, &oid) || der_next(&a.p, a.end, &val)) continue;
            if (oid.tag == 0x06 && IS(oid, oid_cn) && val.len < 95) {
                for (size_t i = 0; i < val.len; i++) out[i] = val.value[i] >= 32 && val.value[i] < 127 ? (char)val.value[i] : '?';
                out[val.len] = 0;
            }
        }
    }
}
static int parse_extensions(const struct der *ext_wrapper, struct cert *c)
{
    /* [3] EXPLICIT SEQUENCE OF Extension { OID, BOOLEAN critical DEFAULT FALSE, OCTET STRING } */
    struct cur w = children(ext_wrapper); struct der seq;
    int e = next_tag(&w, 0x30, &seq); if (e) return e;
    struct cur xs = children(&seq); struct der ext;
    while (more(&xs)) {
        if ((e = der_next(&xs.p, xs.end, &ext)) || ext.tag != 0x30) return e ? e : -EPROTO;
        struct cur x = children(&ext); struct der oid, v;
        if ((e = next_tag(&x, 0x06, &oid))) return e;
        if ((e = der_next(&x.p, x.end, &v))) return e;
        if (v.tag == 0x01 && (e = der_next(&x.p, x.end, &v))) return e;
        if (v.tag != 0x04) return -EPROTO;
        struct cur inner = {v.value, v.value + v.len}; struct der body;
        if (IS(oid, oid_basic)) {
            if ((e = next_tag(&inner, 0x30, &body))) return e;
            struct cur b = children(&body); struct der f;
            c->has_basic = 1; c->ca = 0;
            if (more(&b) && !(e = der_next(&b.p, b.end, &f)) && f.tag == 0x01 && f.len == 1) c->ca = f.value[0] != 0;
        } else if (IS(oid, oid_key_usage)) {
            if ((e = next_tag(&inner, 0x03, &body))) return e;
            c->has_key_usage = 1;
            /* BIT STRING: unused-bits byte, then bits MSB first: keyCertSign is bit 5. */
            c->key_cert_sign = body.len >= 2 && (body.value[1] & 0x04);
        } else if (IS(oid, oid_eku)) {
            if ((e = next_tag(&inner, 0x30, &body))) return e;
            struct cur k = children(&body); struct der purpose;
            c->has_eku = 1;
            while (more(&k) && !(e = der_next(&k.p, k.end, &purpose))) {
                if (purpose.tag != 0x06) return -EPROTO;
                if (IS(purpose, oid_eku_code) || IS(purpose, oid_eku_whql) || IS(purpose, oid_eku_whql_ext) ||
                    IS(purpose, oid_eku_any)) c->eku_code = 1;
                if (IS(purpose, oid_eku_timestamp) || IS(purpose, oid_eku_ms_timestamp) || IS(purpose, oid_eku_any)) c->eku_timestamp = 1;
            }
            if (e) return e;
        }
    }
    return 0;
}
static int strip(const struct der *i, const uint8_t **p, size_t *n)
{
    if (i->tag != 0x02 || !i->len || (i->value[0] & 0x80)) return -EPROTO;
    *p = i->value; *n = i->len;
    while (*n > 1 && !**p) { (*p)++; (*n)--; }
    return 0;
}
static int cert_parse(const uint8_t *der, size_t len, struct cert *c)
{
    memset(c, 0, sizeof(*c));
    const uint8_t *p = der; struct der top;
    int e = der_next(&p, der + len, &top);
    if (e) return e;
    if (top.tag != 0x30 || p != der + len) return -EPROTO;
    c->der = top.whole; c->der_len = top.whole_len;
    struct cur t = children(&top); struct der tbs, alg, sig;
    if ((e = next_tag(&t, 0x30, &tbs)) || (e = next_tag(&t, 0x30, &alg)) || (e = next_tag(&t, 0x03, &sig))) return e;
    if (more(&t) || sig.len < 2 || sig.value[0]) return -EPROTO;
    c->tbs = tbs.whole; c->tbs_len = tbs.whole_len; c->sig = sig.value + 1; c->sig_len = sig.len - 1;
    struct cur ac = children(&alg);
    if ((e = next_tag(&ac, 0x06, &c->sig_alg))) return e;
    struct cur f = children(&tbs); struct der it;
    if ((e = der_next(&f.p, f.end, &it))) return e;
    if (it.tag == 0xa0) { if ((e = der_next(&f.p, f.end, &it))) return e; } /* version */
    if ((e = strip(&it, &c->serial, &c->serial_len)) && it.tag == 0x02 && it.len && (it.value[0] & 0x80)) {
        c->serial = it.value; c->serial_len = it.len; e = 0; /* a negative serial is accepted as the same bytes */
    }
    if (e) return e;
    struct der inner_alg, issuer, validity, subject, spki;
    if ((e = next_tag(&f, 0x30, &inner_alg)) || (e = next_tag(&f, 0x30, &issuer)) || (e = next_tag(&f, 0x30, &validity)) ||
        (e = next_tag(&f, 0x30, &subject)) || (e = next_tag(&f, 0x30, &spki))) return e;
    c->issuer = issuer.whole; c->issuer_len = issuer.whole_len; c->subject = subject.whole; c->subject_len = subject.whole_len;
    struct cur v = children(&validity); struct der nb, na;
    if ((e = der_next(&v.p, v.end, &nb)) || (e = parse_time(&nb, &c->not_before)) ||
        (e = der_next(&v.p, v.end, &na)) || (e = parse_time(&na, &c->not_after))) return e;
    struct cur sp = children(&spki); struct der salg, bits;
    if ((e = next_tag(&sp, 0x30, &salg)) || (e = next_tag(&sp, 0x03, &bits))) return e;
    struct cur sa = children(&salg); struct der soid;
    if ((e = next_tag(&sa, 0x06, &soid))) return e;
    if (IS(soid, oid_rsa) && bits.len > 1 && !bits.value[0]) {
        struct cur kp = {bits.value + 1, bits.value + bits.len}; struct der seq, nn, ee;
        if ((e = next_tag(&kp, 0x30, &seq))) return e;
        struct cur ki = children(&seq);
        if ((e = next_tag(&ki, 0x02, &nn)) || (e = next_tag(&ki, 0x02, &ee)) ||
            (e = strip(&nn, &c->n, &c->nlen)) || (e = strip(&ee, &c->e, &c->elen))) return e;
        if (c->elen > 8 || c->nlen < 12) return -EPROTO;
        c->rsa = c->nlen <= RSA_MAX_BYTES; /* a larger modulus: the certificate parses, its key is unsupported */
    }
    while (more(&f)) {
        if ((e = der_next(&f.p, f.end, &it))) return e;
        if (it.tag == 0xa3 && (e = parse_extensions(&it, c))) return e;
    }
    name_of(c->subject, c->subject_len, c->name);
    return 0;
}
/* 1 verified, 0 not, <0 unsupported/malformed. */
static int rsa_check(const struct cert *key, const uint8_t *sig, size_t sig_len, const struct halg *a, const uint8_t *hash)
{
    if (!key->rsa) return -ENOTSUP;
    if (sig_len == 0 || sig_len > RSA_MAX_BYTES) return 0;
    br_rsa_public_key pk = {(unsigned char *)key->n, key->nlen, (unsigned char *)key->e, key->elen};
    uint8_t got[64];
    if (!br_rsa_i31_pkcs1_vrfy(sig, sig_len, a->rsa_oid, a->out, &pk, got)) return 0;
    return !memcmp(got, hash, a->out);
}
static int cert_signed_by(const struct cert *c, const struct cert *issuer)
{
    int plain; const struct halg *a = halg_of_signature(&c->sig_alg, &plain);
    if (!a) return -ENOTSUP;
    struct hctx h; uint8_t digest[64];
    h_init(&h, a); h_update(&h, c->tbs, c->tbs_len); h_out(&h, digest);
    return rsa_check(issuer, c->sig, c->sig_len, a, digest);
}

int pp_trust_root_name(const struct pp_trust_root *r, char name[96], int *rsa, int *ca)
{
    if (name) name[0] = 0;
    if (!r || !r->der || !name) return -EINVAL;
    struct cert c;
    int e = cert_parse(r->der, r->size, &c);
    if (e) return e;
    memcpy(name, c.name, 96);
    if (rsa) *rsa = c.rsa;
    if (ca) *ca = c.has_basic ? c.ca : -1;
    return 0;
}

/* ---- chain ---- */
struct store {
    struct cert certs[MAX_CERTS]; unsigned count;
    struct cert roots[MAX_CERTS * 8]; unsigned root_count; /* parsed anchors (bounded; extra anchors are ignored) */
};
static int same(const uint8_t *a, size_t an, const uint8_t *b, size_t bn) { return an == bn && !memcmp(a, b, an); }
/* Build and check the chain of `leaf` at time `when`. kind 0: code signing leaf; 1: timestamp leaf.
 * Returns 0 ok (root name copied), or a pp_trust_reason, or -ENOTSUP via *unsupported. */
static int chain_check(const struct store *s, const struct cert *leaf, int64_t when, int kind, char root_name[96], int *unsupported)
{
    const struct cert *cur = leaf;
    if (kind == 0 && leaf->has_eku && !leaf->eku_code) return PP_TRUST_BAD_USAGE;
    if (kind == 1 && leaf->has_eku && !leaf->eku_timestamp && !leaf->eku_code) return PP_TRUST_BAD_USAGE;
    for (unsigned depth = 0; depth < MAX_CHAIN; depth++) {
        if (when < cur->not_before) return PP_TRUST_CERT_NOT_YET_VALID;
        if (when > cur->not_after) return PP_TRUST_CERT_EXPIRED;
        const struct cert *next = NULL; int is_root = 0;
        /* A trust anchor: the certificate itself, or its issuer's certificate in the root store. */
        for (unsigned i = 0; i < s->root_count; i++)
            if (same(s->roots[i].der, s->roots[i].der_len, cur->der, cur->der_len)) {
                memcpy(root_name, cur->name, 96); return 0;
            }
        for (unsigned i = 0; !next && i < s->root_count; i++) {
            const struct cert *r = &s->roots[i];
            if (!same(r->subject, r->subject_len, cur->issuer, cur->issuer_len)) continue;
            int v = cert_signed_by(cur, r);
            if (v < 0) { *unsupported = 1; continue; }
            if (!v) continue;
            if (r->has_basic && !r->ca) return PP_TRUST_BAD_CA;
            next = r; is_root = 1;
        }
        for (unsigned i = 0; !next && i < s->count; i++) {
            const struct cert *r = &s->certs[i];
            if (r == cur || !same(r->subject, r->subject_len, cur->issuer, cur->issuer_len)) continue;
            if (same(r->der, r->der_len, cur->der, cur->der_len)) continue;
            int v = cert_signed_by(cur, r);
            if (v < 0) { *unsupported = 1; continue; }
            if (!v) continue;
            /* An intermediate must be a CA (basicConstraints) and, with keyUsage, allow certificate signing. */
            if (!r->has_basic || !r->ca || (r->has_key_usage && !r->key_cert_sign)) return PP_TRUST_BAD_CA;
            next = r;
        }
        if (!next) return *unsupported ? PP_TRUST_UNSUPPORTED_ALGORITHM : PP_TRUST_UNTRUSTED_ROOT;
        if (is_root) {
            if (when < next->not_before) return PP_TRUST_CERT_NOT_YET_VALID;
            if (when > next->not_after) return PP_TRUST_CERT_EXPIRED;
            memcpy(root_name, next->name, 96); return 0;
        }
        cur = next;
    }
    return PP_TRUST_UNTRUSTED_ROOT;
}

/* ---- PKCS #7 ---- */
struct signer {
    struct der issuer; struct der serial; const struct halg *alg; int plain;
    struct der attrs;            /* [0] IMPLICIT authenticated attributes (whole TLV), tag 0 if absent */
    int has_attrs;
    struct der sig_alg, sig;     /* digestEncryptionAlgorithm OID, encryptedDigest */
    struct der unauth;           /* [1] unauthenticated attributes, tag 0 if absent */
    int has_unauth;
};
static int parse_signer(const struct der *si, struct signer *s)
{
    memset(s, 0, sizeof(*s));
    struct cur c = children(si); struct der version, ias, dalg, it, ealg;
    int e = next_tag(&c, 0x02, &version);
    if (!e) e = next_tag(&c, 0x30, &ias);
    if (e) return e;
    struct cur ic = children(&ias);
    if ((e = next_tag(&ic, 0x30, &s->issuer)) || (e = next_tag(&ic, 0x02, &s->serial))) return e;
    if ((e = next_tag(&c, 0x30, &dalg))) return e;
    struct cur dc = children(&dalg); struct der doid;
    if ((e = next_tag(&dc, 0x06, &doid))) return e;
    s->alg = halg_by_oid(&doid);
    if ((e = der_next(&c.p, c.end, &it))) return e;
    if (it.tag == 0xa0) { s->attrs = it; s->has_attrs = 1; if ((e = der_next(&c.p, c.end, &ealg))) return e; } else ealg = it;
    if (ealg.tag != 0x30) return -EPROTO;
    struct cur ec = children(&ealg);
    if ((e = next_tag(&ec, 0x06, &s->sig_alg))) return e;
    if ((e = next_tag(&c, 0x04, &s->sig))) return e;
    if (more(&c)) {
        if ((e = der_next(&c.p, c.end, &it))) return e;
        if (it.tag != 0xa1 || more(&c)) return -EPROTO;
        s->unauth = it; s->has_unauth = 1;
    }
    return 0;
}
/* The attribute `oid` of an attribute set (its first value), or -ENOENT. */
static int find_attr(const struct der *set, const uint8_t *oid, size_t oid_len, struct der *value)
{
    struct cur c = children(set); struct der attr;
    while (more(&c)) {
        int e = der_next(&c.p, c.end, &attr);
        if (e || attr.tag != 0x30) return e ? e : -EPROTO;
        struct cur a = children(&attr); struct der o, vs;
        if ((e = next_tag(&a, 0x06, &o)) || (e = next_tag(&a, 0x31, &vs))) return e;
        if (o.len == oid_len && !memcmp(o.value, oid, oid_len)) {
            struct cur v = children(&vs);
            return der_next(&v.p, v.end, value);
        }
    }
    return -ENOENT;
}
/* Verify one SignerInfo's signature (authenticated attributes), with the leaf found in the store.
 * content/content_len: the bytes whose digest must equal the messageDigest attribute (NULL: sig_over is
 * the encryptedDigest of the signer being countersigned). */
static int signer_leaf(const struct store *s, const struct signer *si, const struct cert **leaf)
{
    for (unsigned i = 0; i < s->count; i++) {
        const struct cert *c = &s->certs[i];
        if (!same(c->issuer, c->issuer_len, si->issuer.whole, si->issuer.whole_len)) continue;
        size_t sn = si->serial.len; const uint8_t *sp = si->serial.value;
        while (sn > 1 && !*sp) { sp++; sn--; }
        size_t cn = c->serial_len; const uint8_t *cp = c->serial;
        while (cn > 1 && !*cp) { cp++; cn--; }
        if (same(sp, sn, cp, cn)) { *leaf = c; return 0; }
    }
    return -ENOENT;
}
static int check_signer(const struct store *s, const struct signer *si, const uint8_t *content, size_t content_len,
                        const struct cert **leaf, enum pp_trust_reason *reason, struct der *signing_time, int content_type_required)
{
    if (!si->alg || !si->has_attrs) { *reason = !si->alg ? PP_TRUST_UNSUPPORTED_ALGORITHM : PP_TRUST_MALFORMED_SIGNATURE; return -EPROTO; }
    int plain; const struct halg *named = halg_of_signature(&si->sig_alg, &plain);
    if (!plain && (!named || named->id != si->alg->id)) { *reason = PP_TRUST_UNSUPPORTED_ALGORITHM; return -EPROTO; }
    /* contentType attribute (when present) names SpcIndirectDataContent for the signed image; a countersignature
     * carries none (RFC 2315: required in a signer's attributes only when content is signed). */
    struct der ct;
    if (content_type_required && (find_attr(&si->attrs, oid_content_type, sizeof(oid_content_type), &ct) || ct.tag != 0x06 ||
        ct.len != sizeof(oid_spc_indirect) || memcmp(ct.value, oid_spc_indirect, ct.len))) {
        *reason = PP_TRUST_MALFORMED_SIGNATURE; return -EPROTO;
    }
    /* messageDigest attribute = digest of the content. */
    struct der md;
    if (find_attr(&si->attrs, oid_message_digest, sizeof(oid_message_digest), &md) || md.tag != 0x04) {
        *reason = PP_TRUST_MALFORMED_SIGNATURE; return -EPROTO;
    }
    struct hctx h; uint8_t digest[64];
    h_init(&h, si->alg); h_update(&h, content, content_len); h_out(&h, digest);
    if (md.len != si->alg->out || memcmp(md.value, digest, md.len)) { *reason = PP_TRUST_DIGEST_MISMATCH; return -EPROTO; }
    if (signing_time) {
        signing_time->tag = 0;
        struct der t;
        if (!find_attr(&si->attrs, oid_signing_time, sizeof(oid_signing_time), &t)) *signing_time = t;
    }
    if (signer_leaf(s, si, leaf)) { *reason = PP_TRUST_SIGNER_NOT_FOUND; return -EPROTO; }
    /* The signature is over the DER of the attributes with the SET OF tag (RFC 2315 9.3). */
    h_init(&h, si->alg);
    uint8_t set_tag = 0x31;
    h_update(&h, &set_tag, 1); h_update(&h, si->attrs.whole + 1, si->attrs.whole_len - 1); h_out(&h, digest);
    int v = rsa_check(*leaf, si->sig.value, si->sig.len, si->alg, digest);
    if (v < 0) { *reason = PP_TRUST_UNSUPPORTED_ALGORITHM; return -EPROTO; }
    if (!v) { *reason = PP_TRUST_BAD_SIGNATURE; return -EPROTO; }
    return 0;
}

/* ---- PE ---- */
static unsigned le16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
struct section { uint32_t raw, size; };
static int pe_hash(const uint8_t *img, size_t size, const struct halg *a, uint8_t *out, uint32_t cert_off, uint32_t cert_size,
                   size_t checksum_off, size_t dir_off, uint32_t headers, unsigned nsec, size_t sect_off)
{
    struct hctx h; h_init(&h, a);
    if (checksum_off > dir_off || dir_off + 8 > headers || headers > size) return -EPROTO;
    h_update(&h, img, checksum_off);
    h_update(&h, img + checksum_off + 4, dir_off - (checksum_off + 4));
    h_update(&h, img + dir_off + 8, headers - (dir_off + 8));
    size_t summed = headers;
    /* Sections in ascending PointerToRawData, skipping empty ones. */
    struct section secs[96]; unsigned n = 0;
    if (nsec > 96) return -EPROTO;
    for (unsigned i = 0; i < nsec; i++) {
        const uint8_t *e = img + sect_off + 40u * i;
        uint32_t raw = le32(e + 20), len = le32(e + 16);
        if (!len) continue;
        if (raw > size || len > size - raw) return -EPROTO;
        unsigned j = n++;
        while (j && secs[j - 1].raw > raw) { secs[j] = secs[j - 1]; j--; }
        secs[j] = (struct section){raw, len};
    }
    for (unsigned i = 0; i < n; i++) {
        if (secs[i].raw < summed) return -EPROTO; /* overlapping sections are not hashable unambiguously */
        h_update(&h, img + secs[i].raw, secs[i].size);
        summed = secs[i].raw + secs[i].size;
    }
    /* Trailing data outside the certificate table. */
    if (size > summed) {
        if ((uint64_t)cert_size > size - summed) return -EPROTO;
        size_t extra = size - cert_size - summed;
        if (cert_off >= summed && cert_off - summed < extra + 1) {
            /* The table sits inside the trailing area: hash what precedes it and what follows it. */
            size_t before = cert_off - summed;
            h_update(&h, img + summed, before);
            size_t after_start = (size_t)cert_off + cert_size;
            if (after_start < size) h_update(&h, img + after_start, size - after_start);
        } else h_update(&h, img + summed, extra);
    }
    h_out(&h, out);
    return 0;
}

int pp_trust_pe(const uint8_t *img, size_t size, const struct pp_trust_root *roots, size_t root_count,
                int64_t now, struct pp_trust_result *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!img || (root_count && !roots)) return -EINVAL;
    if (size < 0x40 || img[0] != 'M' || img[1] != 'Z') return -EINVAL;
    uint32_t pe = le32(img + 0x3c);
    if (pe > size || size - pe < 24 || memcmp(img + pe, "PE\0\0", 4)) return -EINVAL;
    unsigned nsec = le16(img + pe + 6), optsize = le16(img + pe + 20);
    size_t opt = (size_t)pe + 24;
    if (optsize < 96 || size - opt < optsize) return -EINVAL;
    unsigned magic = le16(img + opt);
    size_t dirs;
    if (magic == 0x10b) dirs = opt + 96; else if (magic == 0x20b) dirs = opt + 112; else return -EINVAL;
    if (optsize < dirs - opt) { out->reason = PP_TRUST_NO_SIGNATURE; out->signature = PP_UNSIGNED; return 0; }
    if (optsize < dirs - opt + 8 * 5 || le32(img + dirs - 4) < 5) {
        out->reason = PP_TRUST_NO_SIGNATURE; out->signature = PP_UNSIGNED; return 0; /* no security directory slot */
    }
    size_t dir_off = dirs + 4 * 8, checksum_off = opt + 64;
    uint32_t cert_off = le32(img + dir_off), cert_size = le32(img + dir_off + 4), headers = le32(img + opt + 60);
    if (!cert_off && !cert_size) { out->reason = PP_TRUST_NO_SIGNATURE; out->signature = PP_UNSIGNED; return 0; }
#define FAIL(sig, why) do { out->signature = (sig); out->reason = (why); return 0; } while (0)
    if (cert_size < 8 || cert_off > size || cert_size > size - cert_off || (cert_off & 7))
        FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_PE);
    if (size - opt < optsize || (size_t)opt + optsize + 40u * nsec > size) FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_PE);
    const uint8_t *wc = img + cert_off;
    uint32_t wlen = le32(wc);
    if (wlen < 8 || wlen > cert_size || le16(wc + 4) != 0x0200 || le16(wc + 6) != 0x0002)
        FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_SIGNATURE);

    /* ContentInfo { signedData, [0] SignedData }. */
    const uint8_t *p = wc + 8, *end = wc + wlen; struct der ci, oid, wrap, sd;
    int e = der_next(&p, end, &ci);
    if (e == -ENOTSUP) FAIL(PP_UNVERIFIED, PP_TRUST_UNSUPPORTED_ENCODING);
    if (e || ci.tag != 0x30) FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_SIGNATURE);
    /* Trailing zero padding of the table entry is allowed. */
    for (const uint8_t *z = p; z < end; z++) if (*z) FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_SIGNATURE);
    struct cur c = children(&ci);
    if ((e = next_tag(&c, 0x06, &oid)) || !IS(oid, oid_signed_data) || (e = next_tag(&c, 0xa0, &wrap)))
        FAIL(e == -ENOTSUP ? PP_UNVERIFIED : PP_INVALID_SIGNATURE, e == -ENOTSUP ? PP_TRUST_UNSUPPORTED_ENCODING : PP_TRUST_MALFORMED_SIGNATURE);
    struct cur wc2 = children(&wrap);
    if ((e = next_tag(&wc2, 0x30, &sd))) FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_SIGNATURE);
    struct cur s = children(&sd); struct der version, algs, content, certs = {0}, signers = {0}, it;
    int have_certs = 0;
    if ((e = next_tag(&s, 0x02, &version)) || (e = next_tag(&s, 0x31, &algs)) || (e = next_tag(&s, 0x30, &content)))
        FAIL(e == -ENOTSUP ? PP_UNVERIFIED : PP_INVALID_SIGNATURE, e == -ENOTSUP ? PP_TRUST_UNSUPPORTED_ENCODING : PP_TRUST_MALFORMED_SIGNATURE);
    for (;;) {
        if (!more(&s)) FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_SIGNATURE);
        if ((e = der_next(&s.p, s.end, &it))) FAIL(e == -ENOTSUP ? PP_UNVERIFIED : PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_SIGNATURE);
        if (it.tag == 0xa0) { certs = it; have_certs = 1; continue; }
        if (it.tag == 0xa1) continue; /* CRLs are not consulted */
        if (it.tag == 0x31) { signers = it; break; }
        FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_SIGNATURE);
    }
    if (more(&s) || !have_certs) FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_SIGNATURE);

    /* The signed content: SpcIndirectDataContent { SpcAttributeTypeAndOptionalValue, DigestInfo }. */
    struct cur cc = children(&content); struct der coid, cwrap, spc;
    if ((e = next_tag(&cc, 0x06, &coid)) || !IS(coid, oid_spc_indirect) || (e = next_tag(&cc, 0xa0, &cwrap)))
        FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_SIGNATURE);
    struct cur sc = children(&cwrap);
    if ((e = next_tag(&sc, 0x30, &spc))) FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_SIGNATURE);
    struct cur si = children(&spc); struct der data, di;
    if ((e = next_tag(&si, 0x30, &data)) || (e = next_tag(&si, 0x30, &di))) FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_SIGNATURE);
    struct cur dc = children(&di); struct der dalg, ddigest, doid;
    if ((e = next_tag(&dc, 0x30, &dalg)) || (e = next_tag(&dc, 0x04, &ddigest))) FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_SIGNATURE);
    struct cur da = children(&dalg);
    if ((e = next_tag(&da, 0x06, &doid))) FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_SIGNATURE);
    const struct halg *image_alg = halg_by_oid(&doid);
    if (!image_alg) FAIL(PP_UNVERIFIED, PP_TRUST_UNSUPPORTED_ALGORITHM);
    out->digest = image_alg->id;
    if (ddigest.len != image_alg->out) FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_SIGNATURE);

    /* Certificates of the message. */
    static struct store store; /* single-threaded verifier state; see pp_trust_pe's serialization in the broker */
    memset(&store, 0, sizeof(store));
    struct cur cs = children(&certs); struct der cd;
    while (more(&cs)) {
        if ((e = der_next(&cs.p, cs.end, &cd)) || cd.tag != 0x30) FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_SIGNATURE);
        if (store.count == MAX_CERTS) FAIL(PP_UNVERIFIED, PP_TRUST_UNSUPPORTED_ENCODING);
        if (cert_parse(cd.whole, cd.whole_len, &store.certs[store.count])) FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_SIGNATURE);
        store.count++;
    }
    for (size_t i = 0; i < root_count && store.root_count < sizeof(store.roots) / sizeof(store.roots[0]); i++)
        if (!cert_parse(roots[i].der, roots[i].size, &store.roots[store.root_count])) store.root_count++;

    /* The image hash. */
    uint8_t image_hash[64];
    if (pe_hash(img, size, image_alg, image_hash, cert_off, cert_size, checksum_off, dir_off, headers, nsec, opt + optsize))
        FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_PE);
    if (memcmp(image_hash, ddigest.value, image_alg->out)) FAIL(PP_INVALID_SIGNATURE, PP_TRUST_DIGEST_MISMATCH);

    /* Exactly one SignerInfo. */
    struct cur sg = children(&signers); struct der sinfo; struct signer signer;
    if ((e = next_tag(&sg, 0x30, &sinfo)) || more(&sg)) FAIL(PP_UNVERIFIED, PP_TRUST_UNSUPPORTED_ENCODING);
    if (parse_signer(&sinfo, &signer)) FAIL(PP_INVALID_SIGNATURE, PP_TRUST_MALFORMED_SIGNATURE);
    /* The signed content's digest: the contents octets of the SpcIndirectDataContent SEQUENCE (no header). */
    const struct cert *leaf = NULL; enum pp_trust_reason reason = PP_TRUST_OK; struct der stime;
    if (check_signer(&store, &signer, spc.value, spc.len, &leaf, &reason, &stime, 1)) {
        FAIL(reason == PP_TRUST_UNSUPPORTED_ALGORITHM ? PP_UNVERIFIED : PP_INVALID_SIGNATURE, reason);
    }
    if (!leaf->rsa) FAIL(PP_UNVERIFIED, PP_TRUST_UNSUPPORTED_ALGORITHM);
    memcpy(out->signer, leaf->name, sizeof(out->signer));

    /* A countersignature (timestamp), when valid, fixes the validity time. */
    int64_t when = now;
    if (signer.has_unauth) {
        struct cur ua = children(&signer.unauth); struct der attr;
        while (more(&ua) && !der_next(&ua.p, ua.end, &attr)) {
            struct cur a = children(&attr); struct der o, vs;
            if (attr.tag != 0x30 || next_tag(&a, 0x06, &o) || !IS(o, oid_counter_sign) || next_tag(&a, 0x31, &vs)) continue;
            struct cur vc = children(&vs); struct der cinfo; struct signer cs_signer;
            if (der_next(&vc.p, vc.end, &cinfo) || cinfo.tag != 0x30 || parse_signer(&cinfo, &cs_signer)) continue;
            const struct cert *ts_leaf = NULL; enum pp_trust_reason ts_reason; struct der ts_time;
            if (check_signer(&store, &cs_signer, signer.sig.value, signer.sig.len, &ts_leaf, &ts_reason, &ts_time, 0)) continue;
            int64_t signed_at;
            if (!ts_time.tag || parse_time(&ts_time, &signed_at)) continue;
            char root[96]; int unsupported = 0;
            if (chain_check(&store, ts_leaf, signed_at, 1, root, &unsupported)) continue;
            when = signed_at; out->signing_time = signed_at; out->timestamped = 1;
            break;
        }
    }
    char root_name[96] = {0}; int unsupported = 0;
    int r = chain_check(&store, leaf, when, 0, root_name, &unsupported);
    if (r) FAIL(r == PP_TRUST_UNSUPPORTED_ALGORITHM ? PP_UNVERIFIED : PP_INVALID_SIGNATURE, (enum pp_trust_reason)r);
    memcpy(out->root, root_name, sizeof(out->root));
    out->signature = PP_VERIFIED; out->reason = PP_TRUST_OK;
    return 0;
}

/* ---- whole package ---- */
#include <stdlib.h>
static int ends_with(const char *s, const char *suffix)
{
    size_t n = strlen(s), k = strlen(suffix);
    if (n < k) return 0;
    for (size_t i = 0; i < k; i++) {
        char a = s[n - k + i]; if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (a != suffix[i]) return 0;
    }
    return 1;
}
int pp_trust_package_check(const struct pp_package *pkg, const struct pp_trust_root *roots, size_t root_count,
                           int64_t now, struct pp_trust_package *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!pkg || (root_count && !roots)) return -EINVAL;
    struct pp_metadata *m = calloc(1, sizeof(*m)); struct pp_manifest *mf = calloc(1, sizeof(*mf));
    if (!m || !mf) { free(m); free(mf); return -ENOMEM; }
    int e = pp_package_records(pkg, m, mf);
    int unsupported = 0, invalid = 0;
    for (unsigned i = 0; !e && i < m->count && i < PP_FILES; i++) {
        if (ends_with(m->files[i].name, ".cat")) { out->catalogs++; continue; }
        /* Code files: the driver and configuration modules and anything with a module extension. Documents, INF,
         * help and data files are never signed by themselves and do not decide the state. */
        int code = !strcmp(m->files[i].name, m->driver) || !strcmp(m->files[i].name, m->config);
        static const char *const ext[] = {".dll", ".drv", ".exe", ".vxd", ".386", ".sys", ".ocx", ".cpl"};
        for (unsigned k = 0; !code && k < sizeof(ext) / sizeof(ext[0]); k++) code = ends_with(m->files[i].name, ext[k]);
        uint32_t size = mf->files[i].bytes;
        if (size < 0x40) { if (code) out->unsigned_files++; continue; }
        uint8_t *image = malloc(size);
        if (!image) { e = -ENOMEM; break; }
        for (uint32_t off = 0; off < size;) {
            int got = pp_package_read(pkg, i, off, image + off, size - off > 32768 ? 32768 : size - off);
            if (got <= 0) { e = got ? got : -EIO; break; }
            off += (uint32_t)got;
        }
        struct pp_trust_result r;
        if (!e) e = pp_trust_pe(image, size, roots, root_count, now, &r);
        free(image);
        if (e == -EINVAL) { e = 0; if (code) out->unsigned_files++; continue; } /* a Win16 NE module cannot carry Authenticode */
        if (e) break;
        out->pe_files++;
        if (r.signature == PP_VERIFIED) {
            out->verified_files++;
            if (!out->signer[0]) memcpy(out->signer, r.signer, sizeof(out->signer));
        } else if (r.signature == PP_UNSIGNED) out->unsigned_files++;
        else if (r.signature == PP_INVALID_SIGNATURE) {
            if (!invalid) { invalid = 1; out->reason = r.reason; out->first_bad = i; }
        } else if (!unsupported) { unsupported = 1; if (!invalid) { out->reason = r.reason; out->first_bad = i; } }
    }
    free(m); free(mf);
    if (e) { memset(out, 0, sizeof(*out)); return e; }
    if (invalid) out->signature = PP_INVALID_SIGNATURE;
    else if (unsupported || out->catalogs) { out->signature = PP_UNVERIFIED; if (!unsupported) out->reason = PP_TRUST_UNSUPPORTED_ALGORITHM; }
    else if (out->pe_files && out->verified_files == out->pe_files && !out->unsigned_files) out->signature = PP_VERIFIED;
    else out->signature = PP_UNSIGNED;
    return 0;
}
