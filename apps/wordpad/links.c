/* SPDX-License-Identifier: MIT
 * Linked-object sources (see links.h for the specifications followed). */
#include "links.h"
#include "ole.h"
#include "rich.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

struct cursor { const uint8_t *p; size_t n, at; };
static int take(struct cursor *c, size_t n, const uint8_t **out)
{
    if (n > c->n - c->at) return -EINVAL;
    *out = c->p + c->at; c->at += n; return 0;
}
static int u32(struct cursor *c, uint32_t *v)
{
    const uint8_t *b; int e = take(c, 4, &b); if (e) return e;
    *v = b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; return 0;
}
static int u16(struct cursor *c, uint16_t *v)
{
    const uint8_t *b; int e = take(c, 2, &b); if (e) return e;
    *v = (uint16_t)(b[0] | b[1] << 8); return 0;
}
/* OLE1 ANSI paths and item names use Windows-1252, including smart quotes. */
static int ansi(const uint8_t *s, size_t n, char *out, size_t cap)
{
    size_t k = 0;
    for (size_t i = 0; i < n && s[i]; i++) {
        unsigned ch = s[i];
        if (ch < 32) return -EINVAL;
        uint32_t cp = wp_cp1252(ch);
        if (!cp) return -EILSEQ;
        char one[4]; unsigned bytes = wp_utf8_put(one, cp);
        if (k + bytes >= cap) return -ENAMETOOLONG;
        memcpy(out + k, one, bytes); k += bytes;
    }
    out[k] = 0; return 0;
}
/* LengthPrefixedAnsiString ([MS-OLEDS] 2.1.4): a length including the NUL. */
static int lpas(struct cursor *c, char *out, size_t cap)
{
    uint32_t n; const uint8_t *s; int e = u32(c, &n); if (e) return e;
    if (!n) { if (cap) out[0] = 0; return 0; }
    if (n > 32768 || (e = take(c, n, &s))) return -EINVAL;
    if (s[n - 1] || memchr(s, 0, n - 1)) return -EINVAL;
    return out ? ansi(s, n - 1, out, cap) : 0;
}
static int utf16(const uint8_t *s, size_t bytes, char *out, size_t cap)
{
    size_t k = 0;
    for (size_t i = 0; i + 1 < bytes; i += 2) {
        uint32_t ch = s[i] | (uint32_t)s[i + 1] << 8;
        if (ch >= 0xd800 && ch < 0xdc00 && i + 3 < bytes) {
            uint32_t lo = s[i + 2] | (uint32_t)s[i + 3] << 8;
            if (lo < 0xdc00 || lo >= 0xe000) return -EINVAL;
            ch = 0x10000 + ((ch - 0xd800) << 10) + (lo - 0xdc00); i += 2;
        } else if (ch >= 0xd800 && ch < 0xe000) return -EINVAL;
        if (ch < 32) return -EINVAL;
        unsigned need = ch < 0x80 ? 1 : ch < 0x800 ? 2 : ch < 0x10000 ? 3 : 4;
        if (k + need >= cap) return -ENAMETOOLONG;
        if (need == 1) out[k++] = (char)ch;
        else if (need == 2) { out[k++] = (char)(0xc0 | ch >> 6); out[k++] = (char)(0x80 | (ch & 0x3f)); }
        else if (need == 3) { out[k++] = (char)(0xe0 | ch >> 12); out[k++] = (char)(0x80 | ((ch >> 6) & 0x3f)); out[k++] = (char)(0x80 | (ch & 0x3f)); }
        else { out[k++] = (char)(0xf0 | ch >> 18); out[k++] = (char)(0x80 | ((ch >> 12) & 0x3f)); out[k++] = (char)(0x80 | ((ch >> 6) & 0x3f)); out[k++] = (char)(0x80 | (ch & 0x3f)); }
    }
    out[k] = 0; return 0;
}
static const uint8_t clsid_file_moniker[16] = {0x03,0x03,0,0,0,0,0,0,0xc0,0,0,0,0,0,0,0x46};      /* {00000303-0000-0000-C000-000000000046} */
static const uint8_t clsid_composite_moniker[16] = {0x09,0x03,0,0,0,0,0,0,0xc0,0,0,0,0,0,0,0x46}; /* {00000309-...} */
/* [MS-OSHARED] 2.3.7.8 FileMoniker; the Unicode path, when present, is complete. */
static int file_moniker(struct cursor *c, char *out, size_t cap)
{
    uint16_t anti, end, version; uint32_t length, reserved2, unicode_size; const uint8_t *path, *reserved1;
    int e = u16(c, &anti); if (!e) e = u32(c, &length);
    if (!e && (!length || length > 32767)) e = -EINVAL;
    if (!e) e = take(c, length, &path);
    if (!e && (path[length - 1] || memchr(path, 0, length - 1))) e = -EINVAL;
    if (!e) e = u16(c, &end); if (!e) e = u16(c, &version);
    if (!e && version != 0xdead) e = -EINVAL;
    if (!e) e = take(c, 16, &reserved1); if (!e) e = u32(c, &reserved2);
    if (!e) e = u32(c, &unicode_size);
    if (e) return e;
    size_t prefix = (size_t)anti * 3;   /* parent directory indicators, "..\" each */
    if (prefix + 1 > cap) return -ENAMETOOLONG;
    for (unsigned i = 0; i < anti; i++) memcpy(out + i * 3, "..\\", 3);
    if (unicode_size) {
        uint32_t bytes; uint16_t key; const uint8_t *wide;
        e = u32(c, &bytes); if (!e) e = u16(c, &key);
        if (!e && (key != 3 || bytes & 1 || unicode_size != bytes + 6)) e = -EINVAL;
        if (!e) e = take(c, bytes, &wide);
        return e ? e : utf16(wide, bytes, out + prefix, cap - prefix);
    }
    return ansi(path, length - 1, out + prefix, cap - prefix);
}
/* [MS-OLEDS] 2.3.3.1 MONIKERSTREAM: a CLSID and the moniker's own data. A
 * composite moniker's first component names the source document. */
