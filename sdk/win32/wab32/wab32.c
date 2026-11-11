/* wab32.dll: WABOpen, IWABObject, IAddrBook, the Address Book container,
 * mail users, distribution lists and WABCreateIProp (fx-bc-net7 round 4).
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Vtable orders: mingw-w64 wabapi.h (IWABObject), wabiab.h (IAddrBook),
 * wabdefs.h (IMAPIProp, IMAPIContainer, IABContainer, IDistList, IMailUser),
 * wabutil.h (IPropData). Behaviour: the MAPI reference on Microsoft Learn
 * (IAddrBook::OpenEntry/ResolveName/CreateOneOff/GetPAB/GetSearchPath/
 * PrepareRecips, IABContainer::CreateEntry with CREATE_CHECK_DUP_STRICT,
 * CREATE_CHECK_DUP_LOOSE and CREATE_REPLACE checked at SaveChanges, which
 * returns MAPI_E_COLLISION; IMAPIProp::SetProps problem arrays) and the WAB
 * documentation of WABOpen/WABOpenEx (the caller's allocators). The store
 * is the user's CiukiOS Address Book (store.c). Methods that show Windows
 * dialogs (Address, Details, NewEntry, Find, VCardDisplay) are not provided
 * and return MAPI_E_NO_SUPPORT. */
#include "internal.h"

#define IPROP_READWRITE_VALUE 2u
#define MAPI_E_COMPUTED_VALUE ((HRESULT)0x8004011a)          /* MAPI_E_COMPUTED */
#define MAPI_W_PARTIAL_COMPLETION_VALUE ((HRESULT)0x00040680) /* MAPI_W_PARTIAL_COMPLETION */
static uint32_t text_len(const char *s) { uint32_t n = 0; while (s[n]) n++; return n; }
static int has_char(const char *s, char c) { for (; *s; s++) if (*s == c) return 1; return 0; }
static const char *find_text(const char *s, const char *needle)
{
    uint32_t n = text_len(needle);
    for (; *s; s++) if (wab_bytes_equal(s, needle, n)) return s;
    return 0;
}
enum { E_WABOBJ, E_ADRBOOK, E_CONTAINER, E_MAILUSER, E_DISTLIST, E_PROPDATA };
struct entry {
    const void *const *vt;
    LONG refs;
    struct wab_session *s;
    unsigned kind;
    struct wab_bag bag;
    int writable, is_new, oneoff;
    ULONG create_flags, access;
    struct wab_mem mem;                 /* the session's, or WABCreateIProp's */
    struct wab_rec original;            /* an existing contact as it was read */
    char group[96];                     /* an existing group's stored name */
    unsigned members;
    char (*member)[256];
};
typedef struct entry E;
static const void *const wabobj_vtbl[16], *const adrbook_vtbl[32], *const container_vtbl[23], *const mailuser_vtbl[14], *const propdata_vtbl[18];

/* ---- sessions and objects ---- */
void wab_session_ref(struct wab_session *s) { s->refs++; }
void wab_session_unref(struct wab_session *s) { if (s && !--s->refs) wab_heap_free(s); }
static E *entry_new(struct wab_session *s, unsigned kind)
{
    E *e = wab_heap(sizeof(*e));
    if (!e) return 0;
    static const void *const *const vt[] = {wabobj_vtbl, adrbook_vtbl, container_vtbl, mailuser_vtbl, container_vtbl, propdata_vtbl};
    e->vt = vt[kind]; e->refs = 1; e->s = s; e->kind = kind; e->mem = s->mem; e->access = IPROP_READWRITE_VALUE;
    wab_session_ref(s);
    return e;
}
static void entry_free(E *e)
{
    wab_bag_clear(&e->bag); wab_heap_free(e->member);
    wab_session_unref(e->s); wab_heap_free(e);
}
static const uint8_t iid_tail[8] = {0xc0, 0, 0, 0, 0, 0, 0, 0x46};
static int is_iid(const WAB_GUID *g, uint32_t d1) { return g && g->Data1 == d1 && !g->Data2 && !g->Data3 && wab_bytes_equal(g->Data4, iid_tail, 8); }
static int supports(const E *e, const WAB_GUID *iid)
{
    if (!iid || is_iid(iid, 0)) return 1;
    switch (e->kind) {
    case E_ADRBOOK: return is_iid(iid, WAB_IID_IMAPIPROP) || is_iid(iid, WAB_IID_IADDRBOOK);
    case E_CONTAINER: return is_iid(iid, WAB_IID_IMAPIPROP) || is_iid(iid, WAB_IID_IMAPICONTAINER) || is_iid(iid, WAB_IID_IABCONTAINER);
    case E_DISTLIST: return is_iid(iid, WAB_IID_IMAPIPROP) || is_iid(iid, WAB_IID_IMAPICONTAINER) || is_iid(iid, WAB_IID_IDISTLIST);
    case E_MAILUSER: return is_iid(iid, WAB_IID_IMAPIPROP) || is_iid(iid, WAB_IID_IMAILUSER);
    case E_PROPDATA: return is_iid(iid, WAB_IID_IMAPIPROP) || is_iid(iid, WAB_IID_IMAPIPROPDATA);
    default: return 0;
    }
}
static HRESULT W32API e_query(E *e, const WAB_GUID *iid, void **out)
{
    if (!out || !iid) return MAPI_E_INVALID_PARAMETER;
    *out = 0;
    if (!supports(e, iid)) return MAPI_E_INTERFACE_NOT_SUPPORTED;
    e->refs++; *out = e;
    return S_OK;
}
static ULONG W32API e_addref(E *e) { return (ULONG)++e->refs; }
static ULONG W32API e_release(E *e) { if (--e->refs) return (ULONG)e->refs; entry_free(e); return 0; }
static HRESULT W32API e_last_error(E *e, HRESULT hr, ULONG flags, MAPIERROR **out)
{ (void)e; (void)hr; (void)flags; if (!out) return MAPI_E_INVALID_PARAMETER; *out = 0; return S_OK; }

