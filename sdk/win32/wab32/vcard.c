/* wab32.dll: vCard files and named properties (NW-9, fx-gap61 round 3;
 * .wab import moved to wabfile.c in round 4). SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Behaviour: Microsoft WAB reference, IWABObject::VCardCreate ("The complete
 * file name must be specified. If the file already exists, it will be
 * overwritten."), VCardRetrieve (WAB_VCARD_FILE: lpszVCard is the path;
 * WAB_VCARD_STREAM: it holds the full contents of the vCard; a MailUser
 * object is created containing its properties), Import ("Imports a .wab file
 * into the user's Address Book", WABIMPORTPARAM), Backup ("This method is
 * not implemented"). Named properties: MAPI IMAPIProp::GetIDsFromNames /
 * GetNamesFromIDs (MAPI_CREATE, MAPI_W_ERRORS_RETURNED, PT_UNSPECIFIED tags,
 * PT_ERROR for unknown names; ids 0x8000-0xFFFE), Wine mapidefs.h MAPINAMEID.
 * The vCard and .wab readers/writers are Mail and News's own
 * (apps/mail/wab_format.c); records cross over the stored key=value form
 * (store.c, apps/mail/wab.c wab_from_people/wab_to_people). */
#define WAB_FORMAT_FREESTANDING 1
#include "internal.h"
#include "../../../apps/mail/wab_format.h"

static uint32_t slen(const char *s) { uint32_t n = 0; if (s) while (s[n]) n++; return n; }
static void scopy(char *d, uint32_t cap, const char *s)
{
    uint32_t n = slen(s);
    if (n >= cap) { n = cap - 1; while (n && ((unsigned char)s[n] & 0xc0) == 0x80) n--; }
    wab_bytes_copy(d, s, n); d[n] = 0;
}
static int key_is(const char *s, uint32_t n, const char *key) { return slen(key) == n && wab_bytes_equal(s, key, n); }

struct first { struct wab_contact *w; int have; };
static int take_first(void *ctx, const struct wab_contact *w)
{
    struct first *f = ctx;
    if (!f->have) { wab_bytes_copy(f->w, w, sizeof(*w)); f->have = 1; }
    return 0;
}

