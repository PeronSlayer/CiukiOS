/* wab32.dll: IMAPITable over a snapshot of Address Book rows.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Method order: wabdefs.h MAPI_IMAPITABLE_METHODS. Behaviour follows the
 * IMAPITable reference (Microsoft Learn): SetColumns/QueryColumns
 * (TBL_ALL_COLUMNS), QueryRows (negative counts read backwards,
 * TBL_NOADVANCE, each row's lpProps a separate MAPI buffer), SeekRow with
 * the BOOKMARK_BEGINNING/CURRENT/END origins and lplRowsSought,
 * Restrict/FindRow over SRestriction, SortTable, CreateBookmark. The
 * Address Book's contents tables are snapshots (TBLTYPE_SNAPSHOT); they
 * send no notifications (Advise returns MAPI_E_NO_SUPPORT). */
#include "internal.h"
#define MAPI_E_TOO_COMPLEX ((HRESULT)0x80040117)
#define MARKS 16
struct wab_table {
    const void *const *vt;
    LONG refs;
    struct wab_session *s;
    struct wab_bag *rows;
    unsigned count, *view, visible, pos, ncols, nsort;
    ULONG *cols;
    SSortOrder sort[4];
    int unicode;
    unsigned marks[MARKS];
    uint16_t used;
};
typedef struct wab_table T;
static const uint8_t iid_tail[8] = {0xc0, 0, 0, 0, 0, 0, 0, 0x46};
static int is_iid(const WAB_GUID *g, uint32_t data1)
{ return g && g->Data1 == data1 && !g->Data2 && !g->Data3 && wab_bytes_equal(g->Data4, iid_tail, 8); }