/* ---- helpers ---- */
static int utf8_of(const WCHAR *w, char *out, uint32_t cap) { out[0] = 0; return w ? wab_w_to_utf8(w, out, cap) : -1; }
static void set_eid(struct wab_bag *b, const uint8_t *eid, uint32_t n)
{
    wab_bag_set_binary(b, PR_ENTRYID, eid, n);
    wab_bag_set_binary(b, PR_RECORD_KEY, eid, n);
}
static void eid_kind(uint8_t out[WAB_EID_SIZE], unsigned kind) { wab_eid_make(out, kind, 0, 0); }
static HRESULT contact_bag(const struct wab_store *st, unsigned i, struct wab_bag *b)
{
    uint8_t eid[WAB_EID_SIZE];
    HRESULT hr = wab_rec_to_bag(&st->rec[i], b);
    wab_eid_make(eid, WAB_EID_CONTACT, st, i);
    if (!hr) set_eid(b, eid, WAB_EID_SIZE);
    return hr;
}
static HRESULT group_bag(const struct wab_store *st, unsigned i, struct wab_bag *b)
{
    uint8_t eid[WAB_EID_SIZE];
    wab_eid_make(eid, WAB_EID_GROUP, st, i);
    HRESULT hr = wab_bag_set_utf8(b, PR_DISPLAY_NAME, st->grp[i].name);
    if (!hr) hr = wab_bag_set_long(b, PR_OBJECT_TYPE, MAPI_DISTLIST);
    if (!hr) hr = wab_bag_set_long(b, PR_DISPLAY_TYPE, DT_DISTLIST);
    if (!hr) hr = wab_bag_set_utf8(b, PR_ADDRTYPE, "MAPIPDL");
    if (!hr) set_eid(b, eid, WAB_EID_SIZE);
    return hr;
}
static HRESULT oneoff_bag(const WCHAR *name, const WCHAR *type, const WCHAR *address, const uint8_t *eid, uint32_t n, struct wab_bag *b)
{
    HRESULT hr = wab_bag_set_wstr(b, PR_DISPLAY_NAME, name);
    if (!hr) hr = wab_bag_set_wstr(b, PR_ADDRTYPE, type);
    if (!hr) hr = wab_bag_set_wstr(b, PR_EMAIL_ADDRESS, address);
    if (!hr) hr = wab_bag_set_long(b, PR_OBJECT_TYPE, MAPI_MAILUSER);
    if (!hr) hr = wab_bag_set_long(b, PR_DISPLAY_TYPE, DT_MAILUSER);
    if (!hr) set_eid(b, eid, n);
    return hr;
}
static HRESULT container_bag(struct wab_bag *b)
{
    uint8_t root[WAB_EID_SIZE], user[WAB_EID_SIZE], dl[WAB_EID_SIZE];
    eid_kind(root, WAB_EID_ROOT); eid_kind(user, WAB_EID_TEMPLATE_USER); eid_kind(dl, WAB_EID_TEMPLATE_DL);
    HRESULT hr = wab_bag_set_utf8(b, PR_DISPLAY_NAME, "Address Book");
    if (!hr) hr = wab_bag_set_long(b, PR_OBJECT_TYPE, MAPI_ABCONT);
    if (!hr) hr = wab_bag_set_long(b, PR_DISPLAY_TYPE, DT_NOT_SPECIFIC);
    if (!hr) hr = wab_bag_set_long(b, PR_CONTAINER_FLAGS, AB_RECIPIENTS | AB_MODIFIABLE);
    if (!hr) hr = wab_bag_set_long(b, PR_DEPTH, 0);
    if (!hr) hr = wab_bag_set_binary(b, PR_DEF_CREATE_MAILUSER, user, WAB_EID_SIZE);
    if (!hr) hr = wab_bag_set_binary(b, PR_DEF_CREATE_DL, dl, WAB_EID_SIZE);
    if (!hr) set_eid(b, root, WAB_EID_SIZE);
    return hr;
}
static int find_contact_by_address(const struct wab_store *st, const char *address)
{
    for (unsigned i = 0; i < st->contacts; i++) {
        const char *a = st->rec[i].email, *b = address;
        while (*a && *b && (*a | 32) == (*b | 32)) { a++; b++; }
        if (!*a && !*b && st->rec[i].email[0]) return (int)i;
    }
    return -1;
}
/* The bag of a group member: the contact with that address, else a one-off. */
static HRESULT member_bag(const struct wab_store *st, const char *member, struct wab_bag *b)
{
    char name[96], address[160];
    wab_member_split(member, name, sizeof(name), address, sizeof(address));
    int c = find_contact_by_address(st, address);
    if (c >= 0) return contact_bag(st, (unsigned)c, b);
    WCHAR *wn = wab_wdup_utf8(name, (uint32_t)text_len(name)), *wa = wab_wdup_utf8(address, (uint32_t)text_len(address));
    static const WCHAR smtp[] = {'S', 'M', 'T', 'P', 0};
    uint8_t *eid = 0; uint32_t n = 0;
    HRESULT hr = wn && wa ? wab_oneoff_make(wn, smtp, wa, 1, 1, &eid, &n) : MAPI_E_NOT_ENOUGH_MEMORY;
    if (!hr) hr = oneoff_bag(wn, smtp, wa, eid, n, b);
    wab_heap_free(wn); wab_heap_free(wa); wab_heap_free(eid);
    return hr;
}

/* ---- opening entries ---- */
static HRESULT open_entry(struct wab_session *s, ULONG cb, const uint8_t *eid, const WAB_GUID *iid, ULONG flags, ULONG *type, void **out)
{
    if (!type || !out) return MAPI_E_INVALID_PARAMETER;
    *out = 0; *type = 0;
    int kind = cb ? wab_eid_kind(eid, cb) : WAB_EID_ROOT;
    if (kind == WAB_EID_NONE || kind == WAB_EID_TEMPLATE_USER || kind == WAB_EID_TEMPLATE_DL) return MAPI_E_UNKNOWN_ENTRYID;
    E *e = 0; HRESULT hr = S_OK;
    if (kind == WAB_EID_ROOT) {
        if (!(e = entry_new(s, E_CONTAINER))) return MAPI_E_NOT_ENOUGH_MEMORY;
        hr = container_bag(&e->bag); *type = MAPI_ABCONT;
    } else if (kind == WAB_EID_ONEOFF) {
        WCHAR *name, *addrtype, *address;
        if (wab_oneoff_parse(eid, cb, &name, &addrtype, &address)) return MAPI_E_INVALID_ENTRYID;
        if (!(e = entry_new(s, E_MAILUSER))) hr = MAPI_E_NOT_ENOUGH_MEMORY;
        else { hr = oneoff_bag(name, addrtype, address, eid, cb, &e->bag); e->oneoff = 1; *type = MAPI_MAILUSER; }
        wab_heap_free(name); wab_heap_free(addrtype); wab_heap_free(address);
    } else {
        struct wab_store st;
        if ((hr = wab_store_load(s->dir, &st))) return hr;
        int i = wab_eid_find(eid, cb, &st);
        if (i < 0) hr = MAPI_E_NOT_FOUND;
        else if (!(e = entry_new(s, kind == WAB_EID_CONTACT ? E_MAILUSER : E_DISTLIST))) hr = MAPI_E_NOT_ENOUGH_MEMORY;
        else if (kind == WAB_EID_CONTACT) {
            e->original = st.rec[i]; hr = contact_bag(&st, (unsigned)i, &e->bag); *type = MAPI_MAILUSER;
        } else {
            const struct wab_grp *g = &st.grp[i];
            wab_bytes_copy(e->group, g->name, sizeof(e->group));
            if (!(e->member = wab_heap(WAB_MEMBERS * 256))) hr = MAPI_E_NOT_ENOUGH_MEMORY;
            else { e->members = g->count; wab_bytes_copy(e->member, g->member, g->count * 256); hr = group_bag(&st, (unsigned)i, &e->bag); }
            *type = MAPI_DISTLIST;
        }
        wab_store_free(&st);
    }
    if (!hr && e && !supports(e, iid)) hr = MAPI_E_INTERFACE_NOT_SUPPORTED;
    if (hr) { if (e) entry_free(e); *type = 0; return hr; }
    e->writable = !e->oneoff && (e->kind == E_MAILUSER || e->kind == E_DISTLIST) && (flags & (MAPI_MODIFY | MAPI_BEST_ACCESS));
    *out = e;
    return S_OK;
}