/* ---- stored record <-> interchange contact ---- */
void wab_contact_from_rec(const struct wab_rec *r, struct wab_contact *w)
{
    for (uint32_t i = 0; i < sizeof(*w); i++) ((uint8_t *)w)[i] = 0;
    scopy(w->display, sizeof(w->display), r->name); scopy(w->email, sizeof(w->email), r->email);
    for (const char *s = r->extra; *s;) {
        const char *end = s; while (*end && *end != '\t') end++;
        const char *eq = s; while (eq < end && *eq != '=') eq++;
        int known = 0;
        if (eq < end)
            for (unsigned f = 0; f < WAB_FIELDS; f++) {
                if (!key_is(s, (uint32_t)(eq - s), wab_field_keys[f])) continue;
                known = 1;
                uint32_t o = 0;
                for (const char *v = eq + 1; v < end && o + 1 < WAB_VALUE; v++) {
                    if (*v == '\\' && v + 1 < end) { v++; w->field[f][o++] = *v == 'n' ? '\n' : *v == 't' ? ' ' : *v; }
                    else w->field[f][o++] = *v;
                }
                w->field[f][o] = 0;
            }
        uint32_t used = slen(w->other), n = (uint32_t)(end - s);   /* a named property value: kept as stored */
        if (eq < end && !known && used + n + 2 < sizeof(w->other)) {
            if (used) w->other[used++] = '\t';
            wab_bytes_copy(w->other + used, s, n); w->other[used + n] = 0;
        }
        s = *end ? end + 1 : end;
    }
    if (r->phone[0] && !w->field[WAB_BUSINESS_PHONE][0] && !w->field[WAB_HOME_PHONE][0] && !w->field[WAB_MOBILE][0])
        scopy(w->field[WAB_BUSINESS_PHONE], WAB_VALUE, r->phone);
}
HRESULT wab_contact_to_rec(const struct wab_contact *w, struct wab_rec *r)
{
    for (uint32_t i = 0; i < sizeof(*r); i++) ((uint8_t *)r)[i] = 0;
    char name[96]; scopy(name, sizeof(name), w->display);
    if (!name[0] && (w->field[WAB_FIRST][0] || w->field[WAB_LAST][0])) {
        uint32_t o = 0;
        for (const char *p = w->field[WAB_FIRST]; *p && o + 1 < sizeof(name); p++) name[o++] = *p;
        if (w->field[WAB_FIRST][0] && w->field[WAB_LAST][0] && o + 1 < sizeof(name)) name[o++] = ' ';
        for (const char *p = w->field[WAB_LAST]; *p && o + 1 < sizeof(name); p++) name[o++] = *p;
        while (o && ((unsigned char)name[o] & 0xc0) == 0x80) o--;
        name[o] = 0;
    }
    if (!name[0]) scopy(name, sizeof(name), w->field[WAB_NICKNAME][0] ? w->field[WAB_NICKNAME] : w->email);
    for (char *p = name; *p; p++) if ((unsigned char)*p < 32 || *p == 127) *p = ' ';
    uint32_t lead = 0; while (name[lead] == ' ') lead++;
    if (!name[lead]) return MAPI_E_INVALID_PARAMETER;
    scopy(r->name, sizeof(r->name), name + lead);
    scopy(r->email, sizeof(r->email), w->email);
    for (char *p = r->email; *p; p++) if ((unsigned char)*p < 32 || *p == 127) *p = ' ';
    scopy(r->phone, sizeof(r->phone), wab_main_phone(w));
    for (char *p = r->phone; *p; p++) if ((unsigned char)*p < 32 || *p == 127) *p = ' ';
    uint32_t o = 0;
    for (unsigned f = 0; f < WAB_FIELDS; f++) {
        if (!w->field[f][0]) continue;
        char value[WAB_VALUE * 2]; uint32_t v = 0;
        for (const unsigned char *s = (const void *)w->field[f]; *s && v + 2 < sizeof(value); s++) {
            if (*s == '\\') { value[v++] = '\\'; value[v++] = '\\'; }
            else if (*s == '\n') { value[v++] = '\\'; value[v++] = 'n'; }
            else if (*s == '\r') continue;
            else value[v++] = (char)(*s < 32 || *s == 127 ? ' ' : *s);
        }
        while (v && value[v - 1] == ' ') v--;
        value[v] = 0;
        if (!v) continue;
        uint32_t k = slen(wab_field_keys[f]);
        if (o + (o ? 1 : 0) + k + 1 + v + 1 > WAB_EXTRA) return MAPI_E_TOO_BIG;
        if (o) r->extra[o++] = '\t';
        wab_bytes_copy(r->extra + o, wab_field_keys[f], k); o += k; r->extra[o++] = '=';
        wab_bytes_copy(r->extra + o, value, v + 1); o += v;
    }
    uint32_t k = slen(w->other);
    if (k) {
        if (o + (o ? 1 : 0) + k + 1 > WAB_EXTRA) return MAPI_E_TOO_BIG;
        if (o) r->extra[o++] = '\t';
        wab_bytes_copy(r->extra + o, w->other, k + 1);
    }
    return S_OK;
}
HRESULT wab_vcard_contact(const char *text, uint32_t n, struct wab_contact *w)
{
    struct first f = {w, 0};
    const char *p = text; uint32_t left = n;
    if (left >= 3 && (uint8_t)p[0] == 0xef && (uint8_t)p[1] == 0xbb && (uint8_t)p[2] == 0xbf) { p += 3; left -= 3; }
    int e = wab_read_vcard(p, left, take_first, &f);
    return e == -WAB_ENOMEM ? MAPI_E_NOT_ENOUGH_MEMORY : e < 0 || !f.have ? MAPI_E_INVALID_PARAMETER : S_OK;
}