static int moniker_stream(const uint8_t *p, size_t n, char *out, size_t cap)
{
    struct cursor c = {p, n, 0}; const uint8_t *clsid;
    int e = take(&c, 16, &clsid); if (e) return e;
    if (!memcmp(clsid, clsid_composite_moniker, 16)) {
        uint32_t count; e = u32(&c, &count); if (e) return e;
        if (!count || count > 64) return -EINVAL;
        e = take(&c, 16, &clsid); if (e) return e;
    }
    if (memcmp(clsid, clsid_file_moniker, 16)) return -ENOTSUP;
    return file_moniker(&c, out, cap);
}
static int sized_stream(struct cursor *c, const uint8_t **data, uint32_t *bytes)
{
    uint32_t size; int e = u32(c, &size); if (e) return e;
    if (!size) { *data = NULL; *bytes = 0; return 0; }
    if (size < 4 + 16) return -EINVAL;
    *bytes = size - 4; return take(c, *bytes, data);
}
/* [MS-OLEDS] 2.3.3 OLEStream ("\1Ole"). The absolute moniker names the source;
 * the relative one is resolved by OLE itself when the worker binds the link. */
static int ole_stream(const uint8_t *p, size_t n, struct wp_link_info *out)
{
    struct cursor c = {p, n, 0}; uint32_t version, flags, update, reserved, size; const uint8_t *data;
    int e = u32(&c, &version); if (!e) e = u32(&c, &flags); if (!e) e = u32(&c, &update); if (!e) e = u32(&c, &reserved);
    if (!e && (version != 0x02000001 || reserved)) e = -EINVAL;
    if (!e && !(flags & 1)) return -ENOENT;
    if (!e) e = sized_stream(&c, &data, &size);          /* ReservedMonikerStream: ignored */
    if (!e) e = sized_stream(&c, &data, &size);          /* RelativeSourceMonikerStream */
    if (!e) e = sized_stream(&c, &data, &size);          /* AbsoluteSourceMonikerStream: MUST be present */
    if (!e && !size) e = -EINVAL;
    if (!e) e = moniker_stream(data, size, out->source, sizeof(out->source));
    if (e) return e;
    out->update = update;
    uint32_t indicator; const uint8_t *clsid, *times;
    if (u32(&c, &indicator) || indicator != 0xffffffffu || take(&c, 16, &clsid)) return 0;   /* trailing fields optional for readers */
    uint32_t chars; if (u32(&c, &chars) || chars > 32768 || take(&c, (size_t)chars * 2, &data)) return 0;
    if (u32(&c, &reserved) || take(&c, 24, &times)) return 0;
    out->remote_update = 0;
    for (unsigned i = 0; i < 8; i++) out->remote_update |= (uint64_t)times[16 + i] << (8 * i);
    return 0;
}
int wp_link_info(const uint8_t *objdata, size_t len, struct wp_link_info *out)
{
    if (!objdata || !out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    struct cursor c = {objdata, len, 0}; uint32_t version, format;
    int e = u32(&c, &version); if (!e) e = u32(&c, &format);
    if (!e && (version & 0xffff) != 0x0501) e = -EINVAL;
    if (!e) e = lpas(&c, NULL, 0);                              /* ClassName */
    if (e) return e;
    if (format == 1) {                                          /* 2.2.6 LinkedObject */
        e = lpas(&c, out->source, sizeof(out->source));         /* TopicName: the source document */
        if (!e) e = lpas(&c, out->item, sizeof(out->item));     /* ItemName */
        if (!e) e = lpas(&c, NULL, 0);                          /* NetworkName */
        uint32_t reserved, update;
        if (!e) e = u32(&c, &reserved); if (!e) e = u32(&c, &update);
        if (!e) out->update = update;
        return e ? e : out->source[0] ? 0 : -EINVAL;
    }
    if (format != 2) return -EINVAL;
    uint32_t native; const uint8_t *data;                       /* 2.2.5 EmbeddedObject */
    e = lpas(&c, NULL, 0); if (!e) e = lpas(&c, NULL, 0);       /* TopicName, ItemName */
    if (!e) e = u32(&c, &native);
    if (!e) e = take(&c, native, &data);
    if (e) return e;
    if (!wp_is_ole(data, native)) return -ENOENT;               /* OLE1 native data: an embedding */
    struct wp_ole ole; e = wp_ole_open(&ole, data, native); if (e) return e;
    uint8_t *stream = NULL; size_t bytes = 0;
    e = wp_ole_read(&ole, "\001Ole", &stream, &bytes);
    wp_ole_close(&ole);
    if (e) return e == -ENOENT ? -ENOENT : e;
    e = ole_stream(stream, bytes, out); free(stream);
    if (!e) out->ole2 = 1;
    return e;
}
int64_t wp_filetime_unix(uint64_t t)
{
    const uint64_t epoch = 116444736000000000ull;   /* 1970-01-01 in FILETIME */
    return t > epoch ? (int64_t)((t - epoch) / 10000000ull) : 0;
}
