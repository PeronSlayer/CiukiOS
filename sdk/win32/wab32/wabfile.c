/* wab32.dll: binary .wab files (NW-9, fx-gap61 round 4): IWABObject::Import
 * with distribution lists, and a program's own Address Book file
 * (WAB_PARAM.szFileName) read and written back.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Behaviour: Microsoft WAB reference, WABOpen ("szFileName ... the WAB file
 * to open"; the file is the address book the program works on, so its
 * changes go back into it) and IWABObject::Import ("Imports a .wab file
 * into the user's Address Book"; MAPI_DIALOG "a dialog box with a progress
 * bar"). The program's file keeps a working store beside it,
 * "<file>.ciukiwab" (store.c's format, with its lock): the file is read
 * into it when the store is new or the file changed since the store last
 * wrote or read it (source.sum: size and FNV-1a hash), and every save of
 * the store writes the file again (wab_format.c wab_write_binary: unchanged
 * records byte for byte, the record ids of the file kept as entry ids). */
#define WAB_FORMAT_FREESTANDING 1
#include "internal.h"
#include "../../../apps/mail/wab_format.h"
extern BOOL W32API MoveFileA(const char *, const char *);

#define WAB_SUFFIX ".ciukiwab"
#define WAB_FILE_LIMIT (32u << 20)
static uint32_t slen(const char *s) { uint32_t n = 0; if (s) while (s[n]) n++; return n; }
static int join(char *d, uint32_t cap, const char *a, const char *b)
{
    uint32_t x = slen(a), y = slen(b);
    if (x + y + 1 > cap) return -1;
    wab_bytes_copy(d, a, x); wab_bytes_copy(d + x, b, y + 1);
    return 0;
}
static int fold_equal(const char *a, const char *b)
{
    while (*a && (*a == *b || ((*a | 32) == (*b | 32) && (*a | 32) >= 'a' && (*a | 32) <= 'z'))) { a++; b++; }
    return !*a && !*b;
}
static int text_clean(const char *s) { for (; *s; s++) if ((unsigned char)*s < 32 || *s == 127) return 0; return 1; }

/* ---- reading a .wab file into records and groups ---- */
struct gather {
    struct wab_rec *rec; uint32_t *rec_file_id; unsigned contacts, cap;
    struct wab_grp *grp; uint32_t *grp_file_id; unsigned groups;
    unsigned bad;
};
static int gather_contact(void *ctx, uint32_t id, const struct wab_contact *w)
{
    struct gather *g = ctx;
    if (g->contacts == g->cap) {
        if (g->cap >= WAB_CONTACTS) { g->bad++; return 0; }
        unsigned cap = g->cap ? g->cap * 2 : 32;
        struct wab_rec *rec = wab_heap(cap * (uint32_t)sizeof(*rec));
        uint32_t *ids = wab_heap(cap * 4u);
        if (!rec || !ids) { wab_heap_free(rec); wab_heap_free(ids); return -WAB_ENOMEM; }
        wab_bytes_copy(rec, g->rec, g->contacts * (uint32_t)sizeof(*rec)); wab_bytes_copy(ids, g->rec_file_id, g->contacts * 4u);
        wab_heap_free(g->rec); wab_heap_free(g->rec_file_id); g->rec = rec; g->rec_file_id = ids; g->cap = cap;
    }
    if (wab_contact_to_rec(w, &g->rec[g->contacts])) { g->bad++; return 0; }
    g->rec_file_id[g->contacts++] = id;
    return 0;
}
static int gather_list(void *ctx, uint32_t id, const struct wab_list *l)
{
    struct gather *g = ctx;
    if (!g->grp && (!(g->grp = wab_heap(WAB_GROUPS * (uint32_t)sizeof(struct wab_grp))) || !(g->grp_file_id = wab_heap(WAB_GROUPS * 4u)))) return -WAB_ENOMEM;
    if (g->groups >= WAB_GROUPS || !text_clean(l->name) || slen(l->name) >= sizeof(g->grp[0].name)) { g->bad++; return 0; }
    for (unsigned i = 0; i < g->groups; i++) if (fold_equal(g->grp[i].name, l->name)) { g->bad++; return 0; }   /* group names are unique */
    struct wab_grp *x = &g->grp[g->groups];
    for (uint32_t i = 0; i < sizeof(*x); i++) ((uint8_t *)x)[i] = 0;
    wab_bytes_copy(x->name, l->name, slen(l->name) + 1);
    for (unsigned i = 0; i < l->count && x->count < WAB_MEMBERS; i++) wab_bytes_copy(x->member[x->count++], l->member[i], 256);
    g->bad += l->dropped;
    g->grp_file_id[g->groups++] = id;
    return 0;
}
static void gather_free(struct gather *g)
{
    wab_heap_free(g->rec); wab_heap_free(g->rec_file_id); wab_heap_free(g->grp); wab_heap_free(g->grp_file_id);
    for (uint32_t i = 0; i < sizeof(*g); i++) ((uint8_t *)g)[i] = 0;
}
static HRESULT gather_file(const char *data, uint32_t n, struct gather *g, unsigned *skipped)
{
    struct wab_binary_sink sink = {g, gather_contact, gather_list};
    unsigned bad = 0;
    int e = wab_read_binary_records((const unsigned char *)data, n, &sink, &bad);
    if (skipped) *skipped = bad + g->bad;
    if (e < 0) { gather_free(g); return e == -WAB_ENOMEM ? MAPI_E_NOT_ENOUGH_MEMORY : MAPI_E_INVALID_PARAMETER; }
    return S_OK;
}