static HRESULT W32API t_query(T *t, const WAB_GUID *iid, void **out)
{
    if (!out) return MAPI_E_INVALID_PARAMETER;
    *out = 0;
    if (!is_iid(iid, 0) && !is_iid(iid, WAB_IID_IMAPITABLE)) return MAPI_E_INTERFACE_NOT_SUPPORTED;
    t->refs++; *out = t;
    return S_OK;
}
static ULONG W32API t_addref(T *t) { return (ULONG)++t->refs; }
static ULONG W32API t_release(T *t)
{
    if (--t->refs) return (ULONG)t->refs;
    for (unsigned i = 0; i < t->count; i++) wab_bag_clear(&t->rows[i]);
    wab_heap_free(t->rows); wab_heap_free(t->view); wab_heap_free(t->cols);
    wab_session_unref(t->s);
    wab_heap_free(t);
    return 0;
}
static HRESULT W32API t_last_error(T *t, HRESULT hr, ULONG flags, MAPIERROR **out) { (void)t; (void)hr; (void)flags; if (out) *out = 0; return out ? S_OK : MAPI_E_INVALID_PARAMETER; }
static HRESULT W32API t_advise(T *t, ULONG mask, void *sink, ULONG *connection) { (void)t; (void)mask; (void)sink; if (connection) *connection = 0; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API t_unadvise(T *t, ULONG connection) { (void)t; (void)connection; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API t_status(T *t, ULONG *status, ULONG *type)
{ (void)t; if (!status || !type) return MAPI_E_INVALID_PARAMETER; *status = TBLSTAT_COMPLETE; *type = TBLTYPE_SNAPSHOT; return S_OK; }
static HRESULT W32API t_set_columns(T *t, const SPropTagArray *tags, ULONG flags)
{
    (void)flags;
    if (!tags || !tags->cValues || tags->cValues > 512) return MAPI_E_INVALID_PARAMETER;
    ULONG *c = wab_heap(tags->cValues * 4);
    if (!c) return MAPI_E_NOT_ENOUGH_MEMORY;
    wab_bytes_copy(c, tags->aulPropTag, tags->cValues * 4);
    wab_heap_free(t->cols); t->cols = c; t->ncols = tags->cValues;
    return S_OK;
}
static HRESULT W32API t_query_columns(T *t, ULONG flags, SPropTagArray **out)
{
    if (!out) return MAPI_E_INVALID_PARAMETER;
    *out = 0;
    ULONG cap = t->ncols;
    if (flags & TBL_ALL_COLUMNS) for (unsigned i = 0; i < t->count; i++) cap += t->rows[i].n;
    SPropTagArray *a = 0;
    if (t->s->mem.alloc(4 + (cap ? cap : 1) * 4, (void **)&a) || !a) return MAPI_E_NOT_ENOUGH_MEMORY;
    a->cValues = 0;
    if (!(flags & TBL_ALL_COLUMNS)) { wab_bytes_copy(a->aulPropTag, t->cols, t->ncols * 4); a->cValues = t->ncols; }
    else for (unsigned i = 0; i < t->count; i++) for (unsigned j = 0; j < t->rows[i].n; j++) {
        ULONG tag = t->rows[i].p[j].tag, k = 0;
        if (!t->unicode && PROP_TYPE(tag) == PT_UNICODE) tag = PROP_TAG(PT_STRING8, PROP_ID(tag));
        if (!t->unicode && PROP_TYPE(tag) == PT_MV_UNICODE) tag = PROP_TAG(PT_MV_STRING8, PROP_ID(tag));
        while (k < a->cValues && a->aulPropTag[k] != tag) k++;
        if (k == a->cValues) a->aulPropTag[a->cValues++] = tag;
    }
    *out = a;
    return S_OK;
}
static HRESULT W32API t_row_count(T *t, ULONG flags, ULONG *count) { (void)flags; if (!count) return MAPI_E_INVALID_PARAMETER; *count = t->visible; return S_OK; }
static int origin(T *t, ULONG bookmark, unsigned *at)
{
    if (bookmark == BOOKMARK_BEGINNING) *at = 0;
    else if (bookmark == BOOKMARK_CURRENT) *at = t->pos;
    else if (bookmark == BOOKMARK_END) *at = t->visible;
    else if (bookmark - 3 < MARKS && (t->used >> (bookmark - 3) & 1)) *at = t->marks[bookmark - 3] > t->visible ? t->visible : t->marks[bookmark - 3];
    else return -1;
    return 0;
}
static HRESULT W32API t_seek(T *t, ULONG bookmark, LONG rows, LONG *sought)
{
    unsigned at;
    if (origin(t, bookmark, &at)) return MAPI_E_INVALID_BOOKMARK;
    int64_t target = (int64_t)at + rows;
    if (target < 0) target = 0;
    if (target > t->visible) target = t->visible;
    if (sought) *sought = (LONG)(target - at);
    t->pos = (unsigned)target;
    return S_OK;
}
static HRESULT W32API t_seek_approx(T *t, ULONG num, ULONG den)
{
    if (!den || num > den) return MAPI_E_INVALID_PARAMETER;
    while (den > 0xffffu) { den >>= 1; num >>= 1; }    /* visible < 2^11: the product stays in 32 bits */
    t->pos = den ? t->visible * num / den : 0;
    return S_OK;
}
static HRESULT W32API t_position(T *t, ULONG *row, ULONG *num, ULONG *den)
{
    if (!row || !num || !den) return MAPI_E_INVALID_PARAMETER;
    *row = t->pos; *num = t->pos; *den = t->visible ? t->visible : 1;
    return S_OK;
}
static HRESULT W32API t_find(T *t, const SRestriction *r, ULONG bookmark, ULONG flags)
{
    unsigned at;
    if (!r) return MAPI_E_INVALID_PARAMETER;
    if (origin(t, bookmark, &at)) return MAPI_E_INVALID_BOOKMARK;
    if (flags & DIR_BACKWARD) {
        for (unsigned i = at; i-- > 0;) { int x = wab_restrict(&t->rows[t->view[i]], r, 0); if (x < 0) return MAPI_E_TOO_COMPLEX; if (x) { t->pos = i; return S_OK; } }
    } else {
        for (unsigned i = at; i < t->visible; i++) { int x = wab_restrict(&t->rows[t->view[i]], r, 0); if (x < 0) return MAPI_E_TOO_COMPLEX; if (x) { t->pos = i; return S_OK; } }
    }
    return MAPI_E_NOT_FOUND;
}
static int compare_rows(T *t, unsigned a, unsigned b)
{
    for (unsigned k = 0; k < t->nsort; k++) {
        const struct wab_prop *x = wab_bag_find(&t->rows[a], PROP_TAG(PT_UNSPECIFIED, PROP_ID(t->sort[k].ulPropTag)));
        const struct wab_prop *y = wab_bag_find(&t->rows[b], PROP_TAG(PT_UNSPECIFIED, PROP_ID(t->sort[k].ulPropTag)));
        int order;
        if (!x || !y) order = x ? 1 : y ? -1 : 0;
        else if (PROP_TYPE(x->tag) == PT_UNICODE && PROP_TYPE(y->tag) == PT_UNICODE) order = wab_wcmp((const WCHAR *)x->data, (const WCHAR *)y->data, 1);
        else if (PROP_TYPE(x->tag) == PT_LONG && PROP_TYPE(y->tag) == PT_LONG) { int32_t i, j; wab_bytes_copy(&i, x->data, 4); wab_bytes_copy(&j, y->data, 4); order = i < j ? -1 : i > j; }
        else order = 0;
        if (t->sort[k].ulOrder & TABLE_SORT_DESCEND) order = -order;
        if (order) return order;
    }
    return 0;
}
static void sort_view(T *t)
{
    for (unsigned i = 1; i < t->visible; i++) {
        unsigned v = t->view[i], j = i;
        while (j && compare_rows(t, t->view[j - 1], v) > 0) { t->view[j] = t->view[j - 1]; j--; }
        t->view[j] = v;
    }
}
static HRESULT W32API t_restrict(T *t, const SRestriction *r, ULONG flags)
{
    (void)flags;
    unsigned n = 0;
    for (unsigned i = 0; i < t->count; i++) {
        int x = r ? wab_restrict(&t->rows[i], r, 0) : 1;
        if (x < 0) return MAPI_E_TOO_COMPLEX;
        if (x) t->view[n++] = i;
    }
    t->visible = n; t->pos = 0;
    sort_view(t);
    return S_OK;
}
static HRESULT W32API t_bookmark(T *t, ULONG *out)
{
    if (!out) return MAPI_E_INVALID_PARAMETER;
    for (unsigned i = 0; i < MARKS; i++) if (!(t->used >> i & 1)) { t->used |= (uint16_t)(1u << i); t->marks[i] = t->pos; *out = 3 + i; return S_OK; }
    return MAPI_E_NOT_ENOUGH_MEMORY;
}
static HRESULT W32API t_free_bookmark(T *t, ULONG bookmark)
{
    if (bookmark < 3) return S_OK;
    if (bookmark - 3 >= MARKS || !(t->used >> (bookmark - 3) & 1)) return MAPI_E_INVALID_BOOKMARK;
    t->used &= (uint16_t)~(1u << (bookmark - 3));
    return S_OK;
}
static HRESULT W32API t_sort(T *t, const SSortOrderSet *set, ULONG flags)
{
    (void)flags;
    if (!set || set->cSorts > 4 || set->cCategories) return set && set->cCategories ? MAPI_E_TOO_COMPLEX : MAPI_E_INVALID_PARAMETER;
    t->nsort = set->cSorts;
    for (unsigned i = 0; i < set->cSorts; i++) t->sort[i] = set->aSort[i];
    /* re-sort the visible rows in their original order first, so equal keys keep the store order */
    for (unsigned i = 1; i < t->visible; i++) { unsigned v = t->view[i], j = i; while (j && t->view[j - 1] > v) { t->view[j] = t->view[j - 1]; j--; } t->view[j] = v; }
    sort_view(t);
    t->pos = 0;
    return S_OK;
}
static HRESULT W32API t_query_sort(T *t, SSortOrderSet **out)
{
    if (!out) return MAPI_E_INVALID_PARAMETER;
    SSortOrderSet *s = 0;
    if (t->s->mem.alloc(12 + (t->nsort ? t->nsort : 1) * 8, (void **)&s) || !s) return MAPI_E_NOT_ENOUGH_MEMORY;
    s->cSorts = t->nsort; s->cCategories = s->cExpanded = 0;
    for (unsigned i = 0; i < t->nsort; i++) s->aSort[i] = t->sort[i];
    *out = s;
    return S_OK;
}
static HRESULT W32API t_query_rows(T *t, LONG count, ULONG flags, SRowSet **out)
{
    if (!out) return MAPI_E_INVALID_PARAMETER;
    *out = 0;
    unsigned start = t->pos, n;
    if (count >= 0) { n = t->visible - t->pos; if ((ULONG)count < n) n = (unsigned)count; }
    else { ULONG back = (ULONG)0 - (ULONG)count; n = back < t->pos ? back : t->pos; start = t->pos - n; }
    SRowSet *set = 0;
    const struct wab_mem *m = &t->s->mem;
    if (m->alloc((ULONG)(sizeof(ULONG) * 2 + (n ? n : 1) * sizeof(SRow)), (void **)&set) || !set) return MAPI_E_NOT_ENOUGH_MEMORY;
    SRow *rows = (SRow *)((uint8_t *)set + ((uint8_t *)&set->aRow[0] - (uint8_t *)set));
    set->cRows = 0;
    for (unsigned i = 0; i < n; i++) {
        const struct wab_bag *b = &t->rows[t->view[start + i]];
        SPropValue *v = 0;
        if (m->alloc(t->ncols * (ULONG)sizeof(SPropValue), (void **)&v) || !v) {
            for (unsigned j = 0; j < set->cRows; j++) m->free(rows[j].lpProps);
            m->free(set);
            return MAPI_E_NOT_ENOUGH_MEMORY;
        }
        for (unsigned c = 0; c < t->ncols; c++) {
            v[c].dwAlignPad = 0; v[c].Value.li = 0;
            wab_emit(wab_bag_find(b, t->cols[c]), t->cols[c], t->unicode, &v[c], m, v);
        }
        rows[i].ulAdrEntryPad = 0; rows[i].cValues = t->ncols; rows[i].lpProps = v;
        set->cRows++;
    }
    if (!(flags & TBL_NOADVANCE)) t->pos = count >= 0 ? t->pos + n : start;
    *out = set;
    return S_OK;
}
static HRESULT W32API t_abort(T *t) { (void)t; return S_OK; }
static HRESULT W32API t_expand(T *t, ULONG cb, uint8_t *key, ULONG count, ULONG flags, SRowSet **rows, ULONG *more)
{ (void)t; (void)cb; (void)key; (void)count; (void)flags; if (rows) *rows = 0; if (more) *more = 0; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API t_collapse(T *t, ULONG cb, uint8_t *key, ULONG flags, ULONG *count)
{ (void)t; (void)cb; (void)key; (void)flags; if (count) *count = 0; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API t_wait(T *t, ULONG flags, ULONG timeout, ULONG *status)
{ (void)t; (void)flags; (void)timeout; if (status) *status = TBLSTAT_COMPLETE; return S_OK; }
static HRESULT W32API t_get_collapse(T *t, ULONG flags, ULONG cb, uint8_t *key, ULONG *n, uint8_t **state)
{ (void)t; (void)flags; (void)cb; (void)key; if (n) *n = 0; if (state) *state = 0; return MAPI_E_NO_SUPPORT; }
static HRESULT W32API t_set_collapse(T *t, ULONG flags, ULONG cb, uint8_t *state, ULONG *bookmark)
{ (void)t; (void)flags; (void)cb; (void)state; if (bookmark) *bookmark = 0; return MAPI_E_NO_SUPPORT; }

static const void *const table_vtbl[] = {
    (void *)t_query, (void *)t_addref, (void *)t_release,
    (void *)t_last_error, (void *)t_advise, (void *)t_unadvise, (void *)t_status, (void *)t_set_columns,
    (void *)t_query_columns, (void *)t_row_count, (void *)t_seek, (void *)t_seek_approx, (void *)t_position,
    (void *)t_find, (void *)t_restrict, (void *)t_bookmark, (void *)t_free_bookmark, (void *)t_sort,
    (void *)t_query_sort, (void *)t_query_rows, (void *)t_abort, (void *)t_expand, (void *)t_collapse,
    (void *)t_wait, (void *)t_get_collapse, (void *)t_set_collapse};
_Static_assert(sizeof(table_vtbl) / sizeof(table_vtbl[0]) == 26, "IMAPITable has 26 methods");

void *wab_table_new(struct wab_session *s, struct wab_bag *rows, unsigned count, const ULONG *columns, unsigned ncolumns, int unicode)
{
    T *t = wab_heap(sizeof(*t));
    unsigned *view = wab_heap((count ? count : 1) * (uint32_t)sizeof(unsigned));
    ULONG *cols = wab_heap(ncolumns * 4);
    if (!t || !view || !cols) {
        wab_heap_free(t); wab_heap_free(view); wab_heap_free(cols);
        for (unsigned i = 0; i < count; i++) wab_bag_clear(&rows[i]);
        wab_heap_free(rows);
        return 0;
    }
    t->vt = table_vtbl; t->refs = 1; t->s = s; wab_session_ref(s);
    t->rows = rows; t->count = count; t->view = view; t->visible = count;
    for (unsigned i = 0; i < count; i++) view[i] = i;
    for (unsigned i = 0; i < ncolumns; i++) {
        ULONG tag = columns[i];
        if (unicode && PROP_TYPE(tag) == PT_STRING8) tag = PROP_TAG(PT_UNICODE, PROP_ID(tag));
        cols[i] = tag;
    }
    t->cols = cols; t->ncols = ncolumns; t->unicode = unicode;
    return t;
}
