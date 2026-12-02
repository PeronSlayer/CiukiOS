/* NetWare bindery read-path codec. See pointprint_ncp.h. SPDX-License-Identifier: MIT */
#include "pointprint_ncp.h"
#include <errno.h>
#include <string.h>

struct w { uint8_t *p; size_t cap, n; int e; };
static void put8(struct w *w, unsigned v) { if (w->n >= w->cap) { w->e = -ENOSPC; return; } w->p[w->n++] = (uint8_t)v; }
static void put16hl(struct w *w, unsigned v) { put8(w, v >> 8); put8(w, v); }
static void put32hl(struct w *w, uint32_t v) { put16hl(w, v >> 16); put16hl(w, v & 0xffffu); }
static int printable(const char *s, size_t max, int pattern)
{
    size_t n = s ? strnlen(s, max + 1) : 0;
    if (!n) return -EINVAL;
    if (n > max) return -ENAMETOOLONG;
    for (size_t i = 0; i < n; i++) {
        unsigned c = (unsigned char)s[i];
        if (c < 33 || c >= 127) return -EINVAL;
        if (!pattern && (c == '*' || c == '?')) return -EINVAL;
    }
    return 0;
}
static void pstring(struct w *w, const char *s)
{
    size_t n = strlen(s);
    put8(w, (unsigned)n);
    for (size_t i = 0; i < n; i++) put8(w, (unsigned char)s[i]);
}
/* The length word is patched once the arguments are known: subfunction byte + arguments. */
static void start(struct w *w, uint8_t *out, size_t cap, unsigned sub)
{
    *w = (struct w){out, cap, 0, 0};
    put16hl(w, 0); put8(w, sub);
}
static int finish(struct w *w)
{
    if (w->e) return w->e;
    size_t body = w->n - 2;
    w->p[0] = (uint8_t)(body >> 8); w->p[1] = (uint8_t)body;
    return (int)w->n;
}
int pp_ncp_get_object_id(uint8_t *out, size_t cap, uint16_t type, const char *name)
{
    if (!out) return -EINVAL;
    int e = printable(name, PP_NCP_NAME - 1, 0); if (e) return e;
    struct w w; start(&w, out, cap, PP_NCP_SUB_GET_ID);
    put16hl(&w, type); pstring(&w, name); return finish(&w);
}
int pp_ncp_scan_object(uint8_t *out, size_t cap, uint32_t last_id, uint16_t type, const char *pattern)
{
    if (!out) return -EINVAL;
    int e = printable(pattern, PP_NCP_NAME - 1, 1); if (e) return e;
    struct w w; start(&w, out, cap, PP_NCP_SUB_SCAN_OBJECT);
    put32hl(&w, last_id); put16hl(&w, type); pstring(&w, pattern); return finish(&w);
}
int pp_ncp_scan_property(uint8_t *out, size_t cap, uint16_t type, const char *name, uint32_t last_id, const char *pattern)
{
    if (!out) return -EINVAL;
    int e = printable(name, PP_NCP_NAME - 1, 0);
    if (!e) e = printable(pattern, PP_NCP_PROPERTY - 1, 1);
    if (e) return e;
    struct w w; start(&w, out, cap, PP_NCP_SUB_SCAN_PROPERTY);
    put16hl(&w, type); pstring(&w, name); put32hl(&w, last_id); pstring(&w, pattern); return finish(&w);
}
int pp_ncp_read_property(uint8_t *out, size_t cap, uint16_t type, const char *name, unsigned segment, const char *property)
{
    if (!out || segment < 1 || segment > 255) return -EINVAL;
    int e = printable(name, PP_NCP_NAME - 1, 0);
    if (!e) e = printable(property, PP_NCP_PROPERTY - 1, 0);
    if (e) return e;
    struct w w; start(&w, out, cap, PP_NCP_SUB_READ_PROPERTY);
    put16hl(&w, type); pstring(&w, name); put8(&w, segment); pstring(&w, property); return finish(&w);
}
static uint32_t get32hl(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static int field(const uint8_t *p, size_t n, char *out)
{
    /* NUL padded; the first NUL ends the name, every byte after it must be NUL as well, and the name is printable. */
    size_t len = 0; while (len < n && p[len]) len++;
    if (len == n || !len) return -EPROTO;
    for (size_t i = 0; i < len; i++) if (p[i] < 33 || p[i] >= 127) return -EPROTO;
    for (size_t i = len; i < n; i++) if (p[i]) return -EPROTO;
    memcpy(out, p, len); out[len] = 0; return 0;
}
int pp_ncp_parse_object_id(const uint8_t *r, size_t n, struct pp_ncp_object *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!r || n < 54) return -EMSGSIZE;
    out->id = get32hl(r); out->type = (uint16_t)(r[4] << 8 | r[5]);
    int e = field(r + 6, PP_NCP_NAME, out->name);
    if (e) memset(out, 0, sizeof(*out));
    return e;
}
int pp_ncp_parse_scan_object(const uint8_t *r, size_t n, struct pp_ncp_object *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!r || n < 57) return -EMSGSIZE;
    out->id = get32hl(r); out->type = (uint16_t)(r[4] << 8 | r[5]);
    int e = field(r + 6, PP_NCP_NAME, out->name);
    out->flags = r[54]; out->security = r[55]; out->has_properties = r[56];
    if (!e && out->has_properties > 1) e = -EPROTO;
    if (e) memset(out, 0, sizeof(*out));
    return e;
}
int pp_ncp_parse_scan_property(const uint8_t *r, size_t n, struct pp_ncp_property *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!r || n < 24) return -EMSGSIZE;
    int e = field(r, PP_NCP_PROPERTY, out->name);
    out->flags = r[16]; out->security = r[17]; out->search_instance = get32hl(r + 18);
    out->value_available = r[22]; out->more_properties = r[23];
    if (e) memset(out, 0, sizeof(*out));
    return e;
}
int pp_ncp_parse_segment(const uint8_t *r, size_t n, struct pp_ncp_segment *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!r || n < 130) return -EMSGSIZE;
    memcpy(out->data, r, PP_NCP_SEGMENT); out->more = r[128]; out->flags = r[129];
    return 0;
}
int pp_ncp_read_value(const struct pp_ncp_ops *ops, uint16_t type, const char *name, const char *property,
                      uint8_t *out, size_t cap, size_t *length)
{
    if (length) *length = 0;
    if (!ops || !ops->call || !length || (cap && !out)) return -EINVAL;
    if (cap) memset(out, 0, cap);
    uint8_t body[PP_NCP_BODY], reply[PP_NCP_SEGMENT + 8];
    size_t used = 0;
    for (unsigned seg = 1; seg <= PP_NCP_MAX_SEGMENTS + 1; seg++) {
        if (ops->poll) { int p = ops->poll(ops->ctx); if (p) { if (cap) memset(out, 0, cap); return p > 0 ? -EPROTO : p; } }
        if (seg > PP_NCP_MAX_SEGMENTS) { if (cap) memset(out, 0, cap); return -E2BIG; }
        int n = pp_ncp_read_property(body, sizeof(body), type, name, seg, property);
        if (n < 0) { if (cap) memset(out, 0, cap); return n; }
        int got = ops->call(ops->ctx, body, (size_t)n, reply, sizeof(reply));
        struct pp_ncp_segment s;
        int e = got < 0 ? got : pp_ncp_parse_segment(reply, (size_t)got, &s);
        if (!e && used + PP_NCP_SEGMENT > cap) e = -ENOSPC;
        if (e) { if (cap) memset(out, 0, cap); return e > 0 ? -EPROTO : e; }
        memcpy(out + used, s.data, PP_NCP_SEGMENT); used += PP_NCP_SEGMENT;
        if (!s.more) { *length = used; return 0; }
    }
    return -E2BIG;
}
/* ---- queue job calls: 121 and 127 ---- */
static void put32lh(struct w *w, uint32_t v) { put8(w, v); put8(w, v >> 8); put8(w, v >> 16); put8(w, v >> 24); }
static uint32_t get32lh(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
int pp_ncp_create_job(uint8_t *out, size_t cap, uint32_t queue_id, const struct pp_ncp_job *job)
{
    if (!out || !job || !queue_id) return -EINVAL;
    const char *end = memchr(job->description, 0, sizeof(job->description));
    if (!end) return -EINVAL;
    for (const char *c = job->description; c < end; c++) if ((unsigned char)*c < 32 || (unsigned char)*c >= 127) return -EINVAL;
    struct w w; start(&w, out, cap, PP_NCP_SUB_CREATE_JOB);
    put32hl(&w, queue_id);
    /* the 280-byte job structure: in-use word and the two list links (0..9), client station/task/object ID (0x0A..0x15),
     * target server (0x16), target execution time (0x1A), entry time (0x20), job number (0x26), type, position,
     * control flags, file name (0x30), file handle, server station/task/object (0x3E..0x4D), description, record */
    for (unsigned i = 0; i < 0x16; i++) put8(&w, 0);
    for (unsigned i = 0; i < 4; i++) put8(&w, 0xff);      /* target server: any */
    for (unsigned i = 0; i < 6; i++) put8(&w, 0xff);      /* execution time: first opportunity */
    for (unsigned i = 0; i < 0x4e - 0x20; i++) put8(&w, 0); /* entry time ... server object ID: the queue manager sets them */
    for (unsigned i = 0; i < PP_NCP_JOB_DESCRIPTION; i++) put8(&w, i <= (unsigned)(end - job->description) ? (unsigned char)job->description[i] : 0);
    for (unsigned i = 0; i < PP_NCP_CLIENT_RECORD; i++) put8(&w, job->client_record[i]);
    return w.e ? w.e : (w.n == 2 + 1 + 4 + PP_NCP_JOB_ENTRY ? finish(&w) : -EPROTO);
}
int pp_ncp_parse_create_job(const uint8_t *r, size_t n, struct pp_ncp_job_reply *out)
{
    if (!r || !out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (n < PP_NCP_JOB_REPLY) return -EMSGSIZE;
    out->job_number = get32lh(r + 0x26);
    memcpy(out->entry_time, r + 0x20, 6); memcpy(out->position_raw, r + 0x2c, 2); memcpy(out->flags_raw, r + 0x2e, 2);
    if (!memchr(r + 0x30, 0, 14)) { memset(out, 0, sizeof(*out)); return -EPROTO; }
    memcpy(out->file_name, r + 0x30, 14); memcpy(out->file_handle_raw, r + 0x3e, 4); memcpy(out->server_station_raw, r + 0x42, 4);
    if (!out->job_number) { memset(out, 0, sizeof(*out)); return -EPROTO; }
    return 0;
}
int pp_ncp_close_job(uint8_t *out, size_t cap, uint32_t queue_id, uint32_t job_number)
{
    if (!out || !queue_id || !job_number) return -EINVAL;
    struct w w; start(&w, out, cap, PP_NCP_SUB_CLOSE_JOB);
    put32hl(&w, queue_id); put32lh(&w, job_number);
    return finish(&w);
}
int pp_ncp_remove_job(uint8_t *out, size_t cap, uint32_t queue_id, uint32_t job_number)
{
    if (!out || !queue_id || !job_number) return -EINVAL;
    struct w w; start(&w, out, cap, PP_NCP_SUB_REMOVE_JOB);
    put32hl(&w, queue_id); put32lh(&w, job_number);
    return finish(&w);
}