/* ---- saving ---- */
static int name_equal_fold(const char *a, const char *b) { while (*a && (*a == *b || ((*a | 32) == (*b | 32) && ((*a | 32) >= 'a' && (*a | 32) <= 'z')))) { a++; b++; } return !*a && !*b; }
static HRESULT save_contact(E *e)
{
    struct wab_rec *rec = wab_heap(sizeof(*rec));
    if (!rec) return MAPI_E_NOT_ENOUGH_MEMORY;
    HRESULT hr = wab_bag_to_rec(&e->bag, rec);
    char owner[300]; struct wab_store st = {0};
    if (!hr) hr = wab_store_lock(e->s->dir, owner);
    if (hr) { wab_heap_free(rec); return hr; }
    if (!(hr = wab_store_load(e->s->dir, &st))) {
        int at = -1;
        if (!e->is_new) {
            unsigned found = 0;
            for (unsigned i = 0; i < st.contacts; i++) if (wab_rec_equal(&st.rec[i], &e->original)) { at = (int)i; found++; }
            if (found != 1) hr = MAPI_E_OBJECT_CHANGED;
        } else if (e->create_flags & (CREATE_CHECK_DUP_STRICT | CREATE_CHECK_DUP_LOOSE)) {
            for (unsigned i = 0; i < st.contacts && at < 0; i++)
                if (name_equal_fold(st.rec[i].name, rec->name) && ((e->create_flags & CREATE_CHECK_DUP_LOOSE) || name_equal_fold(st.rec[i].email, rec->email))) at = (int)i;
            if (at >= 0 && !(e->create_flags & CREATE_REPLACE)) hr = MAPI_E_COLLISION;
        }
        if (!hr && at < 0) {
            if (st.contacts >= WAB_CONTACTS) hr = MAPI_E_TOO_BIG;
            else {
                struct wab_rec *grown = wab_heap((st.contacts + 1) * (uint32_t)sizeof(struct wab_rec));
                if (!grown) hr = MAPI_E_NOT_ENOUGH_MEMORY;
                else { wab_bytes_copy(grown, st.rec, st.contacts * (uint32_t)sizeof(struct wab_rec)); wab_heap_free(st.rec); st.rec = grown; at = (int)st.contacts++; }
            }
        }
        if (!hr) { st.rec[at] = *rec; hr = wab_store_save(e->s->dir, &st, 1, 0); }
        if (!hr) {
            e->original = *rec; e->is_new = 0;
            struct wab_bag fresh = {0};
            if (!contact_bag(&st, (unsigned)at, &fresh)) { wab_bag_clear(&e->bag); e->bag = fresh; } else wab_bag_clear(&fresh);
        }
        wab_store_free(&st);
    }
    wab_store_unlock(e->s->dir, owner);
    wab_heap_free(rec);
    return hr;
}
/* Writes the list's name and members; an existing list is found by its stored name. */
static HRESULT save_group(E *e)
{
    char name[96];
    const WCHAR *w = wab_bag_wstr(&e->bag, PR_DISPLAY_NAME);
    if (!w || utf8_of(w, name, sizeof(name))) return w ? MAPI_E_TOO_BIG : MAPI_E_INVALID_PARAMETER;
    for (char *p = name; *p; p++) if ((unsigned char)*p < 32 || *p == 127) *p = ' ';
    if (!name[0] || name[0] == ' ') return MAPI_E_INVALID_PARAMETER;
    char owner[300]; struct wab_store st;
    HRESULT hr = wab_store_lock(e->s->dir, owner);
    if (hr) return hr;
    if (!(hr = wab_store_load(e->s->dir, &st))) {
        int at = -1, clash = -1;
        for (unsigned i = 0; i < st.groups; i++) {
            if (!e->is_new && name_equal_fold(st.grp[i].name, e->group)) at = (int)i;
            if (name_equal_fold(st.grp[i].name, name)) clash = (int)i;
        }
        if (!e->is_new && at < 0) hr = MAPI_E_OBJECT_CHANGED;
        else if (clash >= 0 && clash != at) {
            if (e->is_new && (e->create_flags & CREATE_REPLACE)) at = clash;
            else hr = MAPI_E_COLLISION;
        }
        if (!hr && at < 0) { if (st.groups >= WAB_GROUPS) hr = MAPI_E_TOO_BIG; else at = (int)st.groups++; }
        if (!hr) {
            struct wab_grp *g = &st.grp[at];
            wab_bytes_copy(g->name, name, sizeof(g->name));
            g->count = e->members;
            wab_bytes_copy(g->member, e->member, e->members * 256);
            hr = wab_store_save(e->s->dir, &st, 0, 1);
        }
        if (!hr) {
            wab_bytes_copy(e->group, name, sizeof(e->group)); e->is_new = 0;
            struct wab_bag fresh = {0};
            if (!group_bag(&st, (unsigned)at, &fresh)) { wab_bag_clear(&e->bag); e->bag = fresh; } else wab_bag_clear(&fresh);
        }
        wab_store_free(&st);
    }
    wab_store_unlock(e->s->dir, owner);
    return hr;
}