/* ---- vCard ---- */
static char *vcard_named_lines(const char *dir, const struct wab_bag *b);
static HRESULT vcard_named_read(const char *dir, const char *text, uint32_t n, struct wab_bag *b);
HRESULT wab_vcard_write(const char *dir, const struct wab_bag *b, const char *path)
{
    if (!path || !path[0]) return MAPI_E_INVALID_PARAMETER;
    struct wab_rec *r = wab_heap(sizeof(*r));
    struct wab_contact *w = wab_heap(sizeof(*w));
    HRESULT hr = r && w ? wab_bag_to_rec(b, r) : MAPI_E_NOT_ENOUGH_MEMORY;
    char *text = 0; size_t n = 0;
    if (!hr) {
        wab_contact_from_rec(r, w);
        int e = wab_write_vcard(w, 1, &text, &n);
        hr = e == -WAB_ENOMEM ? MAPI_E_NOT_ENOUGH_MEMORY : e ? MAPI_E_CALL_FAILED : S_OK;
    }
    char *named = hr ? 0 : vcard_named_lines(dir, b), *joined = 0;
    if (named) {                                             /* the registered named properties go before END:VCARD */
        uint32_t k = slen(named), tail = 11;
        joined = n >= tail ? wab_heap((uint32_t)n + k + 1) : 0;
        if (!joined) hr = MAPI_E_NOT_ENOUGH_MEMORY;
        else {
            wab_bytes_copy(joined, text, (uint32_t)n - tail); wab_bytes_copy(joined + n - tail, named, k);
            wab_bytes_copy(joined + n - tail + k, text + n - tail, tail + 1); n += k;
        }
    }
    if (!hr) hr = wab_write_file(path, joined ? joined : text, (uint32_t)n);
    wab_heap_free(joined); wab_heap_free(named); wab_heap_free(text); wab_heap_free(w); wab_heap_free(r);
    return hr;
}
HRESULT wab_vcard_read(const char *dir, const char *text, uint32_t n, struct wab_bag *b)
{
    struct wab_contact *w = wab_heap(sizeof(*w));
    struct wab_rec *r = wab_heap(sizeof(*r));
    HRESULT hr = w && r ? wab_vcard_contact(text, n, w) : MAPI_E_NOT_ENOUGH_MEMORY;
    if (!hr) hr = wab_contact_to_rec(w, r);
    if (!hr) hr = wab_rec_to_bag(r, b);
    if (!hr) hr = vcard_named_read(dir, text, n, b);
    wab_heap_free(w); wab_heap_free(r);
    return hr;
}

/* ---- named properties ---- */
/* names.tsv: "CiukiOS Address Book Names 1", then per line
 * <id hex> TAB <GUID, 32 hex digits of its 16 bytes> TAB i|s TAB <decimal | UTF-8 name>. */