/* ---- IWABObject::Import ---- */
HRESULT wab_import_binary(const char *dir, const char *data, uint32_t n, struct wab_import_progress *progress, unsigned *added, unsigned *skipped)
{
    *added = 0; *skipped = 0;
    if (!wab_is_binary((const unsigned char *)data, n)) return MAPI_E_INVALID_PARAMETER;
    struct gather g = {0};
    HRESULT hr = gather_file(data, n, &g, skipped);
    if (hr) return hr;
    unsigned total = g.contacts + g.groups, done = 0;
    if (progress) progress->step(progress, 0, total);
    char owner[300]; struct wab_store st = {0};
    if (!total) { gather_free(&g); return S_OK; }
    if ((hr = wab_store_lock(dir, owner))) { gather_free(&g); return hr; }
    if (!(hr = wab_store_load(dir, &st))) {
        unsigned contacts = 0, groups = 0;
        for (unsigned i = 0; !hr && i < g.contacts; i++, done++) {
            int dup = 0;
            for (unsigned j = 0; j < st.contacts && !dup; j++) dup = fold_equal(st.rec[j].name, g.rec[i].name) && fold_equal(st.rec[j].email, g.rec[i].email);
            unsigned at;
            if (dup) ++*skipped;
            else if ((hr = wab_store_add_contact(&st, &g.rec[i], &at)) == MAPI_E_TOO_BIG) { hr = S_OK; ++*skipped; }
            else if (!hr) contacts++;
            if (progress && !((done + 1) % 16)) progress->step(progress, done + 1, total);
        }
        /* Lists after the contacts their members name; a group whose name is taken is skipped. */
        for (unsigned i = 0; !hr && i < g.groups; i++, done++) {
            int taken = 0;
            for (unsigned j = 0; j < st.groups && !taken; j++) taken = fold_equal(st.grp[j].name, g.grp[i].name);
            unsigned at;
            if (taken) ++*skipped;
            else if ((hr = wab_store_add_group(&st, &at)) == MAPI_E_TOO_BIG) { hr = S_OK; ++*skipped; }
            else if (!hr) { uint32_t id = st.grp[at].id; st.grp[at] = g.grp[i]; st.grp[at].id = id; groups++; }
        }
        if (!hr && (contacts || groups)) hr = wab_store_save(dir, &st, contacts != 0, groups != 0);
        if (!hr) *added = contacts + groups;
        wab_store_free(&st);
    }
    wab_store_unlock(dir, owner);
    gather_free(&g);
    if (progress) progress->step(progress, total, total);
    return hr;
}