/* ---- IMAPIProp ---- */
static HRESULT W32API e_save(E *e, ULONG flags)
{
    (void)flags;
    if (e->kind == E_MAILUSER) return e->oneoff || !e->writable ? MAPI_E_NO_ACCESS : save_contact(e);
    if (e->kind == E_DISTLIST) return e->writable ? save_group(e) : MAPI_E_NO_ACCESS;
    return S_OK;
}
static HRESULT W32API e_get_props(E *e, const SPropTagArray *tags, ULONG flags, ULONG *count, SPropValue **out)
{ return wab_get_props(&e->bag, tags, flags, count, out, &e->mem); }
static HRESULT W32API e_prop_list(E *e, ULONG flags, SPropTagArray **out) { return wab_get_prop_list(&e->bag, flags, out, &e->mem); }
static HRESULT W32API e_open_property(E *e, ULONG tag, const WAB_GUID *iid, ULONG options, ULONG flags, void **out)
{ (void)e; (void)tag; (void)iid; (void)options; (void)flags; if (out) *out = 0; return MAPI_E_NO_SUPPORT; }
static int computed(const E *e, ULONG tag)
{
    if (e->kind == E_PROPDATA) return 0;
    ULONG id = PROP_ID(tag);
    return id == PROP_ID(PR_ENTRYID) || id == PROP_ID(PR_OBJECT_TYPE) || id == PROP_ID(PR_RECORD_KEY) || id == PROP_ID(PR_INSTANCE_KEY)
        || id == PROP_ID(PR_DISPLAY_TYPE) || id == PROP_ID(PR_SEARCH_KEY) || (e->kind == E_DISTLIST && id == PROP_ID(PR_ADDRTYPE));
}
static HRESULT problems(E *e, SPropProblem *list, ULONG n, SPropProblemArray **out)
{
    if (!out) return S_OK;
    *out = 0;
    if (!n) return S_OK;
    SPropProblemArray *a = 0;
    if (e->mem.alloc(4 + n * (ULONG)sizeof(SPropProblem), (void **)&a) || !a) return MAPI_E_NOT_ENOUGH_MEMORY;
    a->cProblem = n;
    for (ULONG i = 0; i < n; i++) a->aProblem[i] = list[i];
    *out = a;
    return S_OK;
}
static int can_write(const E *e) { return e->kind == E_PROPDATA ? !(e->access & 1u) || (e->access & IPROP_READWRITE_VALUE) : e->writable; }
static HRESULT W32API e_set_props(E *e, ULONG n, const SPropValue *v, SPropProblemArray **out)
{
    if (out) *out = 0;
    if (!v || !n) return MAPI_E_INVALID_PARAMETER;
    if (!can_write(e)) return MAPI_E_NO_ACCESS;
    SPropProblem list[64]; ULONG bad = 0;
    for (ULONG i = 0; i < n; i++) {
        HRESULT hr = computed(e, v[i].ulPropTag) ? MAPI_E_COMPUTED_VALUE : wab_bag_set(&e->bag, &v[i]);
        if (hr == MAPI_E_NOT_ENOUGH_MEMORY) return hr;
        if (hr && bad < 64) list[bad++] = (SPropProblem){i, v[i].ulPropTag, hr};
    }
    return problems(e, list, bad, out);
}
static HRESULT W32API e_delete_props(E *e, const SPropTagArray *tags, SPropProblemArray **out)
{
    if (out) *out = 0;
    if (!tags) return MAPI_E_INVALID_PARAMETER;
    if (!can_write(e)) return MAPI_E_NO_ACCESS;
    SPropProblem list[64]; ULONG bad = 0;
    for (ULONG i = 0; i < tags->cValues; i++) {
        if (computed(e, tags->aulPropTag[i]) && bad < 64) list[bad++] = (SPropProblem){i, tags->aulPropTag[i], MAPI_E_COMPUTED_VALUE};
        else wab_bag_delete(&e->bag, tags->aulPropTag[i]);
    }
    return problems(e, list, bad, out);
}
static HRESULT W32API e_copy_to(E *e, ULONG n, const void *ex, const SPropTagArray *exclude, ULONG ui, void *progress, const WAB_GUID *iid, void *dest, ULONG flags, SPropProblemArray **out)
{ (void)e; (void)n; (void)ex; (void)exclude; (void)ui; (void)progress; (void)iid; (void)dest; (void)flags; if (out) *out = 0; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API e_copy_props(E *e, const SPropTagArray *include, ULONG ui, void *progress, const WAB_GUID *iid, void *dest, ULONG flags, SPropProblemArray **out)
{ (void)e; (void)include; (void)ui; (void)progress; (void)iid; (void)dest; (void)flags; if (out) *out = 0; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API e_names_from_ids(E *e, SPropTagArray **tags, WAB_GUID *set, ULONG flags, ULONG *count, void ***names)
{ (void)e; (void)tags; (void)set; (void)flags; if (count) *count = 0; if (names) *names = 0; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API e_ids_from_names(E *e, ULONG count, void **names, ULONG flags, SPropTagArray **tags)
{ (void)e; (void)count; (void)names; (void)flags; if (tags) *tags = 0; return MAPI_E_NO_SUPPORT; }

/* ---- IMAPIContainer / IABContainer / IDistList ---- */
static const ULONG default_columns[] = {PR_INSTANCE_KEY, PR_ENTRYID, PR_DISPLAY_NAME, PR_OBJECT_TYPE, PR_DISPLAY_TYPE, PR_ADDRTYPE, PR_EMAIL_ADDRESS, PR_RECORD_KEY};
#define DEFAULT_COLUMNS (sizeof(default_columns) / sizeof(default_columns[0]))
static HRESULT W32API c_contents(E *e, ULONG flags, void **out)
{
    if (!out) return MAPI_E_INVALID_PARAMETER;
    *out = 0;
    struct wab_store st;
    HRESULT hr = wab_store_load(e->s->dir, &st);
    if (hr) return hr;
    unsigned count = e->kind == E_DISTLIST ? e->members : st.contacts + st.groups;
    struct wab_bag *rows = wab_heap((count ? count : 1) * (uint32_t)sizeof(struct wab_bag));
    if (!rows) hr = MAPI_E_NOT_ENOUGH_MEMORY;
    for (unsigned i = 0; !hr && i < count; i++) {
        if (e->kind == E_DISTLIST) hr = member_bag(&st, e->member[i], &rows[i]);
        else hr = i < st.contacts ? contact_bag(&st, i, &rows[i]) : group_bag(&st, i - st.contacts, &rows[i]);
        uint32_t key = i + 1;
        if (!hr) hr = wab_bag_set_binary(&rows[i], PR_INSTANCE_KEY, &key, 4);
    }
    wab_store_free(&st);
    if (hr) { for (unsigned i = 0; rows && i < count; i++) wab_bag_clear(&rows[i]); wab_heap_free(rows); return hr; }
    *out = wab_table_new(e->s, rows, count, default_columns, DEFAULT_COLUMNS, (flags & MAPI_UNICODE) != 0);
    return *out ? S_OK : MAPI_E_NOT_ENOUGH_MEMORY;
}
static HRESULT W32API c_hierarchy(E *e, ULONG flags, void **out)
{
    if (!out) return MAPI_E_INVALID_PARAMETER;
    *out = 0;
    if (e->kind != E_CONTAINER) return MAPI_E_NO_SUPPORT;
    struct wab_bag *rows = wab_heap(sizeof(struct wab_bag));
    uint32_t key = 1;
    if (!rows || container_bag(rows) || wab_bag_set_binary(rows, PR_INSTANCE_KEY, &key, 4)) { if (rows) wab_bag_clear(rows); wab_heap_free(rows); return MAPI_E_NOT_ENOUGH_MEMORY; }
    static const ULONG columns[] = {PR_INSTANCE_KEY, PR_ENTRYID, PR_DISPLAY_NAME, PR_OBJECT_TYPE, PR_DISPLAY_TYPE, PR_CONTAINER_FLAGS, PR_DEPTH};
    *out = wab_table_new(e->s, rows, 1, columns, sizeof(columns) / sizeof(columns[0]), (flags & MAPI_UNICODE) != 0);
    return *out ? S_OK : MAPI_E_NOT_ENOUGH_MEMORY;
}
static HRESULT W32API c_open_entry(E *e, ULONG cb, const uint8_t *eid, const WAB_GUID *iid, ULONG flags, ULONG *type, void **out)
{ return open_entry(e->s, cb, eid, iid, flags, type, out); }
static HRESULT W32API c_set_search(E *e, const SRestriction *r, const ENTRYLIST *list, ULONG flags) { (void)e; (void)r; (void)list; (void)flags; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API c_get_search(E *e, ULONG flags, SRestriction **r, ENTRYLIST **list, ULONG *state)
{ (void)e; (void)flags; if (r) *r = 0; if (list) *list = 0; if (state) *state = 0; return MAPI_E_NO_SUPPORT; }
/* The stored member text of an entry: "Name <address>" (a contact needs an address). */
static HRESULT member_text(struct wab_session *s, ULONG cb, const uint8_t *eid, char out[256], char address[160])
{
    int kind = wab_eid_kind(eid, cb);
    char name[96];
    if (kind == WAB_EID_ONEOFF) {
        WCHAR *wn, *wt, *wa;
        if (wab_oneoff_parse(eid, cb, &wn, &wt, &wa)) return MAPI_E_INVALID_ENTRYID;
        int bad = utf8_of(wn, name, sizeof(name)) || utf8_of(wa, address, 160);
        wab_heap_free(wn); wab_heap_free(wt); wab_heap_free(wa);
        if (bad) return MAPI_E_TOO_BIG;
    } else if (kind == WAB_EID_CONTACT) {
        struct wab_store st;
        HRESULT hr = wab_store_load(s->dir, &st);
        if (hr) return hr;
        int i = wab_eid_find(eid, cb, &st);
        if (i >= 0) { wab_bytes_copy(name, st.rec[i].name, sizeof(name)); wab_bytes_copy(address, st.rec[i].email, 160); }
        wab_store_free(&st);
        if (i < 0) return MAPI_E_NOT_FOUND;
    } else return MAPI_E_INVALID_ENTRYID;
    if (!address[0] || !has_char(address, '@')) return MAPI_E_INVALID_PARAMETER;   /* a group member needs an e-mail address */
    for (char *p = name; *p; p++) if ((unsigned char)*p < 32 || *p == 127 || *p == '<' || *p == '>') *p = ' ';
    uint32_t o = 0;
    for (const char *p = name; *p && o + 1 < 256; p++) out[o++] = *p;
    if (o + 4 + text_len(address) >= 256) return MAPI_E_TOO_BIG;
    out[o++] = ' '; out[o++] = '<';
    for (const char *p = address; *p; p++) out[o++] = *p;
    out[o++] = '>'; out[o] = 0;
    return S_OK;
}
static HRESULT W32API c_create_entry(E *e, ULONG cb, const uint8_t *eid, ULONG flags, void **out)
{
    if (!out || !eid || !cb) return MAPI_E_INVALID_PARAMETER;
    *out = 0;
    int kind = wab_eid_kind(eid, cb);
    if (e->kind == E_DISTLIST) {
        char text[256], address[160];
        HRESULT hr = e->writable ? member_text(e->s, cb, eid, text, address) : MAPI_E_NO_ACCESS;
        if (hr) return hr;
        int present = 0;
        for (unsigned i = 0; i < e->members && !present; i++) { char n[96], a[160]; wab_member_split(e->member[i], n, sizeof(n), a, sizeof(a)); present = name_equal_fold(a, address); }
        if (!present) {
            if (e->members >= WAB_MEMBERS) return MAPI_E_TOO_BIG;
            wab_bytes_copy(e->member[e->members++], text, 256);
            if (!e->is_new && (hr = save_group(e))) { e->members--; return hr; }
        }
        ULONG type;
        return open_entry(e->s, cb, eid, 0, 0, &type, out);
    }
    if (kind != WAB_EID_TEMPLATE_USER && kind != WAB_EID_TEMPLATE_DL && kind != WAB_EID_ONEOFF) return MAPI_E_INVALID_ENTRYID;
    E *n = entry_new(e->s, kind == WAB_EID_TEMPLATE_DL ? E_DISTLIST : E_MAILUSER);
    if (!n) return MAPI_E_NOT_ENOUGH_MEMORY;
    n->is_new = 1; n->writable = 1; n->create_flags = flags;
    HRESULT hr;
    if (kind == WAB_EID_TEMPLATE_DL) {
        hr = (n->member = wab_heap(WAB_MEMBERS * 256)) ? wab_bag_set_long(&n->bag, PR_OBJECT_TYPE, MAPI_DISTLIST) : MAPI_E_NOT_ENOUGH_MEMORY;
        if (!hr) hr = wab_bag_set_long(&n->bag, PR_DISPLAY_TYPE, DT_DISTLIST);
    } else {
        hr = wab_bag_set_long(&n->bag, PR_OBJECT_TYPE, MAPI_MAILUSER);
        if (!hr) hr = wab_bag_set_long(&n->bag, PR_DISPLAY_TYPE, DT_MAILUSER);
        if (!hr && kind == WAB_EID_ONEOFF) {                        /* "Add to Address Book" from a one-off */
            WCHAR *wn, *wt, *wa;
            if (wab_oneoff_parse(eid, cb, &wn, &wt, &wa)) hr = MAPI_E_INVALID_ENTRYID;
            else {
                hr = wab_bag_set_wstr(&n->bag, PR_DISPLAY_NAME, wn);
                if (!hr) hr = wab_bag_set_wstr(&n->bag, PR_ADDRTYPE, wt);
                if (!hr) hr = wab_bag_set_wstr(&n->bag, PR_EMAIL_ADDRESS, wa);
                wab_heap_free(wn); wab_heap_free(wt); wab_heap_free(wa);
            }
        }
    }
    if (hr) { entry_free(n); return hr; }
    *out = n;
    return S_OK;
}
static HRESULT W32API c_copy_entries(E *e, const ENTRYLIST *list, ULONG ui, void *progress, ULONG flags)
{ (void)e; (void)list; (void)ui; (void)progress; (void)flags; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API c_delete_entries(E *e, const ENTRYLIST *list, ULONG flags)
{
    (void)flags;
    if (!list || (list->cValues && !list->lpbin)) return MAPI_E_INVALID_PARAMETER;
    if (e->kind == E_DISTLIST) {
        if (!e->writable) return MAPI_E_NO_ACCESS;
        unsigned before = e->members, missed = 0;
        for (ULONG i = 0; i < list->cValues; i++) {
            char text[256], address[160]; unsigned k = 0;
            if (member_text(e->s, list->lpbin[i].cb, list->lpbin[i].lpb, text, address)) { missed++; continue; }
            unsigned had = e->members;
            for (unsigned m = 0; m < e->members; m++) {
                char n[96], a[160]; wab_member_split(e->member[m], n, sizeof(n), a, sizeof(a));
                if (!name_equal_fold(a, address)) { if (k != m) wab_bytes_copy(e->member[k], e->member[m], 256); k++; }
            }
            e->members = k;
            if (k == had) missed++;
        }
        if (e->members != before && !e->is_new) { HRESULT hr = save_group(e); if (hr) return hr; }
        return missed ? MAPI_W_PARTIAL_COMPLETION_VALUE : S_OK;
    }
    if (e->kind != E_CONTAINER) return MAPI_E_NO_SUPPORT;
    char owner[300]; struct wab_store st;
    HRESULT hr = wab_store_lock(e->s->dir, owner);
    if (hr) return hr;
    if (!(hr = wab_store_load(e->s->dir, &st))) {
        uint8_t *gone_c = wab_heap(st.contacts + 1), *gone_g = wab_heap(st.groups + 1);
        unsigned missed = 0, contacts = 0, groups = 0;
        if (!gone_c || !gone_g) hr = MAPI_E_NOT_ENOUGH_MEMORY;
        for (ULONG i = 0; !hr && i < list->cValues; i++) {
            int kind = wab_eid_kind(list->lpbin[i].lpb, list->lpbin[i].cb), at = wab_eid_find(list->lpbin[i].lpb, list->lpbin[i].cb, &st);
            if (at < 0) missed++;
            else if (kind == WAB_EID_CONTACT) { contacts += !gone_c[at]; gone_c[at] = 1; }
            else { groups += !gone_g[at]; gone_g[at] = 1; }
        }
        if (!hr && contacts) { unsigned k = 0; for (unsigned i = 0; i < st.contacts; i++) if (!gone_c[i]) st.rec[k++] = st.rec[i]; st.contacts = k; }
        if (!hr && groups) { unsigned k = 0; for (unsigned i = 0; i < st.groups; i++) if (!gone_g[i]) { if (k != i) st.grp[k] = st.grp[i]; k++; } st.groups = k; }
        if (!hr && (contacts || groups)) hr = wab_store_save(e->s->dir, &st, contacts != 0, groups != 0);
        if (!hr && missed) hr = MAPI_W_PARTIAL_COMPLETION_VALUE;
        wab_heap_free(gone_c); wab_heap_free(gone_g);
        wab_store_free(&st);
    }
    wab_store_unlock(e->s->dir, owner);
    return hr;
}

/* ---- name resolution ---- */
struct match { int kind, index; };
/* Entries whose display name, nickname or address equals name (case-insensitive), else whose display name starts with it. */
static unsigned matches(const struct wab_store *st, const WCHAR *name, struct match *out, unsigned cap)
{
    unsigned n = 0;
    for (int pass = 0; pass < 2 && !n; pass++) {
        for (unsigned i = 0; i < st->contacts + st->groups && n < cap; i++) {
            int contact = i < st->contacts;
            const char *fields[3] = {contact ? st->rec[i].name : st->grp[i - st->contacts].name, contact ? st->rec[i].email : "", ""};
            char nick[96] = "";
            if (contact) {
                const char *x = find_text(st->rec[i].extra, "nick=");
                if (x && (x == st->rec[i].extra || x[-1] == '\t')) { unsigned k = 0; for (x += 5; *x && *x != '\t' && k + 1 < sizeof(nick); x++) nick[k++] = *x; nick[k] = 0; fields[2] = nick; }
            }
            int hit = 0;
            for (int f = 0; f < (pass ? 1 : 3) && !hit; f++) {
                if (!fields[f][0]) continue;
                WCHAR *w = wab_wdup_utf8(fields[f], (uint32_t)text_len(fields[f]));
                if (!w) continue;
                hit = pass ? wab_wfind(w, name, 1, 1) : !wab_wcmp(w, name, 1);
                wab_heap_free(w);
            }
            if (hit) out[n++] = (struct match){contact ? WAB_EID_CONTACT : WAB_EID_GROUP, contact ? (int)i : (int)(i - st->contacts)};
        }
    }
    return n;
}
static const WCHAR *entry_name(const ADRENTRY *a, WCHAR **owned)
{
    *owned = 0;
    for (ULONG i = 0; i < a->cValues; i++) {
        if (a->rgPropVals[i].ulPropTag == PR_DISPLAY_NAME && a->rgPropVals[i].Value.lpszA) return *owned = wab_wdup_ansi(a->rgPropVals[i].Value.lpszA);
        if (a->rgPropVals[i].ulPropTag == PROP_TAG(PT_UNICODE, 0x3001) && a->rgPropVals[i].Value.lpszW) return a->rgPropVals[i].Value.lpszW;
    }
    return 0;
}
static int has_entryid(const ADRENTRY *a)
{
    for (ULONG i = 0; i < a->cValues; i++) if (a->rgPropVals[i].ulPropTag == PR_ENTRYID) return 1;
    return 0;
}
/* Replaces an ADRENTRY's values: tags (or the resolved set) from bag, then the caller's other values. */
static HRESULT rewrite(const struct wab_mem *m, ADRENTRY *a, const struct wab_bag *b, const ULONG *tags, ULONG ntags, int unicode)
{
    static const ULONG resolved[] = {PR_DISPLAY_NAME, PR_ADDRTYPE, PR_EMAIL_ADDRESS, PR_ENTRYID, PR_OBJECT_TYPE, PR_DISPLAY_TYPE, PR_SEARCH_KEY};
    if (!tags) { tags = resolved; ntags = sizeof(resolved) / sizeof(resolved[0]); }
    ULONG keep = 0;
    for (ULONG i = 0; i < a->cValues; i++) {
        int dup = PROP_TYPE(a->rgPropVals[i].ulPropTag) == PT_ERROR;
        for (ULONG j = 0; j < ntags && !dup; j++) dup = PROP_ID(tags[j]) == PROP_ID(a->rgPropVals[i].ulPropTag);
        keep += !dup;
    }
    SPropValue *v = 0;
    if (m->alloc((ntags + keep) * (ULONG)sizeof(SPropValue), (void **)&v) || !v) return MAPI_E_NOT_ENOUGH_MEMORY;
    ULONG n = 0;
    for (ULONG j = 0; j < ntags; j++) {
        v[n].dwAlignPad = 0; v[n].Value.li = 0;
        ULONG tag = tags[j];
        if (unicode && PROP_TYPE(tag) == PT_STRING8) tag = PROP_TAG(PT_UNICODE, PROP_ID(tag));
        if (!wab_emit(wab_bag_find(b, tag), tag, unicode, &v[n], m, v) || tags != resolved) n++;
    }
    for (ULONG i = 0; i < a->cValues; i++) {
        const SPropValue *old = &a->rgPropVals[i];
        int dup = PROP_TYPE(old->ulPropTag) == PT_ERROR;
        for (ULONG j = 0; j < ntags && !dup; j++) dup = PROP_ID(tags[j]) == PROP_ID(old->ulPropTag);
        if (dup) continue;
        /* the caller's own values (PR_RECIPIENT_TYPE...) are kept; strings and binaries are copied into the new buffer */
        struct wab_bag one = {0};
        if (wab_bag_set(&one, old) || wab_emit(&one.p[0], old->ulPropTag, unicode, &v[n], m, v)) { v[n] = *old; if (PROP_TYPE(old->ulPropTag) != PT_LONG && PROP_TYPE(old->ulPropTag) != PT_BOOLEAN && PROP_TYPE(old->ulPropTag) != PT_I2) { wab_bag_clear(&one); continue; } }
        wab_bag_clear(&one);
        n++;
    }
    m->free(a->rgPropVals);
    a->rgPropVals = v; a->cValues = n;
    return S_OK;
}
static HRESULT resolved_bag(struct wab_session *s, const struct wab_store *st, struct match hit, struct wab_bag *b)
{
    (void)s;
    return hit.kind == WAB_EID_CONTACT ? contact_bag(st, (unsigned)hit.index, b) : group_bag(st, (unsigned)hit.index, b);
}
static int looks_like_address(const WCHAR *w)
{
    int at = 0;
    for (; *w; w++) { if (*w == '@') at++; if (*w == ' ' || *w == ',' || *w == ';' || *w == '<' || *w == '>') return 0; }
    return at == 1;
}

static HRESULT W32API c_resolve_names(E *e, const SPropTagArray *tags, ULONG flags, ADRLIST *list, FlagList *flags_out)
{
    if (!list || !flags_out || flags_out->cFlags != list->cEntries) return MAPI_E_INVALID_PARAMETER;
    if (e->kind != E_CONTAINER) return MAPI_E_NO_SUPPORT;
    struct wab_store st;
    HRESULT hr = wab_store_load(e->s->dir, &st);
    if (hr) return hr;
    for (ULONG i = 0; !hr && i < list->cEntries; i++) {
        if (flags_out->ulFlag[i] != MAPI_UNRESOLVED) continue;
        WCHAR *owned; const WCHAR *name = entry_name(&list->aEntries[i], &owned);
        struct match hits[2];
        unsigned n = name && name[0] ? matches(&st, name, hits, 2) : 0;
        if (n == 1) {
            struct wab_bag b = {0};
            hr = resolved_bag(e->s, &st, hits[0], &b);
            if (!hr) hr = rewrite(&e->mem, &list->aEntries[i], &b, tags ? tags->aulPropTag : 0, tags ? tags->cValues : 0, (flags & MAPI_UNICODE) != 0);
            if (!hr) flags_out->ulFlag[i] = MAPI_RESOLVED;
            wab_bag_clear(&b);
        } else if (n > 1) flags_out->ulFlag[i] = MAPI_AMBIGUOUS;
        wab_heap_free(owned);
    }
    wab_store_free(&st);
    return hr;
}

/* ---- IAddrBook ---- */
static HRESULT W32API ab_open_entry(E *e, ULONG cb, const uint8_t *eid, const WAB_GUID *iid, ULONG flags, ULONG *type, void **out)
{ return open_entry(e->s, cb, eid, iid, flags, type, out); }
static HRESULT W32API ab_compare(E *e, ULONG cb1, const uint8_t *a, ULONG cb2, const uint8_t *b, ULONG flags, ULONG *result)
{
    (void)e; (void)flags;
    if (!result || !a || !b) return MAPI_E_INVALID_PARAMETER;
    *result = cb1 == cb2 && wab_bytes_equal(a, b, cb1);
    if (!*result && wab_eid_kind(a, cb1) == WAB_EID_ONEOFF && wab_eid_kind(b, cb2) == WAB_EID_ONEOFF) {
        WCHAR *n1, *t1, *x1, *n2, *t2, *x2;
        if (!wab_oneoff_parse(a, cb1, &n1, &t1, &x1)) {
            if (!wab_oneoff_parse(b, cb2, &n2, &t2, &x2)) {
                *result = !wab_wcmp(t1, t2, 1) && !wab_wcmp(x1, x2, 1);
                wab_heap_free(n2); wab_heap_free(t2); wab_heap_free(x2);
            }
            wab_heap_free(n1); wab_heap_free(t1); wab_heap_free(x1);
        }
    }
    if (!*result && wab_eid_kind(a, cb1) == WAB_EID_NONE) return MAPI_E_UNKNOWN_ENTRYID;
    return S_OK;
}
static HRESULT W32API ab_advise(E *e, ULONG cb, const uint8_t *eid, ULONG mask, void *sink, ULONG *connection)
{ (void)e; (void)cb; (void)eid; (void)mask; (void)sink; if (connection) *connection = 0; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API ab_unadvise(E *e, ULONG connection) { (void)e; (void)connection; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API ab_one_off(E *e, const void *name, const void *type, const void *address, ULONG flags, ULONG *cb, uint8_t **out)
{
    if (!name || !type || !address || !cb || !out) return MAPI_E_INVALID_PARAMETER;
    *out = 0; *cb = 0;
    int unicode = (flags & MAPI_UNICODE) != 0;
    WCHAR *w[3] = {0, 0, 0}; const void *in[3] = {name, type, address};
    for (int i = 0; i < 3; i++) w[i] = unicode ? wab_wdup(in[i]) : wab_wdup_ansi(in[i]);
    uint8_t *eid = 0; uint32_t n = 0;
    HRESULT hr = w[0] && w[1] && w[2] ? wab_oneoff_make(w[0], w[1], w[2], unicode, (flags & MAPI_SEND_NO_RICH_INFO) != 0, &eid, &n) : MAPI_E_NOT_ENOUGH_MEMORY;
    for (int i = 0; i < 3; i++) wab_heap_free(w[i]);
    if (hr) return hr;
    void *copy = 0;
    if (e->mem.alloc(n, &copy) || !copy) { wab_heap_free(eid); return MAPI_E_NOT_ENOUGH_MEMORY; }
    wab_bytes_copy(copy, eid, n); wab_heap_free(eid);
    *out = copy; *cb = n;
    return S_OK;
}
static HRESULT W32API ab_new_entry(E *e, ULONG ui, ULONG flags, ULONG cbc, const uint8_t *container, ULONG cbt, const uint8_t *tpl, ULONG *cb, uint8_t **out)
{ (void)e; (void)ui; (void)flags; (void)cbc; (void)container; (void)cbt; (void)tpl; if (cb) *cb = 0; if (out) *out = 0; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API ab_resolve(E *e, uintptr_t ui, ULONG flags, const void *title, ADRLIST *list)
{
    (void)ui; (void)title;
    if (!list) return MAPI_E_INVALID_PARAMETER;
    int unicode = (flags & (MAPI_UNICODE | 0x01000000u)) != 0;   /* MAPI_UNICODE, WAB_RESOLVE_UNICODE */
    struct wab_store st;
    HRESULT hr = wab_store_load(e->s->dir, &st);
    if (hr) return hr;
    int ambiguous = 0, missing = 0;
    for (ULONG i = 0; !hr && i < list->cEntries; i++) {
        ADRENTRY *a = &list->aEntries[i];
        if (has_entryid(a)) continue;
        WCHAR *owned; const WCHAR *name = entry_name(a, &owned);
        if (!name) { missing = 1; continue; }
        struct match hits[2];
        unsigned n = name[0] ? matches(&st, name, hits, 2) : 0;
        if (n > 1 && (flags & WAB_RESOLVE_FIRST_MATCH)) n = 1;
        if (n == 1) {
            struct wab_bag b = {0};
            hr = resolved_bag(e->s, &st, hits[0], &b);
            if (!hr) hr = rewrite(&e->mem, a, &b, 0, 0, unicode);
            wab_bag_clear(&b);
        } else if (n > 1) ambiguous = 1;
        else if (!(flags & WAB_RESOLVE_NO_ONE_OFFS) && looks_like_address(name)) {
            static const WCHAR smtp[] = {'S', 'M', 'T', 'P', 0};
            uint8_t *eid = 0; uint32_t cb = 0; struct wab_bag b = {0};
            hr = wab_oneoff_make(name, smtp, name, 1, 1, &eid, &cb);
            if (!hr) hr = oneoff_bag(name, smtp, name, eid, cb, &b);
            if (!hr) hr = rewrite(&e->mem, a, &b, 0, 0, unicode);
            wab_bag_clear(&b); wab_heap_free(eid);
        } else missing = 1;
        wab_heap_free(owned);
    }
    wab_store_free(&st);
    return hr ? hr : ambiguous ? MAPI_E_AMBIGUOUS_RECIP : missing ? MAPI_E_NOT_FOUND : S_OK;
}
static HRESULT W32API ab_address(E *e, ULONG *ui, void *params, ADRLIST **list) { (void)e; (void)ui; (void)params; (void)list; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API ab_details(E *e, ULONG *ui, void *dismiss, void *context, ULONG cb, const uint8_t *eid, void *button, void *bcontext, const void *text, ULONG flags)
{ (void)e; (void)ui; (void)dismiss; (void)context; (void)cb; (void)eid; (void)button; (void)bcontext; (void)text; (void)flags; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API ab_recip_options(E *e, ULONG ui, ULONG flags, ADRENTRY *recip) { (void)e; (void)ui; (void)flags; (void)recip; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API ab_default_recip_opt(E *e, const void *type, ULONG flags, ULONG *n, SPropValue **out)
{ (void)e; (void)type; (void)flags; if (n) *n = 0; if (out) *out = 0; return MAPI_E_NO_SUPPORT; }
static HRESULT eid_out(E *e, unsigned kind, ULONG *cb, uint8_t **out)
{
    if (!cb || !out) return MAPI_E_INVALID_PARAMETER;
    void *p = 0;
    if (e->mem.alloc(WAB_EID_SIZE, &p) || !p) return MAPI_E_NOT_ENOUGH_MEMORY;
    eid_kind(p, kind);
    *out = p; *cb = WAB_EID_SIZE;
    return S_OK;
}
static HRESULT W32API ab_get_pab(E *e, ULONG *cb, uint8_t **out) { return eid_out(e, WAB_EID_ROOT, cb, out); }
static HRESULT W32API ab_set_pab(E *e, ULONG cb, const uint8_t *eid) { (void)e; return wab_eid_kind(eid, cb) == WAB_EID_ROOT ? S_OK : MAPI_E_INVALID_ENTRYID; }
static HRESULT W32API ab_get_default_dir(E *e, ULONG *cb, uint8_t **out) { return eid_out(e, WAB_EID_ROOT, cb, out); }
static HRESULT W32API ab_set_default_dir(E *e, ULONG cb, const uint8_t *eid) { return ab_set_pab(e, cb, eid); }
static HRESULT W32API ab_get_search_path(E *e, ULONG flags, SRowSet **out)
{
    if (!out) return MAPI_E_INVALID_PARAMETER;
    *out = 0;
    struct wab_bag b = {0};
    if (container_bag(&b)) { wab_bag_clear(&b); return MAPI_E_NOT_ENOUGH_MEMORY; }
    static const ULONG tags[] = {PR_ENTRYID, PR_DISPLAY_NAME, PR_OBJECT_TYPE, PR_DISPLAY_TYPE};
    SRowSet *set = 0; SPropValue *v = 0;
    int unicode = (flags & MAPI_UNICODE) != 0;
    if (e->mem.alloc((ULONG)(sizeof(ULONG) * 2 + sizeof(SRow)), (void **)&set) || !set || e->mem.alloc(4 * (ULONG)sizeof(SPropValue), (void **)&v) || !v) {
        if (set) e->mem.free(set);
        wab_bag_clear(&b);
        return MAPI_E_NOT_ENOUGH_MEMORY;
    }
    for (unsigned i = 0; i < 4; i++) { v[i].dwAlignPad = 0; v[i].Value.li = 0; wab_emit(wab_bag_find(&b, tags[i]), tags[i], unicode, &v[i], &e->mem, v); }
    set->cRows = 1; set->aRow[0].ulAdrEntryPad = 0; set->aRow[0].cValues = 4; set->aRow[0].lpProps = v;
    wab_bag_clear(&b);
    *out = set;
    return S_OK;
}
static HRESULT W32API ab_set_search_path(E *e, ULONG flags, const SRowSet *path) { (void)e; (void)flags; (void)path; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API ab_prepare_recips(E *e, ULONG flags, const SPropTagArray *tags, ADRLIST *list)
{
    if (!list) return MAPI_E_INVALID_PARAMETER;
    HRESULT hr = S_OK;
    for (ULONG i = 0; !hr && i < list->cEntries; i++) {
        ADRENTRY *a = &list->aEntries[i];
        const SPropValue *eid = 0;
        for (ULONG j = 0; j < a->cValues; j++) if (a->rgPropVals[j].ulPropTag == PR_ENTRYID) eid = &a->rgPropVals[j];
        if (!eid) continue;
        ULONG type; E *x = 0;
        if ((hr = open_entry(e->s, eid->Value.bin.cb, eid->Value.bin.lpb, 0, 0, &type, (void **)&x))) break;
        hr = rewrite(&e->mem, a, &x->bag, tags ? tags->aulPropTag : 0, tags ? tags->cValues : 0, (flags & MAPI_UNICODE) != 0);
        entry_free(x);
    }
    return hr;
}

/* ---- IWABObject ---- */
static HRESULT W32API w_allocate(E *e, ULONG n, void **out) { return e->mem.alloc(n, out); }
static HRESULT W32API w_more(E *e, ULONG n, void *parent, void **out) { return e->mem.more(n, parent, out); }
static HRESULT W32API w_free(E *e, void *p) { e->mem.free(p); return S_OK; }
static HRESULT W32API w_backup(E *e, char *file) { (void)e; (void)file; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API w_import(E *e, char *param) { (void)e; (void)param; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API w_find(E *e, void *ab, HANDLE hwnd) { (void)e; (void)ab; (void)hwnd; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API w_vcard_display(E *e, void *ab, HANDLE hwnd, char *file) { (void)e; (void)ab; (void)hwnd; (void)file; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API w_ldap_url(E *e, void *ab, HANDLE hwnd, ULONG flags, char *url, void **user) { (void)e; (void)ab; (void)hwnd; (void)flags; (void)url; if (user) *user = 0; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API w_vcard_create(E *e, void *ab, ULONG flags, char *vcard, void *user) { (void)e; (void)ab; (void)flags; (void)vcard; (void)user; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API w_vcard_retrieve(E *e, void *ab, ULONG flags, char *vcard, void **user) { (void)e; (void)ab; (void)flags; (void)vcard; if (user) *user = 0; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API w_get_me(E *e, void *ab, ULONG flags, DWORD *action, SBinary *eid, ULONG param)
{ (void)e; (void)ab; (void)param; if (action) *action = 0; if (eid) { eid->cb = 0; eid->lpb = 0; } return flags & WABOBJECT_ME_NOCREATE ? MAPI_E_NOT_FOUND : MAPI_E_NO_SUPPORT; }
static HRESULT W32API w_set_me(E *e, void *ab, ULONG flags, SBinary eid, ULONG param) { (void)e; (void)ab; (void)flags; (void)eid; (void)param; return MAPI_E_NO_SUPPORT; }

/* ---- IPropData ---- */
static HRESULT W32API p_set_obj_access(E *e, ULONG access)
{
    if (access != 1u && access != IPROP_READWRITE_VALUE) return MAPI_E_INVALID_PARAMETER;
    e->access = access;
    return S_OK;
}
static HRESULT W32API p_set_prop_access(E *e, const SPropTagArray *tags, ULONG *access) { (void)e; return tags && access ? S_OK : MAPI_E_INVALID_PARAMETER; }
static HRESULT W32API p_get_prop_access(E *e, SPropTagArray **tags, ULONG **access) { (void)e; if (tags) *tags = 0; if (access) *access = 0; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API p_add_obj_props(E *e, const SPropTagArray *tags, SPropProblemArray **out) { (void)e; (void)tags; if (out) *out = 0; return MAPI_E_NO_SUPPORT; }

/* ---- vtables ---- */
#define UNKNOWN (void *)e_query, (void *)e_addref, (void *)e_release
#define MAPIPROP (void *)e_last_error, (void *)e_save, (void *)e_get_props, (void *)e_prop_list, (void *)e_open_property, (void *)e_set_props, \
    (void *)e_delete_props, (void *)e_copy_to, (void *)e_copy_props, (void *)e_names_from_ids, (void *)e_ids_from_names
static const void *const wabobj_vtbl[16] = {UNKNOWN, (void *)e_last_error, (void *)w_allocate, (void *)w_more, (void *)w_free, (void *)w_backup,
    (void *)w_import, (void *)w_find, (void *)w_vcard_display, (void *)w_ldap_url, (void *)w_vcard_create, (void *)w_vcard_retrieve,
    (void *)w_get_me, (void *)w_set_me};
static const void *const adrbook_vtbl[32] = {UNKNOWN, MAPIPROP, (void *)ab_open_entry, (void *)ab_compare, (void *)ab_advise, (void *)ab_unadvise,
    (void *)ab_one_off, (void *)ab_new_entry, (void *)ab_resolve, (void *)ab_address, (void *)ab_details, (void *)ab_recip_options,
    (void *)ab_default_recip_opt, (void *)ab_get_pab, (void *)ab_set_pab, (void *)ab_get_default_dir, (void *)ab_set_default_dir,
    (void *)ab_get_search_path, (void *)ab_set_search_path, (void *)ab_prepare_recips};
static const void *const container_vtbl[23] = {UNKNOWN, MAPIPROP, (void *)c_contents, (void *)c_hierarchy, (void *)c_open_entry, (void *)c_set_search,
    (void *)c_get_search, (void *)c_create_entry, (void *)c_copy_entries, (void *)c_delete_entries, (void *)c_resolve_names};
static const void *const mailuser_vtbl[14] = {UNKNOWN, MAPIPROP};
static const void *const propdata_vtbl[18] = {UNKNOWN, MAPIPROP, (void *)p_set_obj_access, (void *)p_set_prop_access, (void *)p_get_prop_access, (void *)p_add_obj_props};

/* ---- exports ---- */
static struct wab_session *session_new(WAB_ALLOCATEBUFFER a, WAB_ALLOCATEMORE m, WAB_FREEBUFFER f)
{
    struct wab_session *s = wab_heap(sizeof(*s));
    if (!s) return 0;
    s->refs = 1;
    if (a && m && f) { s->mem.alloc = a; s->mem.more = m; s->mem.free = f; }
    else { s->mem.alloc = wab_allocate_buffer; s->mem.more = wab_allocate_more; s->mem.free = wab_free_buffer; }
    return s;
}
/* A program's own address book file (WAB_PARAM.szFileName) gets its own store
 * beside it, "<file>.ciukiwab"; without one the user's Address Book is used. */
static int private_store(const char *file, char dir[260])
{
    uint32_t n = 0;
    while (file[n]) n++;
    if (n + 10 >= 260) return -1;
    wab_bytes_copy(dir, file, n);
    wab_bytes_copy(dir + n, ".ciukiwab", 10);
    wab_make_dirs(dir);
    return GetFileAttributesA(dir) == 0xffffffffu ? -1 : 0;
}
HRESULT W32API WABOpenEx(void **adrbook, void **wabobject, WAB_PARAM *param, DWORD reserved, WAB_ALLOCATEBUFFER a, WAB_ALLOCATEMORE m, WAB_FREEBUFFER f)
{
    (void)reserved;
    if (!adrbook || !wabobject) return MAPI_E_INVALID_PARAMETER;
    *adrbook = 0; *wabobject = 0;
    struct wab_session *s = session_new(a, m, f);
    if (!s) return MAPI_E_NOT_ENOUGH_MEMORY;
    int located = param && param->szFileName && param->szFileName[0] ? private_store(param->szFileName, s->dir) : wab_store_path(s->dir);
    if (located) { wab_session_unref(s); return MAPI_E_NO_ACCESS; }
    E *ab = entry_new(s, E_ADRBOOK), *wo = entry_new(s, E_WABOBJ);
    wab_session_unref(s);
    if (!ab || !wo) { if (ab) entry_free(ab); if (wo) entry_free(wo); return MAPI_E_NOT_ENOUGH_MEMORY; }
    *adrbook = ab; *wabobject = wo;
    return S_OK;
}
HRESULT W32API WABOpen(void **adrbook, void **wabobject, WAB_PARAM *param, DWORD reserved)
{ return WABOpenEx(adrbook, wabobject, param, reserved, 0, 0, 0); }
SCODE W32API WABCreateIProp(const WAB_GUID *iid, WAB_ALLOCATEBUFFER a, WAB_ALLOCATEMORE m, WAB_FREEBUFFER f, void *reserved, void **out)
{
    (void)reserved;
    if (!out || !a || !m || !f) return MAPI_E_INVALID_PARAMETER;
    *out = 0;
    if (iid && !is_iid(iid, WAB_IID_IMAPIPROPDATA)) return MAPI_E_INTERFACE_NOT_SUPPORTED;
    struct wab_session *s = session_new(a, m, f);
    if (!s) return MAPI_E_NOT_ENOUGH_MEMORY;
    E *e = entry_new(s, E_PROPDATA);
    wab_session_unref(s);
    if (!e) return MAPI_E_NOT_ENOUGH_MEMORY;
    *out = e;
    return S_OK;
}
HRESULT W32API DllRegisterServer(void) { return S_OK; }
HRESULT W32API DllUnregisterServer(void) { return S_OK; }
