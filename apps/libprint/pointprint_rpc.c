/* MS-RPRN opnums 1/11/29 and MS-RPCE connection-oriented NDR32.
 * Original bounded encoder/decoder; no generated/vendor implementation.
 * SPDX-License-Identifier: MIT */
#include "pointprint_rpc.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define FRAGMENT 4280u
#define STUB_BYTES (PP_METADATA_BYTES + 1024u)
struct rpc {
    const struct pp_rpc_io *io;
    unsigned call, fragment, broken;
    uint8_t *pdu, *stub;
};
static unsigned u16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }
static uint32_t u32(const uint8_t *p) { return u16(p) | (uint32_t)u16(p + 2) << 16; }
static void w16(uint8_t *p, unsigned n) { p[0] = (uint8_t)n; p[1] = (uint8_t)(n >> 8); }
static void w32(uint8_t *p, uint32_t n) { w16(p, n); w16(p + 2, n >> 16); }
static int error(uint32_t code)
{
    switch (code) {
    case 0: return 0;
    case 5: return -EACCES;
    case 2: case 1801: case 1797: return -ENOENT;
    case 50: case 124: case 0x1c010002: case 0x1c010003: return -EOPNOTSUPP;
    case 122: return -ENOBUFS;
    case 8: case 14: return -ENOMEM;
    case 1460: return -ETIMEDOUT;
    default: return -EIO;
    }
}
static int malformed(struct rpc *r) { r->broken = 1; return -EPROTO; }
static int transfer(struct rpc *r, void *v, unsigned n, int writing)
{
    uint8_t *p = v;
    while (n) {
        int e = r->io->poll(r->io->ctx);
        if (e) { r->broken = 1; return e; }
        int got = writing ? r->io->write(r->io->ctx, p, n) : r->io->read(r->io->ctx, p, n);
        if (got <= 0 || (unsigned)got > n) {
            r->broken = 1;
            return got < 0 ? got : got ? -EPROTO : -ECONNRESET;
        }
        p += got; n -= (unsigned)got;
    }
    return 0;
}
static void header(struct rpc *r, unsigned type, unsigned flags, unsigned n)
{
    memset(r->pdu, 0, 24);
    r->pdu[0] = 5; r->pdu[2] = (uint8_t)type; r->pdu[3] = (uint8_t)flags; r->pdu[4] = 0x10;
    w16(r->pdu + 8, n); w32(r->pdu + 12, r->call);
}
static int receive(struct rpc *r, unsigned *bytes)
{
    int e = transfer(r, r->pdu, 16, 0);
    if (e) return e;
    const uint8_t *p = r->pdu;
    unsigned n = u16(p + 8);
    if (p[0] != 5 || p[1] || memcmp(p + 4, "\x10\0\0\0", 4) ||
        u16(p + 10) || u32(p + 12) != r->call || n < 16 || n > FRAGMENT) return malformed(r);
    e = transfer(r, r->pdu + 16, n - 16, 0);
    if (!e) *bytes = n;
    return e;
}
static const uint8_t ndr[20] = {
    0x04,0x5d,0x88,0x8a,0xeb,0x1c,0xc9,0x11,0x9f,0xe8,0x08,0,0x2b,0x10,0x48,0x60,2,0,0,0
};
static int bind_pipe(struct rpc *r)
{
    static const uint8_t spoolss[20] = {
        0x78,0x56,0x34,0x12,0x34,0x12,0xcd,0xab,0xef,0,1,0x23,0x45,0x67,0x89,0xab,1,0,0,0
    };
    r->call = 1;
    header(r, 11, 3, 72);
    w16(r->pdu + 16, FRAGMENT); w16(r->pdu + 18, FRAGMENT);
    memset(r->pdu + 24, 0, 48); r->pdu[24] = 1; r->pdu[30] = 1;
    memcpy(r->pdu + 32, spoolss, 20); memcpy(r->pdu + 52, ndr, 20);
    int e = transfer(r, r->pdu, 72, 1);
    unsigned n = 0;
    if (!e) e = receive(r, &n);
    if (e) return e;
    const uint8_t *p = r->pdu;
    if (p[2] == 13 && p[3] == 3 && n >= 18) { r->broken = 1; return -EOPNOTSUPP; }
    if (p[2] != 12 || p[3] != 3 || n < 30) return malformed(r);
    unsigned address = u16(p + 24);
    if (address > n - 26 || (address && p[25 + address])) return malformed(r);
    unsigned at = (26 + address + 3) & ~3u;
    if (at > n || n - at != 28 || p[at] != 1) return malformed(r);
    if (u16(p + at + 4)) { r->broken = 1; return -EOPNOTSUPP; }
    if (u16(p + at + 6) || memcmp(p + at + 8, ndr, 20)) return malformed(r);
    /* The peer's max_recv limits requests; its max_xmit is also required
     * to fit the receive bound we proposed. Neither comes from alloc_hint. */
    unsigned send = u16(p + 18), recv = u16(p + 16);
    if (send < 128 || recv < 128 || recv > FRAGMENT) return malformed(r);
    r->fragment = send < FRAGMENT ? send : FRAGMENT;
    return 0;
}
static int call(struct rpc *r, unsigned opnum, unsigned size, unsigned *returned)
{
    r->call++;
    for (unsigned at = 0; at < size;) {
        unsigned n = size - at;
        if (n > r->fragment - 24) n = r->fragment - 24;
        header(r, 0, (at ? 0 : 1) | (at + n == size ? 2 : 0), 24 + n);
        w32(r->pdu + 16, size - at); w16(r->pdu + 22, opnum);
        memcpy(r->pdu + 24, r->stub + at, n);
        int e = transfer(r, r->pdu, 24 + n, 1);
        if (e) return e;
        at += n;
    }
    unsigned total = 0;
    for (unsigned fragment = 0; fragment < 1024; fragment++) {
        unsigned n = 0;
        int e = receive(r, &n);
        if (e) return e;
        const uint8_t *p = r->pdu;
        if (p[2] == 3 && !fragment && n == 32 && (p[3] == 3 || p[3] == 0x23) && !u16(p + 20))
            return error(u32(p + 24)) ? error(u32(p + 24)) : malformed(r);
        if (p[2] != 2 || n <= 24 || (p[3] & ~3u) || !!(p[3] & 1) != !fragment ||
            u16(p + 20) || p[22] || p[23] || n - 24 > STUB_BYTES - total) return malformed(r);
        /* alloc_hint is advisory, not an allocation size or proof of length. */
        memcpy(r->stub + total, p + 24, n - 24); total += n - 24;
        if (p[3] & 2) { *returned = total; return 0; }
    }
    return malformed(r);
}
/* NDR32 unique conformant-varying UTF-16 string; no locale conversion. */
static unsigned string(uint8_t *p, const char *s)
{
    unsigned n = (unsigned)strlen(s) + 1;
    w32(p, 0x20000); w32(p + 4, n); w32(p + 8, 0); w32(p + 12, n);
    for (unsigned i = 0; i < n; i++) w16(p + 16 + 2 * i, (unsigned char)s[i]);
    unsigned bytes = (16 + n * 2 + 3) & ~3u;
    memset(p + 16 + n * 2, 0, bytes - 16 - n * 2);
    return bytes;
}
static int open_printer(struct rpc *r, const char *unc, uint8_t handle[20])
{
    unsigned n = string(r->stub, unc);
    memset(r->stub + n, 0, 16); w32(r->stub + n + 12, 8); /* PRINTER_ACCESS_USE */
    unsigned got = 0;
    int e = call(r, 1, n + 16, &got);
    if (e) return e;
    if (got != 24) return malformed(r);
    e = error(u32(r->stub + 20));
    if (!e) {
        static const uint8_t zero[20] = {0};
        if (!memcmp(r->stub, zero, 20)) return malformed(r);
        memcpy(handle, r->stub, 20);
    }
    return e;
}
static int printer_model(const uint8_t *p, unsigned n, struct pp_metadata *out)
{
    if (n < 84) return -EPROTO;
    unsigned off = u32(p + 16), limit = n;
    if (off < 84 || off >= n || (off & 1)) return -EPROTO;
    for (unsigned i = 0; i <= 48; i += 4) {
        unsigned next = u32(p + i);
        if (next > off && next < limit) limit = next;
    }
    unsigned k = 0;
    for (; limit - off >= 2; off += 2) {
        unsigned c = u16(p + off);
        if (!c) {
            if (!k) return -EPROTO;
            out->model[k] = 0; out->peer = PP_NT;
            memcpy(out->environment, PP_ENVIRONMENT, sizeof(PP_ENVIRONMENT));
            return PP_MODEL_ONLY;
        }
        if (c < 32 || c >= 127) return -EILSEQ;
        if (k + 1 >= sizeof(out->model)) return -ENAMETOOLONG;
        out->model[k++] = (char)c;
    }
    return -EPROTO;
}
static int query(struct rpc *r, const uint8_t handle[20], unsigned offered,
                  unsigned *needed, const char *source, struct pp_metadata *out, int model_only, int *source_missing)
{
    *source_missing = 0;
    memcpy(r->stub, handle, 20);
    unsigned n = model_only ? 20 : 20 + string(r->stub + 20, PP_ENVIRONMENT);
    w32(r->stub + n, model_only ? 2 : 3); w32(r->stub + n + 4, offered ? 0x20004 : 0); n += 8;
    if (offered) { w32(r->stub + n, offered); n += 4; memset(r->stub + n, 0, offered); n += offered; }
    n = (n + 3) & ~3u; w32(r->stub + n, offered);
    unsigned got = 0;
    int e = call(r, model_only ? 8 : 11, n + 4, &got);
    if (e) { *source_missing = e == -EOPNOTSUPP; return e; }
    if (got < 12) return malformed(r);
    unsigned count = 0, at = 4;
    if (u32(r->stub)) {
        if (got < 16) return malformed(r);
        count = u32(r->stub + 4); at = 8;
        if (count != offered || count > PP_METADATA_BYTES || count > got - 16) return malformed(r);
        at += (count + 3) & ~3u;
    }
    if (at > got || got - at != 8) return malformed(r);
    *needed = u32(r->stub + at);
    uint32_t status = u32(r->stub + at + 4);
    *source_missing = status == 1797 || status == 50 || status == 124;
    e = error(status);
    if (e) return e;
    if (!offered || !count || *needed > count || *needed < 40) return malformed(r);
    return model_only ? printer_model(r->stub + 8, *needed, out) :
                        pp_driver_info3(r->stub + 8, *needed, PP_NT, source, out);
}
static int query_sized(struct rpc *r, const uint8_t handle[20], const char *source,
                       struct pp_metadata *out, int model_only, int *source_missing)
{
    unsigned needed = 0;
    int e = query(r, handle, 0, &needed, source, out, model_only, source_missing);
    if (e == -ENOBUFS) {
        if (needed < (model_only ? 84u : 40u) || needed > PP_METADATA_BYTES) return -EOVERFLOW;
        unsigned offered = (needed + 3) & ~3u;
        e = query(r, handle, offered, &needed, source, out, model_only, source_missing);
        if (e == -ENOBUFS) e = -ESTALE;
    }
    return e;
}
static int valid_unc(const char *s, const char *root)
{
    if (!s || !root || strlen(s) >= PP_PATH || s[0] != '\\' || s[1] != '\\') return 0;
    const char *share = strchr(s + 2, '\\');
    if (!share || share == s + 2 || !share[1]) return 0;
    for (const char *p = s + 2; *p; p++)
        if ((unsigned char)*p < 33 || (unsigned char)*p >= 127 || strchr("/:*?\"<>|%", *p) || (*p == '\\' && p != share)) return 0;
    size_t host = (size_t)(share - s);
    if (strlen(root) != host + strlen("\\print$\\win40\\0")) return 0;
    for (size_t i = 0; i < host; i++) {
        unsigned a = (unsigned char)s[i], b = (unsigned char)root[i];
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b) return 0;
    }
    return !strcmp(root + host, "\\print$\\win40\\0");
}
int pp_rpc_discover_nt(const struct pp_rpc_io *io, const char *printer, const char *source, struct pp_metadata *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!io || !io->read || !io->write || !io->poll || !valid_unc(printer, source)) return -EINVAL;
    struct rpc r = {.io = io};
    r.pdu = malloc(FRAGMENT); r.stub = calloc(1, STUB_BYTES);
    if (!r.pdu || !r.stub) { free(r.pdu); free(r.stub); return -ENOMEM; }
    int e = bind_pipe(&r), opened = 0;
    uint8_t handle[20] = {0};
    if (!e) { e = open_printer(&r, printer, handle); opened = !e; }
    if (!e) {
        int source_missing = 0;
        e = query_sized(&r, handle, source, out, 0, &source_missing);
        if (source_missing && !r.broken)
            e = query_sized(&r, handle, source, out, 1, &source_missing);
    }
    if (opened && !r.broken) {
        memcpy(r.stub, handle, 20);
        unsigned n = 0;
        int closed = call(&r, 29, 20, &n);
        if (!closed) closed = n == 24 ? error(u32(r.stub + 20)) : malformed(&r);
        if (closed && e >= 0) e = closed;
    }
    if (e < 0) memset(out, 0, sizeof(*out));
    free(r.pdu); free(r.stub);
    return e;
}