#define NAMES_HEADER "CiukiOS Address Book Names 1\n"
#define NAMES_MAX 512
struct name { uint16_t id; uint8_t guid[16]; uint8_t kind; int32_t number; char text[128]; };
struct names { unsigned count; struct name *n; };
static int hexval(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static void names_path(const char *dir, char out[300])
{
    uint32_t k = slen(dir);
    if (k + 11 >= 300) { out[0] = 0; return; }
    wab_bytes_copy(out, dir, k); out[k] = '\\'; wab_bytes_copy(out + k + 1, "names.tsv", 10);
}
static HRESULT names_load(const char *dir, struct names *t)
{
    t->count = 0; t->n = wab_heap(NAMES_MAX * (uint32_t)sizeof(struct name));
    if (!t->n) return MAPI_E_NOT_ENOUGH_MEMORY;
    char path[300]; char *data; uint32_t size;
    names_path(dir, path);
    HRESULT hr = path[0] ? wab_read_file(path, &data, &size, NAMES_MAX * 200 + 64) : MAPI_E_INVALID_PARAMETER;
    if (hr || !data) return hr;
    uint32_t h = slen(NAMES_HEADER);
    if (size < h || !wab_bytes_equal(data, NAMES_HEADER, h)) { wab_heap_free(data); return MAPI_E_CALL_FAILED; }
    for (char *line = data + h; *line && t->count < NAMES_MAX;) {
        char *end = line; while (*end && *end != '\n') end++;
        char save = *end; *end = 0;
        struct name *x = &t->n[t->count]; int ok = 1; uint32_t id = 0, i = 0;
        for (; ok && line[i] && line[i] != '\t'; i++) { int v = hexval(line[i]); if (v < 0 || i >= 4) ok = 0; else id = id << 4 | (uint32_t)v; }
        ok = ok && line[i] == '\t' && id >= WAB_NAMED_FIRST && id <= WAB_NAMED_LAST; i++;
        for (unsigned g = 0; ok && g < 16; g++) {
            int a = hexval(line[i + 2 * g]), b2 = a >= 0 ? hexval(line[i + 2 * g + 1]) : -1;
            if (a < 0 || b2 < 0) ok = 0; else x->guid[g] = (uint8_t)(a << 4 | b2);
        }
        if (ok) { i += 32; ok = line[i] == '\t' && (line[i + 1] == 'i' || line[i + 1] == 's') && line[i + 2] == '\t'; }
        if (ok) {
            x->id = (uint16_t)id; x->kind = line[i + 1] == 'i' ? MNID_ID : MNID_STRING;
            const char *v = line + i + 3;
            if (x->kind == MNID_ID) {
                int neg = *v == '-'; uint32_t num = 0; if (neg) v++;
                if (!*v) ok = 0;
                for (; ok && *v; v++) { if (*v < '0' || *v > '9') ok = 0; else num = num * 10 + (uint32_t)(*v - '0'); }
                x->number = neg ? -(int32_t)num : (int32_t)num;
            } else { if (!*v || slen(v) >= sizeof(x->text)) ok = 0; else scopy(x->text, sizeof(x->text), v); }
        }
        for (unsigned j = 0; ok && j < t->count; j++) if (t->n[j].id == x->id) ok = 0;
        if (ok) t->count++;
        *end = save; line = *end ? end + 1 : end;
    }
    wab_heap_free(data);
    return S_OK;
}
static HRESULT names_save(const char *dir, const struct names *t)
{
    uint32_t cap = t->count * 200 + 64, o = 0;
    char *p = wab_heap(cap), path[300];
    if (!p) return MAPI_E_NOT_ENOUGH_MEMORY;
    static const char HEX[] = "0123456789abcdef";
    uint32_t h = slen(NAMES_HEADER); wab_bytes_copy(p, NAMES_HEADER, h); o = h;
    for (unsigned i = 0; i < t->count; i++) {
        const struct name *x = &t->n[i];
        for (int s = 12; s >= 0; s -= 4) p[o++] = HEX[(x->id >> s) & 15];
        p[o++] = '\t';
        for (unsigned g = 0; g < 16; g++) { p[o++] = HEX[x->guid[g] >> 4]; p[o++] = HEX[x->guid[g] & 15]; }
        p[o++] = '\t'; p[o++] = x->kind == MNID_ID ? 'i' : 's'; p[o++] = '\t';
        if (x->kind == MNID_ID) {
            char t2[12]; int k = 0; uint32_t v = x->number < 0 ? 0u - (uint32_t)x->number : (uint32_t)x->number;
            do { t2[k++] = (char)('0' + v % 10); v /= 10; } while (v);
            if (x->number < 0) p[o++] = '-';
            while (k) p[o++] = t2[--k];
        } else { uint32_t k = slen(x->text); wab_bytes_copy(p + o, x->text, k); o += k; }
        p[o++] = '\n';
    }
    names_path(dir, path);
    HRESULT hr = path[0] ? wab_write_file(path, p, o) : MAPI_E_INVALID_PARAMETER;
    wab_heap_free(p);
    return hr;
}
/* The stored form of a MAPINAMEID (a string name as UTF-8); -1 unusable. */
static int name_of(const MAPINAMEID *m, struct name *x)
{
    if (!m || !m->lpguid || (m->ulKind != MNID_ID && m->ulKind != MNID_STRING)) return -1;
    wab_bytes_copy(x->guid, m->lpguid, 16); x->kind = (uint8_t)m->ulKind; x->number = 0; x->text[0] = 0;
    if (m->ulKind == MNID_ID) { x->number = m->Kind.lID; return 0; }
    if (!m->Kind.lpwstrName || !m->Kind.lpwstrName[0] || wab_w_to_utf8(m->Kind.lpwstrName, x->text, sizeof(x->text))) return -1;
    for (const char *p = x->text; *p; p++) if ((unsigned char)*p < 32 || *p == 127) return -1;
    return 0;
}
static int same_name(const struct name *a, const struct name *b)
{
    if (!wab_bytes_equal(a->guid, b->guid, 16) || a->kind != b->kind) return 0;
    if (a->kind == MNID_ID) return a->number == b->number;
    return slen(a->text) == slen(b->text) && wab_bytes_equal(a->text, b->text, slen(a->text));   /* MAPI string names are case-sensitive */
}
HRESULT wab_names_to_ids(const char *dir, ULONG count, MAPINAMEID **names, ULONG flags, SPropTagArray **out, const struct wab_mem *m)
{
    if (!out || (count && !names)) return MAPI_E_INVALID_PARAMETER;
    *out = 0;
    struct names t; char owner[300];
    int create = (flags & MAPI_CREATE) != 0;
    HRESULT hr = create ? wab_store_lock(dir, owner) : S_OK;
    if (hr) return hr;
    if ((hr = names_load(dir, &t))) { wab_heap_free(t.n); if (create) wab_store_unlock(dir, owner); return hr; }
    ULONG n = count ? count : t.count;                     /* no names: every registered name (MAPI) */
    SPropTagArray *tags = 0;
    if (m->alloc((ULONG)(sizeof(ULONG) * (n + 1)), (void **)&tags) || !tags) hr = MAPI_E_NOT_ENOUGH_MEMORY;
    int missing = 0, added = 0;
    for (ULONG i = 0; !hr && i < n; i++) {
        if (!count) { tags->aulPropTag[i] = PROP_TAG(PT_UNSPECIFIED, t.n[i].id); continue; }
        struct name want; int found = -1;
        if (name_of(names[i], &want)) { hr = MAPI_E_INVALID_PARAMETER; break; }
        for (unsigned j = 0; j < t.count && found < 0; j++) if (same_name(&t.n[j], &want)) found = (int)j;
        if (found < 0 && create) {
            uint32_t next = WAB_NAMED_FIRST;
            for (unsigned j = 0; j < t.count; j++) if (t.n[j].id >= next) next = t.n[j].id + 1u;
            if (next > WAB_NAMED_LAST || t.count >= NAMES_MAX) { hr = MAPI_E_TOO_BIG; break; }
            want.id = (uint16_t)next; t.n[t.count] = want; found = (int)t.count++; added = 1;
        }
        if (found < 0) { tags->aulPropTag[i] = PROP_TAG(PT_ERROR, 0); missing = 1; }
        else tags->aulPropTag[i] = PROP_TAG(PT_UNSPECIFIED, t.n[found].id);
    }
    if (!hr && added) hr = names_save(dir, &t);
    if (create) wab_store_unlock(dir, owner);
    wab_heap_free(t.n);
    if (hr) { if (tags) m->free(tags); return hr; }
    tags->cValues = n; *out = tags;
    return missing ? MAPI_W_ERRORS_RETURNED : S_OK;
}
HRESULT wab_ids_to_names(const char *dir, SPropTagArray **tags, const WAB_GUID *set, ULONG *count, MAPINAMEID ***out, const struct wab_mem *m)
{
    if (!tags || !count || !out) return MAPI_E_INVALID_PARAMETER;
    *count = 0; *out = 0;
    struct names t;
    HRESULT hr = names_load(dir, &t);
    if (hr) { wab_heap_free(t.n); return hr; }
    SPropTagArray *list = *tags, *made = 0;
    if (!list) {                                         /* every name, of one property set when one is given */
        unsigned k = 0;
        if (m->alloc((ULONG)(sizeof(ULONG) * (t.count + 1)), (void **)&made) || !made) { wab_heap_free(t.n); return MAPI_E_NOT_ENOUGH_MEMORY; }
        for (unsigned j = 0; j < t.count; j++) if (!set || wab_bytes_equal(t.n[j].guid, set, 16)) made->aulPropTag[k++] = PROP_TAG(PT_UNSPECIFIED, t.n[j].id);
        made->cValues = k; list = made;
    }
    MAPINAMEID **names = 0; int missing = 0;
    if (m->alloc((ULONG)(sizeof(void *) * (list->cValues + 1)), (void **)&names) || !names) hr = MAPI_E_NOT_ENOUGH_MEMORY;
    for (ULONG i = 0; !hr && i < list->cValues; i++) {
        names[i] = 0;
        int found = -1;
        for (unsigned j = 0; j < t.count && found < 0; j++) if (t.n[j].id == PROP_ID(list->aulPropTag[i])) found = (int)j;
        if (found < 0 || (set && !wab_bytes_equal(t.n[found].guid, set, 16))) { missing = 1; continue; }
        const struct name *x = &t.n[found];
        MAPINAMEID *id = 0; WAB_GUID *guid = 0;
        if (m->more(sizeof(*id), names, (void **)&id) || m->more(sizeof(*guid), names, (void **)&guid)) { hr = MAPI_E_NOT_ENOUGH_MEMORY; break; }
        wab_bytes_copy(guid, x->guid, 16);
        id->lpguid = guid; id->ulKind = x->kind;
        if (x->kind == MNID_ID) id->Kind.lID = x->number;
        else {
            WCHAR *w = wab_wdup_utf8(x->text, slen(x->text)), *copy = 0;
            uint32_t len = w ? wab_wlen(w) : 0;
            if (!w || m->more((len + 1) * 2, names, (void **)&copy)) { wab_heap_free(w); hr = MAPI_E_NOT_ENOUGH_MEMORY; break; }
            wab_bytes_copy(copy, w, (len + 1) * 2); wab_heap_free(w);
            id->Kind.lpwstrName = copy;
        }
        names[i] = id;
    }
    wab_heap_free(t.n);
    if (hr) { if (names) m->free(names); if (made) m->free(made); return hr; }
    if (made) *tags = made;
    *count = list->cValues; *out = names;
    return missing ? MAPI_W_ERRORS_RETURNED : S_OK;
}

/* ---- named properties through vCards (fx-gap61 round 4) ----
 * Microsoft WAB reference, "Importing and Exporting Named Properties
 * Through vCards": a program registers its property set GUID as a key under
 * HKEY_LOCAL_MACHINE\Software\Microsoft\WAB\WAB4\NamedVCardProps, and under
 * it each "X-..." vCard type with the property's name as the data: a DWORD
 * for a numeric name (MNID_ID), a string for a string name (MNID_STRING).
 * The page's example .reg file holds them as values of the GUID key; its
 * text also describes them as subkeys named "X-..." holding the name, so a
 * subkey's default value is read the same way. Only PT_TSTRING properties
 * are exchanged ("At present, the engine is limited to handling only named
 * properties of type PT_TSTRING"): VCardCreate writes "X-...:value" for each
 * registered name the contact holds, VCardRetrieve stores each registered
 * X- type it finds in the named property (created in names.tsv if needed). */
extern LONG W32API RegOpenKeyExA(DWORD, const char *, DWORD, DWORD, DWORD *);
extern LONG W32API RegEnumKeyExA(DWORD, DWORD, char *, DWORD *, DWORD *, char *, DWORD *, void *);
extern LONG W32API RegEnumValueA(DWORD, DWORD, char *, DWORD *, DWORD *, DWORD *, void *, DWORD *);
extern LONG W32API RegQueryValueExA(DWORD, const char *, void *, DWORD *, void *, DWORD *);
extern LONG W32API RegCloseKey(DWORD);
#define VPROPS_MAX 64
#define HKLM 0x80000002u
struct vprop { struct name name; char tag[256]; };
/* "{25EF2AE0-2E08-11d1-9ABB-00A0C91F9C8B}" as the bytes of a GUID in memory (Data1-3 little-endian). */
static int guid_parse(const char *s, uint8_t g[16])
{
    if (slen(s) != 38 || s[0] != '{' || s[37] != '}' || s[9] != '-' || s[14] != '-' || s[19] != '-' || s[24] != '-') return -1;
    uint8_t b[16]; unsigned k = 0;
    for (unsigned i = 1; i < 37 && k < 16; i++) {
        if (i == 9 || i == 14 || i == 19 || i == 24) continue;
        int hi = hexval(s[i]), lo = hexval(s[i + 1]);
        if (hi < 0 || lo < 0) return -1;
        b[k++] = (uint8_t)(hi << 4 | lo); i++;
    }
    if (k != 16) return -1;
    g[0] = b[3]; g[1] = b[2]; g[2] = b[1]; g[3] = b[0]; g[4] = b[5]; g[5] = b[4]; g[6] = b[7]; g[7] = b[6];
    for (unsigned i = 8; i < 16; i++) g[i] = b[i];
    return 0;
}
static int fold_prefix(const char *a, const char *b) { for (; *b; a++, b++) if ((*a | 32) != (*b | 32)) return 0; return 1; }   /* ASCII letters, digits and "-" */
static int text_clean_names(const char *s) { for (; *s; s++) if ((unsigned char)*s < 32 || *s == 127) return 0; return 1; }
static int vtag_ok(const char *t) { if (slen(t) < 3 || (t[0] | 32) != 'x' || t[1] != '-') return 0; for (; *t; t++) if (*t <= ' ' || *t == ':' || *t == ';' || (unsigned char)*t >= 127) return 0; return 1; }
static void vprop_add(struct vprop *out, unsigned *n, const uint8_t guid[16], const char *tag, DWORD type, const void *data, DWORD size)
{
    if (*n >= VPROPS_MAX || !vtag_ok(tag) || slen(tag) >= sizeof(out[0].tag)) return;
    struct vprop *v = &out[*n];
    for (uint32_t i = 0; i < sizeof(*v); i++) ((uint8_t *)v)[i] = 0;
    wab_bytes_copy(v->name.guid, guid, 16); scopy(v->tag, sizeof(v->tag), tag);
    if (type == 4 && size == 4) { v->name.kind = MNID_ID; wab_bytes_copy(&v->name.number, data, 4); }
    else if (type == 1 && size > 1 && size <= sizeof(v->name.text) && !((const char *)data)[size - 1]) { v->name.kind = MNID_STRING; scopy(v->name.text, sizeof(v->name.text), data); if (!text_clean_names(v->name.text)) return; }
    else return;
    ++*n;
}
static unsigned vcard_props(struct vprop *out)
{
    unsigned n = 0; DWORD root;
    if (RegOpenKeyExA(HKLM, "Software\\Microsoft\\WAB\\WAB4\\NamedVCardProps", 0, 0x20019 /* KEY_READ */, &root)) return 0;
    char set[64];
    for (DWORD i = 0; n < VPROPS_MAX; i++) {
        DWORD len = sizeof(set); uint8_t guid[16]; DWORD key;
        if (RegEnumKeyExA(root, i, set, &len, 0, 0, 0, 0)) break;
        if (guid_parse(set, guid) || RegOpenKeyExA(root, set, 0, 0x20019, &key)) continue;
        char name[256]; uint8_t data[260];
        for (DWORD j = 0; n < VPROPS_MAX; j++) {                       /* "X-..."=dword:... or "X-..."="NAME" */
            DWORD nlen = sizeof(name), type = 0, size = sizeof(data);
            LONG r = RegEnumValueA(key, j, name, &nlen, 0, &type, data, &size);
            if (r == 259 /* ERROR_NO_MORE_ITEMS */ || r == 2) break;
            if (!r && name[0]) vprop_add(out, &n, guid, name, type, data, size);
        }
        for (DWORD j = 0; n < VPROPS_MAX; j++) {                       /* or subkeys named "X-..." holding the name */
            DWORD nlen = sizeof(name), sub, type = 0, size = sizeof(data);
            if (RegEnumKeyExA(key, j, name, &nlen, 0, 0, 0, 0)) break;
            if (RegOpenKeyExA(key, name, 0, 0x20019, &sub)) continue;
            if (!RegQueryValueExA(sub, "", 0, &type, data, &size)) vprop_add(out, &n, guid, name, type, data, size);
            RegCloseKey(sub);
        }
        RegCloseKey(key);
    }
    RegCloseKey(root);
    return n;
}
/* The id of a registered name in names.tsv (created under the store lock when create is set); 0 when absent. */
static uint16_t name_id(const char *dir, const struct name *want, int create)
{
    MAPINAMEID m; WAB_GUID g; WCHAR *w = 0;
    wab_bytes_copy(&g, want->guid, 16);
    m.lpguid = &g; m.ulKind = want->kind;
    if (want->kind == MNID_ID) m.Kind.lID = want->number;
    else { if (!(w = wab_wdup_utf8(want->text, slen(want->text)))) return 0; m.Kind.lpwstrName = w; }
    MAPINAMEID *list[1] = {&m}; SPropTagArray *tags = 0;
    struct wab_mem mem = {wab_allocate_buffer, wab_allocate_more, wab_free_buffer};
    HRESULT hr = wab_names_to_ids(dir, 1, list, create ? MAPI_CREATE : 0, &tags, &mem);
    uint16_t id = !hr && tags && PROP_TYPE(tags->aulPropTag[0]) != PT_ERROR ? (uint16_t)PROP_ID(tags->aulPropTag[0]) : 0;
    if (tags) wab_free_buffer(tags);
    wab_heap_free(w);
    return id;
}
static int need_qp(const char *s) { for (; *s; s++) if ((unsigned char)*s >= 127 || (unsigned char)*s < 32 || *s == '=') return 1; return 0; }
/* The vCard lines of the registered named properties a bag holds ("X-TAG:value\r\n", quoted-printable when needed). */
static char *vcard_named_lines(const char *dir, const struct wab_bag *b)
{
    struct vprop *v = wab_heap(VPROPS_MAX * (uint32_t)sizeof(*v));
    if (!v) return 0;
    unsigned n = dir && dir[0] ? vcard_props(v) : 0;
    uint32_t cap = 64 + n * (256 + 3 * 1024 + 80), o = 0;
    char *out = n ? wab_heap(cap) : 0;
    char *value = n ? wab_heap(1024) : 0;
    static const char HEX[] = "0123456789ABCDEF";
    for (unsigned i = 0; out && value && i < n; i++) {
        uint16_t id = name_id(dir, &v[i].name, 0);
        const WCHAR *w = id ? wab_bag_wstr(b, PROP_TAG(PT_UNICODE, id)) : 0;
        if (!w || wab_w_to_utf8(w, value, 1024) || !value[0]) continue;
        uint32_t k = slen(v[i].tag); wab_bytes_copy(out + o, v[i].tag, k); o += k;
        if (!need_qp(value)) { out[o++] = ':'; k = slen(value); wab_bytes_copy(out + o, value, k); o += k; }
        else {
            const char *p = ";CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE:"; k = slen(p); wab_bytes_copy(out + o, p, k); o += k;
            uint32_t column = slen(v[i].tag) + k;
            for (const unsigned char *s = (const void *)value; *s; s++) {
                if (column > 72) { out[o++] = '='; out[o++] = '\r'; out[o++] = '\n'; column = 0; }   /* soft line break */
                if (*s >= 127 || *s < 32 || *s == '=') { out[o++] = '='; out[o++] = HEX[*s >> 4]; out[o++] = HEX[*s & 15]; column += 3; }
                else { out[o++] = (char)*s; column++; }
            }
        }
        out[o++] = '\r'; out[o++] = '\n';
    }
    if (out) out[o] = 0;
    wab_heap_free(value); wab_heap_free(v);
    if (out && !o) { wab_heap_free(out); out = 0; }
    return out;
}
/* Each registered X- type of the first card into its named property. */
static HRESULT vcard_named_read(const char *dir, const char *text, uint32_t n, struct wab_bag *b)
{
    struct vprop *v = wab_heap(VPROPS_MAX * (uint32_t)sizeof(*v));
    if (!v) return MAPI_E_NOT_ENOUGH_MEMORY;
    unsigned count = dir && dir[0] ? vcard_props(v) : 0;
    char *value = count ? wab_heap(2048) : 0;
    HRESULT hr = S_OK;
    for (uint32_t at = 0; count && value && at < n && !hr;) {
        uint32_t end = at; while (end < n && text[end] != '\n') end++;
        uint32_t stop = end > at && text[end - 1] == '\r' ? end - 1 : end;
        const char *line = text + at; uint32_t len = stop - at;
        at = end < n ? end + 1 : n;
        if (len >= 9 && (line[0] | 32) == 'e' && (line[1] | 32) == 'n' && (line[2] | 32) == 'd' && line[3] == ':') break;   /* END:VCARD */
        uint32_t colon = 0; while (colon < len && line[colon] != ':') colon++;
        if (colon == len) continue;
        uint32_t name_end = 0; while (name_end < colon && line[name_end] != ';') name_end++;
        int qp = 0;
        for (uint32_t p = name_end; p + 16 <= colon; p++) if ((line[p] | 32) == 'q' && fold_prefix(line + p, "QUOTED-PRINTABLE")) qp = 1;
        for (unsigned i = 0; i < count; i++) {
            if (slen(v[i].tag) != name_end || !fold_prefix(line, v[i].tag)) continue;
            uint32_t o = 0;
            const char *p = line + colon + 1; uint32_t left = len - colon - 1;
            for (;;) {                                           /* quoted-printable soft breaks continue on the next line */
                for (uint32_t k = 0; k < left && o + 1 < 2048; k++) {
                    if (qp && p[k] == '=' && k + 1 == left) break;                       /* soft line break */
                    if (qp && p[k] == '=' && k + 2 < left && hexval(p[k + 1]) >= 0 && hexval(p[k + 2]) >= 0) { value[o++] = (char)(hexval(p[k + 1]) << 4 | hexval(p[k + 2])); k += 2; }
                    else value[o++] = p[k];
                }
                if (!(qp && left && p[left - 1] == '=') || at >= n) break;
                uint32_t e2 = at; while (e2 < n && text[e2] != '\n') e2++;
                uint32_t s2 = e2 > at && text[e2 - 1] == '\r' ? e2 - 1 : e2;
                p = text + at; left = s2 - at; at = e2 < n ? e2 + 1 : n;
            }
            value[o] = 0;
            for (char *c = value; *c; c++) if ((unsigned char)*c < 32 && *c != '\n') *c = ' ';
            uint16_t id = value[0] ? name_id(dir, &v[i].name, 1) : 0;
            if (id) hr = wab_bag_set_utf8(b, PROP_TAG(PT_UNICODE, id), value);
            break;
        }
    }
    wab_heap_free(value); wab_heap_free(v);
    return hr;
}