/* ---- a program's own .wab file ---- */
static uint64_t fnv(const char *d, uint32_t n)
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint32_t i = 0; i < n; i++) { h ^= (uint8_t)d[i]; h *= 0x100000001b3ull; }
    return h;
}
static void stamp_text(char out[40], const char *data, uint32_t n)
{
    static const char HEX[] = "0123456789abcdef";
    uint64_t h = fnv(data, n); uint32_t o = 0; char t[12]; int k = 0; uint32_t v = n;
    do { t[k++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (k) out[o++] = t[--k];
    out[o++] = ' ';
    for (int i = 15; i >= 0; i--) out[o++] = HEX[(h >> (4 * i)) & 15];
    out[o++] = '\n'; out[o] = 0;
}
/* The file a store belongs to: the store path without ".ciukiwab"; -1 for the user's own book. */
int wab_store_file(const char *dir, char file[260])
{
    uint32_t n = slen(dir), k = slen(WAB_SUFFIX);
    if (n <= k || n - k >= 260 || !wab_bytes_equal(dir + n - k, WAB_SUFFIX, k)) return -1;
    wab_bytes_copy(file, dir, n - k); file[n - k] = 0;
    return 0;
}
static HRESULT write_stamp(const char *dir, const char *data, uint32_t n)
{
    char path[300], text[40];
    if (join(path, sizeof(path), dir, "\\source.sum")) return MAPI_E_INVALID_PARAMETER;
    stamp_text(text, data, n);
    return wab_write_file(path, text, slen(text));
}
static int stamp_matches(const char *dir, const char *data, uint32_t n)
{
    char path[300], want[40], *have; uint32_t size;
    if (join(path, sizeof(path), dir, "\\source.sum") || wab_read_file(path, &have, &size, 64) || !have) return 0;
    stamp_text(want, data, n);
    int same = size == slen(want) && wab_bytes_equal(have, want, size);
    wab_heap_free(have);
    return same;
}
/* Writes the store into the program's file (under the store lock). */
HRESULT wab_file_write_back(const char *dir, const struct wab_store *st)
{
    char file[260];
    if (wab_store_file(dir, file)) return S_OK;
    char *old = 0; uint32_t old_n = 0;
    HRESULT hr = wab_read_file(file, &old, &old_n, WAB_FILE_LIMIT);
    if (hr) return hr;
    if (old && !wab_is_binary((const unsigned char *)old, old_n)) { wab_heap_free(old); return MAPI_E_INVALID_PARAMETER; }   /* never overwrite another kind of file */
    unsigned count = st->contacts + st->groups;
    struct wab_binary_object *obj = wab_heap((count ? count : 1) * (uint32_t)sizeof(*obj));
    struct wab_contact *w = wab_heap((st->contacts ? st->contacts : 1) * (uint32_t)sizeof(*w));
    struct wab_list *l = wab_heap((st->groups ? st->groups : 1) * (uint32_t)sizeof(*l));
    if (!obj || !w || !l) hr = MAPI_E_NOT_ENOUGH_MEMORY;
    uint32_t top = 0;
    for (unsigned i = 0; !hr && i < st->contacts; i++) {
        wab_contact_from_rec(&st->rec[i], &w[i]);
        obj[i].id = st->rec[i].id; obj[i].contact = &w[i]; obj[i].list = 0;
        if (st->rec[i].id > top) top = st->rec[i].id;
    }
    for (unsigned i = 0; !hr && i < st->groups; i++) if (st->grp[i].id > top) top = st->grp[i].id;
    for (unsigned i = 0; !hr && i < st->groups; i++) {
        const struct wab_grp *g = &st->grp[i];
        wab_bytes_copy(l[i].name, g->name, sizeof(l[i].name));
        l[i].count = g->count < WAB_LIST_MEMBERS ? g->count : WAB_LIST_MEMBERS; l[i].dropped = 0;
        wab_bytes_copy(l[i].member, g->member, l[i].count * 256u);
        uint32_t id = g->id;                              /* a record id of the file is one object's: a group sharing a contact's gets a free one */
        for (unsigned j = 0; j < st->contacts && id; j++) if (st->rec[j].id == id) id = 0;
        for (unsigned j = 0; j < i && id; j++) if (obj[st->contacts + j].id == id) id = 0;
        if (!id) id = ++top;
        obj[st->contacts + i].id = id; obj[st->contacts + i].contact = 0; obj[st->contacts + i].list = &l[i];
    }
    unsigned char *out = 0; size_t n = 0;
    if (!hr) {
        int e = wab_write_binary((const unsigned char *)old, old_n, obj, count, &out, &n);
        hr = e == -WAB_ENOMEM ? MAPI_E_NOT_ENOUGH_MEMORY : e ? MAPI_E_CALL_FAILED : n > WAB_FILE_LIMIT ? MAPI_E_TOO_BIG : S_OK;
    }
    if (!hr) {
        /* A whole new file, then moved over the old one (Windows 98 MoveFileEx cannot replace). */
        char temp[270], backup[270];
        if (join(temp, sizeof(temp), file, ".tmp") || join(backup, sizeof(backup), file, ".bak")) hr = MAPI_E_INVALID_PARAMETER;
        if (!hr) hr = wab_write_file(temp, out, (uint32_t)n);
        if (!hr) {
            DeleteFileA(backup);
            int had = old != 0;
            if (had && !MoveFileA(file, backup)) hr = MAPI_E_NO_ACCESS;
            else if (!MoveFileA(temp, file)) { if (had) MoveFileA(backup, file); hr = MAPI_E_NO_ACCESS; }
            else if (had) DeleteFileA(backup);
            if (hr) DeleteFileA(temp);
        }
        if (!hr) hr = write_stamp(dir, (const char *)out, (uint32_t)n);
    }
    wab_heap_free(out); wab_heap_free(obj); wab_heap_free(w); wab_heap_free(l); wab_heap_free(old);
    return hr;
}
/* WABOpen with a file: the store follows the file when the file is newer
 * than what the store last saw; a missing file is created from the store. */
HRESULT wab_file_open(const char *file, const char *dir)
{
    char owner[300];
    HRESULT hr = wab_store_lock(dir, owner);
    if (hr) return hr;
    char *data = 0; uint32_t n = 0;
    struct wab_store st = {0};
    hr = wab_read_file(file, &data, &n, WAB_FILE_LIMIT);
    if (!hr && data && !wab_is_binary((const unsigned char *)data, n)) hr = MAPI_E_INVALID_PARAMETER;   /* not a Windows Address Book file */
    if (!hr && !(hr = wab_store_load(dir, &st))) {
        if (!data) hr = wab_file_write_back(dir, &st);                    /* a new address book file */
        else if (!stamp_matches(dir, data, n)) {
            struct gather g = {0}; unsigned skipped;
            if (!(hr = gather_file(data, n, &g, &skipped))) {
                /* The file's record ids become the entry ids; one that is not usable gets a new id. */
                uint32_t top = 0;
                for (unsigned i = 0; i < g.contacts; i++) if (g.rec_file_id[i] <= WAB_ID_MAX && g.rec_file_id[i] > top) top = g.rec_file_id[i];
                for (unsigned i = 0; i < g.groups; i++) if (g.grp_file_id[i] <= WAB_ID_MAX && g.grp_file_id[i] > top) top = g.grp_file_id[i];
                uint32_t next = top + 1 > st.next_id ? top + 1 : st.next_id, next_group = top + 1 > st.next_group ? top + 1 : st.next_group;
                for (unsigned i = 0; i < g.contacts; i++) {
                    uint32_t id = g.rec_file_id[i];
                    for (unsigned j = 0; j < i && id; j++) if (g.rec[j].id == id) id = 0;
                    if (!id || id > WAB_ID_MAX) id = next++;
                    g.rec[i].id = id;
                }
                for (unsigned i = 0; i < g.groups; i++) {
                    uint32_t id = g.grp_file_id[i];
                    for (unsigned j = 0; j < i && id; j++) if (g.grp[j].id == id) id = 0;
                    if (!id || id > WAB_ID_MAX) id = next_group++;
                    g.grp[i].id = id;
                }
                if (next > WAB_ID_MAX + 1u || next_group > WAB_ID_MAX + 1u) hr = MAPI_E_TOO_BIG;
                wab_store_free(&st);
                st.contacts = g.contacts; st.rec = g.rec; st.groups = g.groups;
                st.grp = g.grp ? g.grp : wab_heap(WAB_GROUPS * (uint32_t)sizeof(struct wab_grp));
                st.next_id = next; st.next_group = next_group;
                g.rec = 0; g.grp = 0;
                if (!hr && !st.grp) hr = MAPI_E_NOT_ENOUGH_MEMORY;
                if (!hr) hr = wab_store_save_only(dir, &st, 1, 1);
                if (!hr) hr = write_stamp(dir, data, n);
                gather_free(&g);
            }
        }
        wab_store_free(&st);
    }
    wab_heap_free(data);
    wab_store_unlock(dir, owner);
    return hr;
}
