/* wab32.dll: MAPI buffers, text, property bags, GetProps and restrictions.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Buffer rules follow MAPIAllocateBuffer/MAPIAllocateMore/MAPIFreeBuffer
 * (Microsoft Learn, MAPI reference): a block from AllocateMore is linked to
 * its AllocateBuffer parent and released with it. Property semantics follow
 * IMAPIProp::GetProps (missing values come back as PT_ERROR with
 * MAPI_E_NOT_FOUND and the call returns MAPI_W_ERRORS_RETURNED; a NULL tag
 * array returns every property; MAPI_UNICODE selects PT_UNICODE strings)
 * and the SRestriction semantics of IMAPITable::Restrict. */
#include "internal.h"

/* ---- memory ---- */
#define WAB_ROOT 0x57414231u   /* "WAB1" */
#define WAB_MORE 0x57414232u
struct wab_block { union { struct { uint32_t magic; struct wab_block *next; } h; double align[2]; } u; };
void *wab_heap(uint32_t n) { return HeapAlloc(GetProcessHeap(), 8, n ? n : 1); }
void wab_heap_free(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
void wab_bytes_copy(void *d, const void *s, uint32_t n) { uint8_t *a = d; const uint8_t *b = s; for (uint32_t i = 0; i < n; i++) a[i] = b[i]; }
int wab_bytes_equal(const void *x, const void *y, uint32_t n) { const uint8_t *a = x, *b = y; for (uint32_t i = 0; i < n; i++) if (a[i] != b[i]) return 0; return 1; }
SCODE W32API wab_allocate_buffer(ULONG n, void **out)
{
    if (!out) return MAPI_E_INVALID_PARAMETER;
    *out = 0;
    if (n > 0x7fff0000u) return MAPI_E_NOT_ENOUGH_MEMORY;
    struct wab_block *b = wab_heap((uint32_t)sizeof(*b) + n);
    if (!b) return MAPI_E_NOT_ENOUGH_MEMORY;
    b->u.h.magic = WAB_ROOT; b->u.h.next = 0; *out = b + 1; return S_OK;
}
SCODE W32API wab_allocate_more(ULONG n, void *parent, void **out)
{
    if (!out) return MAPI_E_INVALID_PARAMETER;
    *out = 0;
    struct wab_block *root = parent ? (struct wab_block *)parent - 1 : 0;
    if (!root || root->u.h.magic != WAB_ROOT || n > 0x7fff0000u) return MAPI_E_INVALID_PARAMETER;
    struct wab_block *b = wab_heap((uint32_t)sizeof(*b) + n);
    if (!b) return MAPI_E_NOT_ENOUGH_MEMORY;
    b->u.h.magic = WAB_MORE; b->u.h.next = root->u.h.next; root->u.h.next = b; *out = b + 1; return S_OK;
}
ULONG W32API wab_free_buffer(void *p)
{
    if (!p) return 0;
    struct wab_block *b = (struct wab_block *)p - 1;
    if (b->u.h.magic != WAB_ROOT) return 0;              /* a linked block goes with its parent */
    while (b) { struct wab_block *next = b->u.h.next; b->u.h.magic = 0; wab_heap_free(b); b = next; }
    return 0;
}
static void *more(const struct wab_mem *m, void *parent, uint32_t n)
{
    void *p = 0;
    if (m->more(n ? n : 1, parent, &p) || !p) return 0;
    for (uint32_t i = 0; i < n; i++) ((uint8_t *)p)[i] = 0;
    return p;
}

/* ---- text ---- */
uint32_t wab_wlen(const WCHAR *s) { uint32_t n = 0; if (s) while (s[n]) n++; return n; }
static WCHAR fold(WCHAR c)
{
    if (c >= 'A' && c <= 'Z') return (WCHAR)(c + 32);
    if (c >= 0xc0 && c <= 0xde && c != 0xd7) return (WCHAR)(c + 32);   /* Latin-1 capitals */
    return c;
}
int wab_wcmp(const WCHAR *a, const WCHAR *b, int f)
{
    for (;; a++, b++) {
        WCHAR x = f ? fold(*a) : *a, y = f ? fold(*b) : *b;
        if (x != y) return x < y ? -1 : 1;
        if (!x) return 0;
    }
}
int wab_wfind(const WCHAR *hay, const WCHAR *needle, int f, int prefix)
{
    uint32_t n = wab_wlen(needle), h = wab_wlen(hay);
    for (uint32_t at = 0; at + n <= h; at++) {
        uint32_t i = 0;
        while (i < n && (f ? fold(hay[at + i]) == fold(needle[i]) : hay[at + i] == needle[i])) i++;
        if (i == n) return 1;
        if (prefix) return 0;
    }
    return 0;
}
WCHAR *wab_wdup(const WCHAR *s)
{
    uint32_t n = wab_wlen(s);
    WCHAR *w = wab_heap((n + 1) * 2);
    if (w) wab_bytes_copy(w, s, n * 2);
    return w;
}
/* UTF-8 to UTF-16; invalid bytes become U+FFFD. */
WCHAR *wab_wdup_utf8(const char *s, uint32_t n)
{
    WCHAR *w = wab_heap((n + 1) * 2);
    if (!w) return 0;
    uint32_t o = 0;
    const uint8_t *p = (const uint8_t *)s, *end = p + n;
    while (p < end) {
        uint32_t c = *p++, need = 0;
        if (c >= 0xf0 && c < 0xf5) { c &= 7; need = 3; } else if (c >= 0xe0) { c &= 15; need = 2; } else if (c >= 0xc2 && c < 0xe0) { c &= 31; need = 1; }
        else if (c >= 0x80) { w[o++] = 0xfffd; continue; }
        while (need && p < end && (*p & 0xc0) == 0x80) { c = c << 6 | (*p++ & 63); need--; }
        if (need) { w[o++] = 0xfffd; continue; }
        if (c >= 0x10000) { c -= 0x10000; w[o++] = (WCHAR)(0xd800 | c >> 10); w[o++] = (WCHAR)(0xdc00 | (c & 0x3ff)); }
        else w[o++] = (WCHAR)c;
    }
    w[o] = 0;
    return w;
}
int wab_w_to_utf8(const WCHAR *w, char *out, uint32_t cap)
{
    uint32_t o = 0;
    for (; w && *w; w++) {
        uint32_t c = *w;
        if (c >= 0xd800 && c < 0xdc00 && w[1] >= 0xdc00 && w[1] < 0xe000) { c = 0x10000 + ((c - 0xd800) << 10) + (w[1] - 0xdc00); w++; }
        else if (c >= 0xd800 && c < 0xe000) c = 0xfffd;
        uint8_t b[4]; unsigned k;
        if (c < 0x80) { b[0] = (uint8_t)c; k = 1; }
        else if (c < 0x800) { b[0] = (uint8_t)(0xc0 | c >> 6); b[1] = (uint8_t)(0x80 | (c & 63)); k = 2; }
        else if (c < 0x10000) { b[0] = (uint8_t)(0xe0 | c >> 12); b[1] = (uint8_t)(0x80 | (c >> 6 & 63)); b[2] = (uint8_t)(0x80 | (c & 63)); k = 3; }
        else { b[0] = (uint8_t)(0xf0 | c >> 18); b[1] = (uint8_t)(0x80 | (c >> 12 & 63)); b[2] = (uint8_t)(0x80 | (c >> 6 & 63)); b[3] = (uint8_t)(0x80 | (c & 63)); k = 4; }
        if (o + k >= cap) return -1;
        for (unsigned i = 0; i < k; i++) out[o++] = (char)b[i];
    }
    if (o >= cap) return -1;
    out[o] = 0;
    return 0;
}
WCHAR *wab_wdup_ansi(const char *s)
{
    int n = MultiByteToWideChar(0, 0, s, -1, 0, 0);
    if (n <= 0) n = 1;
    WCHAR *w = wab_heap((uint32_t)n * 2 + 2);
    if (w && MultiByteToWideChar(0, 0, s, -1, w, n) <= 0) w[0] = 0;
    return w;
}
char *wab_ansi_dup(const WCHAR *w, const struct wab_mem *m, void *parent)
{
    int n = WideCharToMultiByte(0, 0, w, -1, 0, 0, 0, 0);
    if (n <= 0) n = 1;
    char *s = more(m, parent, (uint32_t)n + 1);
    if (s && WideCharToMultiByte(0, 0, w, -1, s, n, 0, 0) <= 0) s[0] = 0;
    return s;
}

/* ---- property bags ---- */
static ULONG normal(ULONG tag)
{
    ULONG t = PROP_TYPE(tag);
    if (t == PT_STRING8) t = PT_UNICODE;
    if (t == PT_MV_STRING8) t = PT_MV_UNICODE;
    return PROP_TAG(t, PROP_ID(tag));
}
static int compatible(ULONG stored, ULONG requested)
{
    ULONG r = PROP_TYPE(requested);
    return r == PT_UNSPECIFIED || PROP_TYPE(normal(requested)) == PROP_TYPE(stored);
}
void wab_bag_clear(struct wab_bag *b)
{
    for (unsigned i = 0; i < b->n; i++) wab_heap_free(b->p[i].data);
    wab_heap_free(b->p);
    b->p = 0; b->n = b->capacity = 0;
}
struct wab_prop *wab_bag_find(const struct wab_bag *b, ULONG tag)
{
    for (unsigned i = 0; i < b->n; i++)
        if (PROP_ID(b->p[i].tag) == PROP_ID(tag) && compatible(b->p[i].tag, tag)) return &b->p[i];
    return 0;
}
void wab_bag_delete(struct wab_bag *b, ULONG tag)
{
    for (unsigned i = 0; i < b->n; i++)
        if (PROP_ID(b->p[i].tag) == PROP_ID(tag)) {
            wab_heap_free(b->p[i].data);
            b->p[i] = b->p[--b->n];
            return;
        }
}
/* Takes ownership of data. */
static HRESULT put(struct wab_bag *b, ULONG tag, uint32_t count, uint8_t *data, uint32_t size)
{
    wab_bag_delete(b, tag);
    if (b->n == b->capacity) {
        unsigned cap = b->capacity ? b->capacity * 2 : 16;
        struct wab_prop *p = wab_heap(cap * (uint32_t)sizeof(*p));
        if (!p) { wab_heap_free(data); return MAPI_E_NOT_ENOUGH_MEMORY; }
        wab_bytes_copy(p, b->p, b->n * (uint32_t)sizeof(*p));
        wab_heap_free(b->p); b->p = p; b->capacity = cap;
    }
    b->p[b->n++] = (struct wab_prop){normal(tag), count, size, data};
    return S_OK;
}
static uint8_t *dup_bytes(const void *s, uint32_t n)
{
    uint8_t *d = wab_heap(n);
    if (d && n) wab_bytes_copy(d, s, n);
    return d;
}
HRESULT wab_bag_set_long(struct wab_bag *b, ULONG tag, int32_t v)
{
    uint8_t *d = dup_bytes(&v, 4);
    return d ? put(b, PROP_TAG(PT_LONG, PROP_ID(tag)), 1, d, 4) : MAPI_E_NOT_ENOUGH_MEMORY;
}
HRESULT wab_bag_set_binary(struct wab_bag *b, ULONG tag, const void *v, uint32_t n)
{
    uint8_t *d = dup_bytes(v, n);
    return d ? put(b, PROP_TAG(PT_BINARY, PROP_ID(tag)), 1, d, n) : MAPI_E_NOT_ENOUGH_MEMORY;
}
HRESULT wab_bag_set_wstr(struct wab_bag *b, ULONG tag, const WCHAR *w)
{
    WCHAR *d = wab_wdup(w);
    return d ? put(b, PROP_TAG(PT_UNICODE, PROP_ID(tag)), 1, (uint8_t *)d, (wab_wlen(w) + 1) * 2) : MAPI_E_NOT_ENOUGH_MEMORY;
}
HRESULT wab_bag_set_utf8(struct wab_bag *b, ULONG tag, const char *s)
{
    uint32_t n = 0; while (s[n]) n++;
    WCHAR *d = wab_wdup_utf8(s, n);
    return d ? put(b, PROP_TAG(PT_UNICODE, PROP_ID(tag)), 1, (uint8_t *)d, (wab_wlen(d) + 1) * 2) : MAPI_E_NOT_ENOUGH_MEMORY;
}
static HRESULT set_mv_w(struct wab_bag *b, ULONG tag, WCHAR **items, unsigned count)
{
    uint32_t size = 0;
    for (unsigned i = 0; i < count; i++) size += (wab_wlen(items[i]) + 1) * 2;
    uint8_t *d = wab_heap(size), *p = d;
    if (!d) return MAPI_E_NOT_ENOUGH_MEMORY;
    for (unsigned i = 0; i < count; i++) { uint32_t n = (wab_wlen(items[i]) + 1) * 2; wab_bytes_copy(p, items[i], n); p += n; }
    return put(b, PROP_TAG(PT_MV_UNICODE, PROP_ID(tag)), count, d, size);
}
HRESULT wab_bag_set_mv_utf8(struct wab_bag *b, ULONG tag, const char *const *items, unsigned count)
{
    WCHAR *w[32]; HRESULT hr = S_OK;
    if (count > 32) count = 32;
    unsigned made = 0;
    for (; made < count; made++) {
        uint32_t n = 0; while (items[made][n]) n++;
        if (!(w[made] = wab_wdup_utf8(items[made], n))) { hr = MAPI_E_NOT_ENOUGH_MEMORY; break; }
    }
    if (!hr) hr = set_mv_w(b, tag, w, count);
    for (unsigned i = 0; i < made; i++) wab_heap_free(w[i]);
    return hr;
}
static uint32_t scalar_size(ULONG type)
{
    switch (type) {
    case PT_I2: case PT_BOOLEAN: return 2;
    case PT_LONG: case PT_R4: case PT_ERROR: return 4;
    case PT_DOUBLE: case PT_CURRENCY: case PT_APPTIME: case PT_I8: case PT_SYSTIME: return 8;
    default: return 0;
    }
}
HRESULT wab_bag_set(struct wab_bag *b, const SPropValue *v)
{
    ULONG type = PROP_TYPE(v->ulPropTag);
    uint32_t size = scalar_size(type);
    if (size && type != PT_ERROR) {
        uint8_t *d = dup_bytes(&v->Value, size);
        return d ? put(b, v->ulPropTag, 1, d, size) : MAPI_E_NOT_ENOUGH_MEMORY;
    }
    switch (type) {
    case PT_STRING8: {
        if (!v->Value.lpszA) return MAPI_E_INVALID_PARAMETER;
        WCHAR *w = wab_wdup_ansi(v->Value.lpszA); HRESULT hr = w ? wab_bag_set_wstr(b, v->ulPropTag, w) : MAPI_E_NOT_ENOUGH_MEMORY;
        wab_heap_free(w); return hr;
    }
    case PT_UNICODE:
        return v->Value.lpszW ? wab_bag_set_wstr(b, v->ulPropTag, v->Value.lpszW) : MAPI_E_INVALID_PARAMETER;
    case PT_BINARY:
        if (v->Value.bin.cb && !v->Value.bin.lpb) return MAPI_E_INVALID_PARAMETER;
        return wab_bag_set_binary(b, v->ulPropTag, v->Value.bin.lpb, v->Value.bin.cb);
    case PT_CLSID: {
        if (!v->Value.lpguid) return MAPI_E_INVALID_PARAMETER;
        uint8_t *d = dup_bytes(v->Value.lpguid, 16);
        return d ? put(b, v->ulPropTag, 1, d, 16) : MAPI_E_NOT_ENOUGH_MEMORY;
    }
    case PT_MV_STRING8: case PT_MV_UNICODE: {
        ULONG n = v->Value.MVszA.cValues;
        if (n > 32 || (n && !v->Value.MVszA.lppszA)) return MAPI_E_INVALID_PARAMETER;
        WCHAR *w[32]; unsigned made = 0; HRESULT hr = S_OK;
        for (; made < n; made++) {
            if (type == PT_MV_STRING8 ? !v->Value.MVszA.lppszA[made] : !v->Value.MVszW.lppszW[made]) { hr = MAPI_E_INVALID_PARAMETER; break; }
            w[made] = type == PT_MV_STRING8 ? wab_wdup_ansi(v->Value.MVszA.lppszA[made]) : wab_wdup(v->Value.MVszW.lppszW[made]);
            if (!w[made]) { hr = MAPI_E_NOT_ENOUGH_MEMORY; break; }
        }
        if (!hr) hr = set_mv_w(b, v->ulPropTag, w, n);
        for (unsigned i = 0; i < made; i++) wab_heap_free(w[i]);
        return hr;
    }
    case PT_MV_BINARY: {
        ULONG n = v->Value.MVbin.cValues; uint32_t size2 = 0;
        if (n && !v->Value.MVbin.lpbin) return MAPI_E_INVALID_PARAMETER;
        for (ULONG i = 0; i < n; i++) { if (v->Value.MVbin.lpbin[i].cb > 0x100000u) return MAPI_E_TOO_BIG; size2 += 4 + v->Value.MVbin.lpbin[i].cb; }
        uint8_t *d = wab_heap(size2), *p = d;
        if (!d) return MAPI_E_NOT_ENOUGH_MEMORY;
        for (ULONG i = 0; i < n; i++) {
            ULONG cb = v->Value.MVbin.lpbin[i].cb;
            wab_bytes_copy(p, &cb, 4); if (cb) wab_bytes_copy(p + 4, v->Value.MVbin.lpbin[i].lpb, cb); p += 4 + cb;
        }
        return put(b, v->ulPropTag, n, d, size2);
    }
    case PT_MV_LONG: {
        ULONG n = v->Value.MVl.cValues;
        if (n > 0x10000u || (n && !v->Value.MVl.lpl)) return MAPI_E_INVALID_PARAMETER;
        uint8_t *d = dup_bytes(v->Value.MVl.lpl, n * 4);
        return d ? put(b, v->ulPropTag, n, d, n * 4) : MAPI_E_NOT_ENOUGH_MEMORY;
    }
    default:
        return MAPI_E_INVALID_PARAMETER;   /* PT_OBJECT, PT_ERROR, PT_NULL and unknown types are not stored */
    }
}
HRESULT wab_bag_copy(struct wab_bag *d, const struct wab_bag *s)
{
    for (unsigned i = 0; i < s->n; i++) {
        uint8_t *data = dup_bytes(s->p[i].data, s->p[i].size);
        if (!data) return MAPI_E_NOT_ENOUGH_MEMORY;
        HRESULT hr = put(d, s->p[i].tag, s->p[i].count, data, s->p[i].size);
        if (hr) return hr;
    }
    return S_OK;
}
const WCHAR *wab_bag_wstr(const struct wab_bag *b, ULONG tag)
{
    const struct wab_prop *p = wab_bag_find(b, PROP_TAG(PT_UNICODE, PROP_ID(tag)));
    return p ? (const WCHAR *)p->data : 0;
}
int32_t wab_bag_long(const struct wab_bag *b, ULONG tag, int32_t fallback)
{
    const struct wab_prop *p = wab_bag_find(b, PROP_TAG(PT_LONG, PROP_ID(tag)));
    int32_t v = fallback;
    if (p) wab_bytes_copy(&v, p->data, 4);
    return v;
}

int wab_emit(const struct wab_prop *p, ULONG requested, int unicode, SPropValue *out, const struct wab_mem *m, void *parent)
{
    if (!p || !compatible(p->tag, requested)) {
        out->ulPropTag = PROP_TAG(PT_ERROR, PROP_ID(requested)); out->Value.err = MAPI_E_NOT_FOUND;
        return -1;
    }
    ULONG type = PROP_TYPE(p->tag), want = PROP_TYPE(requested);
    if (type == PT_UNICODE) {
        int ansi = want == PT_STRING8 || (want == PT_UNSPECIFIED && !unicode);
        out->ulPropTag = PROP_TAG(ansi ? PT_STRING8 : PT_UNICODE, PROP_ID(p->tag));
        if (ansi) out->Value.lpszA = wab_ansi_dup((const WCHAR *)p->data, m, parent);
        else if ((out->Value.lpszW = more(m, parent, p->size))) wab_bytes_copy(out->Value.lpszW, p->data, p->size);
        if (!out->Value.lpszA) goto nomem;
        return 0;
    }
    if (type == PT_MV_UNICODE) {
        int ansi = want == PT_MV_STRING8 || (want == PT_UNSPECIFIED && !unicode);
        out->ulPropTag = PROP_TAG(ansi ? PT_MV_STRING8 : PT_MV_UNICODE, PROP_ID(p->tag));
        out->Value.MVszW.cValues = p->count;
        WCHAR **list = more(m, parent, (p->count ? p->count : 1) * (uint32_t)sizeof(void *));
        if (!list) goto nomem;
        const WCHAR *w = (const WCHAR *)p->data;
        for (uint32_t i = 0; i < p->count; i++) {
            if (ansi) list[i] = (WCHAR *)wab_ansi_dup(w, m, parent);
            else if ((list[i] = more(m, parent, (wab_wlen(w) + 1) * 2))) wab_bytes_copy(list[i], w, wab_wlen(w) * 2);
            if (!list[i]) goto nomem;
            w += wab_wlen(w) + 1;
        }
        out->Value.MVszW.lppszW = list;
        return 0;
    }
    out->ulPropTag = p->tag;
    if (type == PT_BINARY) {
        out->Value.bin.cb = p->size;
        if (!(out->Value.bin.lpb = more(m, parent, p->size))) goto nomem;
        wab_bytes_copy(out->Value.bin.lpb, p->data, p->size);
        return 0;
    }
    if (type == PT_CLSID) {
        if (!(out->Value.lpguid = more(m, parent, 16))) goto nomem;
        wab_bytes_copy(out->Value.lpguid, p->data, 16);
        return 0;
    }
    if (type == PT_MV_BINARY) {
        SBinary *list = more(m, parent, (p->count ? p->count : 1) * (uint32_t)sizeof(SBinary));
        if (!list) goto nomem;
        const uint8_t *q = p->data;
        for (uint32_t i = 0; i < p->count; i++) {
            ULONG cb; wab_bytes_copy(&cb, q, 4);
            list[i].cb = cb;
            if (!(list[i].lpb = more(m, parent, cb))) goto nomem;
            wab_bytes_copy(list[i].lpb, q + 4, cb); q += 4 + cb;
        }
        out->Value.MVbin.cValues = p->count; out->Value.MVbin.lpbin = list;
        return 0;
    }
    if (type == PT_MV_LONG) {
        int32_t *list = more(m, parent, p->size ? p->size : 4);
        if (!list) goto nomem;
        wab_bytes_copy(list, p->data, p->size);
        out->Value.MVl.cValues = p->count; out->Value.MVl.lpl = list;
        return 0;
    }
    wab_bytes_copy(&out->Value, p->data, p->size < 8 ? p->size : 8);
    return 0;
nomem:
    out->ulPropTag = PROP_TAG(PT_ERROR, PROP_ID(p->tag)); out->Value.err = MAPI_E_NOT_ENOUGH_MEMORY;
    return -1;
}

HRESULT wab_get_props(const struct wab_bag *b, const SPropTagArray *tags, ULONG flags, ULONG *count, SPropValue **out, const struct wab_mem *m)
{
    if (!count || !out) return MAPI_E_INVALID_PARAMETER;
    *count = 0; *out = 0;
    ULONG n = tags ? tags->cValues : b->n;
    if (tags && !n) return MAPI_E_INVALID_PARAMETER;
    SPropValue *v = 0;
    if (m->alloc((n ? n : 1) * (ULONG)sizeof(SPropValue), (void **)&v) || !v) return MAPI_E_NOT_ENOUGH_MEMORY;
    for (ULONG i = 0; i < (n ? n : 1); i++) { v[i].ulPropTag = 0; v[i].dwAlignPad = 0; v[i].Value.li = 0; }
    int errors = 0;
    for (ULONG i = 0; i < n; i++) {
        ULONG tag = tags ? tags->aulPropTag[i] : b->p[i].tag;
        if (!tags && PROP_TYPE(tag) == PT_UNICODE && !(flags & MAPI_UNICODE)) tag = PROP_TAG(PT_STRING8, PROP_ID(tag));
        if (!tags && PROP_TYPE(tag) == PT_MV_UNICODE && !(flags & MAPI_UNICODE)) tag = PROP_TAG(PT_MV_STRING8, PROP_ID(tag));
        if (wab_emit(tags ? wab_bag_find(b, tag) : &b->p[i], tag, (flags & MAPI_UNICODE) != 0, &v[i], m, v)) errors = 1;
    }
    *count = n; *out = v;
    return errors ? MAPI_W_ERRORS_RETURNED : S_OK;
}
HRESULT wab_get_prop_list(const struct wab_bag *b, ULONG flags, SPropTagArray **out, const struct wab_mem *m)
{
    if (!out) return MAPI_E_INVALID_PARAMETER;
    SPropTagArray *t = 0;
    if (m->alloc(4 + (b->n ? b->n : 1) * 4, (void **)&t) || !t) return MAPI_E_NOT_ENOUGH_MEMORY;
    t->cValues = b->n;
    for (unsigned i = 0; i < b->n; i++) {
        ULONG tag = b->p[i].tag;
        if (!(flags & MAPI_UNICODE)) {
            if (PROP_TYPE(tag) == PT_UNICODE) tag = PROP_TAG(PT_STRING8, PROP_ID(tag));
            if (PROP_TYPE(tag) == PT_MV_UNICODE) tag = PROP_TAG(PT_MV_STRING8, PROP_ID(tag));
        }
        t->aulPropTag[i] = tag;
    }
    *out = t;
    return S_OK;
}

/* ---- restrictions ---- */
static int compare_value(const struct wab_prop *p, const SPropValue *v, int *order)
{
    ULONG t = PROP_TYPE(p->tag), vt = PROP_TYPE(v->ulPropTag);
    if (t == PT_UNICODE && (vt == PT_STRING8 || vt == PT_UNICODE)) {
        WCHAR *w = vt == PT_STRING8 ? wab_wdup_ansi(v->Value.lpszA ? v->Value.lpszA : "") : wab_wdup(v->Value.lpszW);
        if (!w) return -1;
        *order = wab_wcmp((const WCHAR *)p->data, w, 1);
        wab_heap_free(w);
        return 0;
    }
    if (t != vt) return -1;
    if (t == PT_LONG || t == PT_I2 || t == PT_BOOLEAN) {
        int32_t a = 0, b2 = t == PT_LONG ? v->Value.l : v->Value.i;
        wab_bytes_copy(&a, p->data, p->size);
        if (t != PT_LONG) a = (int16_t)a;
        *order = a < b2 ? -1 : a > b2;
        return 0;
    }
    if (t == PT_BINARY) {
        uint32_t n = p->size < v->Value.bin.cb ? p->size : v->Value.bin.cb;
        for (uint32_t i = 0; i < n; i++) if (p->data[i] != v->Value.bin.lpb[i]) { *order = p->data[i] < v->Value.bin.lpb[i] ? -1 : 1; return 0; }
        *order = p->size < v->Value.bin.cb ? -1 : p->size > v->Value.bin.cb;
        return 0;
    }
    return -1;
}
int wab_restrict(const struct wab_bag *b, const SRestriction *r, unsigned depth)
{
    if (!r || depth > 16) return -1;
    switch (r->rt) {
    case RES_AND: case RES_OR: {
        int any = 0;
        for (ULONG i = 0; i < r->res.resAnd.cRes; i++) {
            int x = wab_restrict(b, &r->res.resAnd.lpRes[i], depth + 1);
            if (x < 0) return -1;
            if (r->rt == RES_AND && !x) return 0;
            any |= x;
        }
        return r->rt == RES_AND ? 1 : any;
    }
    case RES_NOT: { int x = wab_restrict(b, r->res.resNot.lpRes, depth + 1); return x < 0 ? -1 : !x; }
    case RES_EXIST: return wab_bag_find(b, PROP_TAG(PT_UNSPECIFIED, PROP_ID(r->res.resExist.ulPropTag))) != 0;
    case RES_COMMENT: return r->res.resComment.lpRes ? wab_restrict(b, r->res.resComment.lpRes, depth + 1) : 1;
    case RES_CONTENT: {
        const SPropValue *v = r->res.resContent.lpProp;
        if (!v) return -1;
        const struct wab_prop *p = wab_bag_find(b, PROP_TAG(PT_UNSPECIFIED, PROP_ID(r->res.resContent.ulPropTag)));
        if (!p) return 0;
        ULONG level = r->res.resContent.ulFuzzyLevel, vt = PROP_TYPE(v->ulPropTag);
        if (PROP_TYPE(p->tag) != PT_UNICODE || (vt != PT_STRING8 && vt != PT_UNICODE)) return -1;
        WCHAR *w = vt == PT_STRING8 ? wab_wdup_ansi(v->Value.lpszA ? v->Value.lpszA : "") : wab_wdup(v->Value.lpszW);
        if (!w) return -1;
        int f = (level & FL_IGNORECASE) != 0, hit;
        if (level & FL_SUBSTRING) hit = wab_wfind((const WCHAR *)p->data, w, f, 0);
        else if (level & FL_PREFIX) hit = wab_wfind((const WCHAR *)p->data, w, f, 1);
        else hit = !wab_wcmp((const WCHAR *)p->data, w, f);
        wab_heap_free(w);
        return hit;
    }
    case RES_PROPERTY: {
        const SPropValue *v = r->res.resProperty.lpProp;
        if (!v) return -1;
        const struct wab_prop *p = wab_bag_find(b, PROP_TAG(PT_UNSPECIFIED, PROP_ID(r->res.resProperty.ulPropTag)));
        if (!p) return 0;
        int order;
        if (compare_value(p, v, &order)) return -1;
        switch (r->res.resProperty.relop) {
        case RELOP_LT: return order < 0;
        case RELOP_LE: return order <= 0;
        case RELOP_GT: return order > 0;
        case RELOP_GE: return order >= 0;
        case RELOP_EQ: return order == 0;
        case RELOP_NE: return order != 0;
        default: return -1;
        }
    }
    default: return -1;
    }
}
