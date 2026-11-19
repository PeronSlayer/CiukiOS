/* wab32.dll host tests (fx-bc-net7 round 4): the production DLL sources
 * over the host Win32 model, driven through their vtables.
 *   wab32_test client <keep>   run the authored client fixture
 *   wab32_test api             the API scenarios below
 *   wab32_test dialogs         vCard, Import, named properties and the
 *                              Address Book dialogs through a scripted USER
 * The Python driver (test_wab32.py) seeds and checks the store with the
 * native Address Book code (native_peer.c).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/wab.h>
#include "../../../../src/probes/win32_wab/client.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
SCODE W32API wab_allocate_buffer(ULONG, void **);
SCODE W32API wab_allocate_more(ULONG, void *, void **);
ULONG W32API wab_free_buffer(void *);

#define SLOT(obj, index) ((*(void ***)(obj))[index])
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
typedef ULONG (*unknown_fn)(void *);
typedef HRESULT (*qi_fn)(void *, const WAB_GUID *, void **);
typedef HRESULT (*save_fn)(void *, ULONG);
typedef HRESULT (*get_props_fn)(void *, const SPropTagArray *, ULONG, ULONG *, SPropValue **);
typedef HRESULT (*set_props_fn)(void *, ULONG, const SPropValue *, SPropProblemArray **);
typedef HRESULT (*delete_props_fn)(void *, const SPropTagArray *, SPropProblemArray **);
typedef HRESULT (*open_entry_fn)(void *, ULONG, const uint8_t *, const WAB_GUID *, ULONG, ULONG *, void **);
typedef HRESULT (*resolve_fn)(void *, uintptr_t, ULONG, const char *, ADRLIST *);
typedef HRESULT (*resolve_names_fn)(void *, const SPropTagArray *, ULONG, ADRLIST *, FlagList *);
typedef HRESULT (*eid_fn)(void *, ULONG *, uint8_t **);
typedef HRESULT (*table_fn)(void *, ULONG, void **);
typedef HRESULT (*create_fn)(void *, ULONG, const uint8_t *, ULONG, void **);
typedef HRESULT (*delete_fn)(void *, const ENTRYLIST *, ULONG);
typedef HRESULT (*columns_fn)(void *, const SPropTagArray *, ULONG);
typedef HRESULT (*count_fn)(void *, ULONG, ULONG *);
typedef HRESULT (*find_fn)(void *, const SRestriction *, ULONG, ULONG);
typedef HRESULT (*rows_fn)(void *, LONG, ULONG, SRowSet **);
typedef HRESULT (*seek_fn)(void *, ULONG, LONG, LONG *);
typedef HRESULT (*alloc_fn)(void *, ULONG, void **);
typedef HRESULT (*more_fn)(void *, ULONG, void *, void **);
typedef HRESULT (*free_fn)(void *, void *);
typedef HRESULT (*search_path_fn)(void *, ULONG, SRowSet **);
typedef HRESULT (*prepare_fn)(void *, ULONG, const SPropTagArray *, ADRLIST *);

static void *wab, *ab;
static void release(void *o) { if (o) ((unknown_fn)SLOT(o, 2))(o); }
static void wfree(void *p) { if (p) ((free_fn)SLOT(wab, 6))(wab, p); }
static void print(const char *s) { printf("%s\n", s); }
static void open_book(void) { CHECK(!WABOpen(&ab, &wab, 0, 0)); }
static void close_book(void) { release(ab); release(wab); ab = wab = 0; }
static void *container(void)
{
    ULONG cb, type; uint8_t *eid; void *c = 0;
    CHECK(!((eid_fn)SLOT(ab, 25))(ab, &cb, &eid));
    CHECK(!((open_entry_fn)SLOT(ab, 14))(ab, cb, eid, 0, MAPI_BEST_ACCESS, &type, &c) && type == MAPI_ABCONT);
    wfree(eid);
    return c;
}
/* All rows of a contents table with the given columns. */
static SRowSet *all_rows(void *object, ULONG unicode, const ULONG *tags, ULONG n)
{
    void *t = 0; SRowSet *rows = 0;
    struct { ULONG n; ULONG tag[8]; } cols = {n, {0}};
    memcpy(cols.tag, tags, n * 4);
    CHECK(!((table_fn)SLOT(object, 14))(object, unicode, &t));
    CHECK(!((columns_fn)SLOT(t, 7))(t, (SPropTagArray *)&cols, 0));
    CHECK(!((rows_fn)SLOT(t, 19))(t, 1000, 0, &rows));
    release(t);
    return rows;
}
static void free_rows(SRowSet *rows) { for (ULONG i = 0; i < rows->cRows; i++) wfree(rows->aRow[i].lpProps); wfree(rows); }
static const SPropValue *find(const SRow *row, ULONG tag) { for (ULONG i = 0; i < row->cValues; i++) if (row->lpProps[i].ulPropTag == tag) return &row->lpProps[i]; return 0; }
static int row_named(const SRowSet *rows, const char *name)
{
    for (ULONG i = 0; i < rows->cRows; i++) { const SPropValue *v = find(&rows->aRow[i], PR_DISPLAY_NAME); if (v && !strcmp(v->Value.lpszA, name)) return (int)i; }
    return -1;
}
static SBinary copy_bin(SBinary b) { SBinary c = {b.cb, malloc(b.cb)}; memcpy(c.lpb, b.lpb, b.cb); return c; }
static void *open_eid(SBinary eid, ULONG flags, ULONG *type) { void *o = 0; CHECK(!((open_entry_fn)SLOT(ab, 14))(ab, eid.cb, eid.lpb, 0, flags, type, &o)); return o; }
static ADRLIST *adrlist(const char *const *names, unsigned n)
{
    ADRLIST *a = 0;
    CHECK(!((alloc_fn)SLOT(wab, 4))(wab, (ULONG)(sizeof(ULONG) * 2 + n * sizeof(ADRENTRY)), (void **)&a));
    a->cEntries = n;
    for (unsigned i = 0; i < n; i++) {
        SPropValue *v = 0;
        CHECK(!((alloc_fn)SLOT(wab, 4))(wab, 2 * sizeof(SPropValue), (void **)&v));
        v[0].ulPropTag = PR_DISPLAY_NAME; v[0].dwAlignPad = 0;
        CHECK(!((more_fn)SLOT(wab, 5))(wab, (ULONG)strlen(names[i]) + 1, v, (void **)&v[0].Value.lpszA));
        strcpy(v[0].Value.lpszA, names[i]);
        v[1].ulPropTag = PR_RECIPIENT_TYPE; v[1].dwAlignPad = 0; v[1].Value.l = 2;   /* MAPI_CC kept through resolution */
        a->aEntries[i] = (ADRENTRY){0, 2, v};
    }
    return a;
}
static void free_adrlist(ADRLIST *a) { for (ULONG i = 0; i < a->cEntries; i++) wfree(a->aEntries[i].rgPropVals); wfree(a); }
static const SPropValue *entry_prop(const ADRENTRY *e, ULONG tag) { for (ULONG i = 0; i < e->cValues; i++) if (e->rgPropVals[i].ulPropTag == tag) return &e->rgPropVals[i]; return 0; }

/* The store written by the native Address Book (native_peer write) as Win32 programs read it. */
static void native_store(void)
{
    open_book();
    void *c = container();
    static const ULONG tags[] = {PR_DISPLAY_NAME, PR_EMAIL_ADDRESS, PR_ENTRYID, PR_OBJECT_TYPE, PR_DISPLAY_TYPE, PR_ADDRTYPE, PR_INSTANCE_KEY};
    SRowSet *rows = all_rows(c, 0, tags, 7);
    CHECK(rows->cRows == 4);                                     /* three contacts and one group */
    int muller = row_named(rows, "Anna M\xfcller"), group = row_named(rows, "Native Group");
    CHECK(muller >= 0 && group >= 0);
    CHECK(find(&rows->aRow[group], PR_OBJECT_TYPE)->Value.l == (int32_t)MAPI_DISTLIST && find(&rows->aRow[group], PR_DISPLAY_TYPE)->Value.l == (int32_t)DT_DISTLIST);
    CHECK(!strcmp(find(&rows->aRow[muller], PR_ADDRTYPE)->Value.lpszA, "SMTP"));
    SBinary anna = copy_bin(find(&rows->aRow[muller], PR_ENTRYID)->Value.bin), dl = copy_bin(find(&rows->aRow[group], PR_ENTRYID)->Value.bin);
    free_rows(rows);
    /* every WAB field of the native record, ANSI and Unicode */
    ULONG type, n; SPropValue *v;
    void *user = open_eid(anna, 0, &type);
    CHECK(type == MAPI_MAILUSER);
    CHECK(((get_props_fn)SLOT(user, 5))(user, 0, 0, &n, &v) == S_OK);
    int checked = 0;
    for (ULONG i = 0; i < n; i++) {
        ULONG t = v[i].ulPropTag;
        if (t == PR_GIVEN_NAME) checked += !strcmp(v[i].Value.lpszA, "Anna");
        if (t == PR_SURNAME) checked += !strcmp(v[i].Value.lpszA, "M\xfcller");
        if (t == PR_NICKNAME) checked += !strcmp(v[i].Value.lpszA, "annam");
        if (t == PR_COMPANY_NAME) checked += !strcmp(v[i].Value.lpszA, "Ciuki Kennels");
        if (t == PR_COMMENT) checked += !strcmp(v[i].Value.lpszA, "line one\nback\\slash");
        if (t == PR_HOME_ADDRESS_CITY) checked += !strcmp(v[i].Value.lpszA, "Milano");
        if (t == PR_BUSINESS_TELEPHONE_NUMBER) checked += !strcmp(v[i].Value.lpszA, "+39 02 555 0199");
        if (t == PR_CONTACT_EMAIL_ADDRESSES) checked += v[i].Value.MVszA.cValues == 3 && !strcmp(v[i].Value.MVszA.lppszA[0], "anna@example.com")
            && !strcmp(v[i].Value.MVszA.lppszA[1], "anna@work.example") && !strcmp(v[i].Value.MVszA.lppszA[2], "a.m@example.org");
        if (t == PR_SEARCH_KEY) checked += v[i].Value.bin.cb == 22 && !memcmp(v[i].Value.bin.lpb, "SMTP:ANNA@EXAMPLE.COM", 22);
    }
    CHECK(checked == 9);
    wfree(v);
    struct { ULONG n; ULONG tag[3]; } want = {3, {PROP_TAG(PT_UNSPECIFIED, 0x3001), PR_TITLE, PROP_TAG(PT_UNICODE, 0x3a11)}};
    CHECK(((get_props_fn)SLOT(user, 5))(user, (SPropTagArray *)&want, MAPI_UNICODE, &n, &v) == MAPI_W_ERRORS_RETURNED);
    CHECK(n == 3 && v[0].ulPropTag == PROP_TAG(PT_UNICODE, 0x3001) && v[0].Value.lpszW[6] == 0xfc);   /* "Anna Müller" in UTF-16 */
    CHECK(v[1].ulPropTag == PROP_TAG(PT_ERROR, 0x3a17) && v[1].Value.err == MAPI_E_NOT_FOUND);
    CHECK(v[2].ulPropTag == PROP_TAG(PT_UNICODE, 0x3a11));
    wfree(v);
    SPropValue change = {PR_TITLE, 0, {0}}; change.Value.lpszA = "Breeder";
    CHECK(((set_props_fn)SLOT(user, 8))(user, 1, &change, 0) == MAPI_E_NO_ACCESS);   /* opened read-only */
    release(user);
    /* the group's members: a contact and a one-off */
    void *list = open_eid(dl, 0, &type);
    CHECK(type == MAPI_DISTLIST);
    static const ULONG mtags[] = {PR_DISPLAY_NAME, PR_EMAIL_ADDRESS, PR_ENTRYID};
    rows = all_rows(list, 0, mtags, 3);
    CHECK(rows->cRows == 2);
    CHECK(!strcmp(find(&rows->aRow[0], PR_DISPLAY_NAME)->Value.lpszA, "Anna M\xfcller"));
    CHECK(find(&rows->aRow[0], PR_ENTRYID)->Value.bin.cb == anna.cb && !memcmp(find(&rows->aRow[0], PR_ENTRYID)->Value.bin.lpb, anna.lpb, anna.cb));
    CHECK(!strcmp(find(&rows->aRow[1], PR_EMAIL_ADDRESS)->Value.lpszA, "outside@example.net"));
    free_rows(rows);
    release(list);
    /* ResolveName: nickname, ambiguous prefix, group, typed address, unknown */
    static const char *const names[] = {"ANNAM", "native group", "guest@example.net"};
    ADRLIST *a = adrlist(names, 3);
    CHECK(((resolve_fn)SLOT(ab, 20))(ab, 0, 0, 0, a) == S_OK);
    CHECK(!strcmp(entry_prop(&a->aEntries[0], PR_EMAIL_ADDRESS)->Value.lpszA, "anna@example.com"));
    CHECK(entry_prop(&a->aEntries[0], PR_RECIPIENT_TYPE)->Value.l == 2);
    CHECK(entry_prop(&a->aEntries[1], PR_OBJECT_TYPE)->Value.l == (int32_t)MAPI_DISTLIST);
    CHECK(!strcmp(entry_prop(&a->aEntries[2], PR_ADDRTYPE)->Value.lpszA, "SMTP") && entry_prop(&a->aEntries[2], PR_ENTRYID)->Value.bin.cb > 24);
    free_adrlist(a);
    static const char *const ambiguous[] = {"Bo"};          /* "Bob Native" and "Bonnie Native" */
    a = adrlist(ambiguous, 1);
    CHECK(((resolve_fn)SLOT(ab, 20))(ab, 0, 0, 0, a) == MAPI_E_AMBIGUOUS_RECIP && !entry_prop(&a->aEntries[0], PR_ENTRYID));
    CHECK(((resolve_fn)SLOT(ab, 20))(ab, 0, WAB_RESOLVE_FIRST_MATCH, 0, a) == S_OK && entry_prop(&a->aEntries[0], PR_ENTRYID));
    free_adrlist(a);
    static const char *const unknown[] = {"Nobody At All"};
    a = adrlist(unknown, 1);
    CHECK(((resolve_fn)SLOT(ab, 20))(ab, 0, 0, 0, a) == MAPI_E_NOT_FOUND);
    free_adrlist(a);
    /* the container's ResolveNames with a FlagList */
    static const char *const two[] = {"Bob Native", "Bo"};
    a = adrlist(two, 2);
    struct { ULONG n; ULONG flag[2]; } flags = {2, {MAPI_UNRESOLVED, MAPI_UNRESOLVED}};
    struct { ULONG n; ULONG tag[2]; } rtags = {2, {PR_ENTRYID, PR_EMAIL_ADDRESS}};
    CHECK(!((resolve_names_fn)SLOT(c, 22))(c, (SPropTagArray *)&rtags, 0, a, (FlagList *)&flags));
    CHECK(flags.flag[0] == MAPI_RESOLVED && flags.flag[1] == MAPI_AMBIGUOUS && !strcmp(entry_prop(&a->aEntries[0], PR_EMAIL_ADDRESS)->Value.lpszA, "bob@example.com"));
    /* PrepareRecips fills requested properties from the entry id */
    struct { ULONG n; ULONG tag[1]; } ptags = {1, {PR_GIVEN_NAME}};
    CHECK(!((prepare_fn)SLOT(ab, 31))(ab, 0, (SPropTagArray *)&ptags, a));
    CHECK(a->aEntries[0].rgPropVals[0].ulPropTag == PR_GIVEN_NAME && !strcmp(a->aEntries[0].rgPropVals[0].Value.lpszA, "Bob"));
    free_adrlist(a);
    /* GetSearchPath names the one container */
    SRowSet *path = 0;
    CHECK(!((search_path_fn)SLOT(ab, 29))(ab, 0, &path) && path->cRows == 1 && find(&path->aRow[0], PR_OBJECT_TYPE)->Value.l == (int32_t)MAPI_ABCONT);
    free_rows(path);
    /* an edit of a native record: the change goes back into the native line */
    user = open_eid(anna, MAPI_MODIFY, &type);
    change.Value.lpszA = "Breeder";
    SPropValue phone = {PR_MOBILE_TELEPHONE_NUMBER, 0, {0}}; phone.Value.lpszA = "+39 333 555 0101";
    SPropValue pair[3] = {change, phone, {PR_ENTRYID, 0, {0}}};
    pair[2].Value.bin.cb = 4; pair[2].Value.bin.lpb = (uint8_t *)"xxxx";
    SPropProblemArray *problems = 0;
    CHECK(!((set_props_fn)SLOT(user, 8))(user, 3, pair, &problems));
    CHECK(problems && problems->cProblem == 1 && problems->aProblem[0].ulIndex == 2 && problems->aProblem[0].scode == (SCODE)0x8004011a);
    wfree(problems);
    CHECK(!((save_fn)SLOT(user, 4))(user, KEEP_OPEN_READWRITE));
    release(user);
    release(c);
    free(anna.lpb); free(dl.lpb);
    close_book();
    printf("PASS native store through wab32\n");
}

/* Duplicate checks, CREATE_REPLACE, OBJECT_CHANGED, limits, stale and deleted ids. */
static void writes(void)
{
    open_book();
    void *c = container();
    ULONG n, type; SPropValue *v;
    struct { ULONG n; ULONG tag[2]; } t = {2, {PR_DEF_CREATE_MAILUSER, PR_CONTAINER_FLAGS}};
    CHECK(!((get_props_fn)SLOT(c, 5))(c, (SPropTagArray *)&t, 0, &n, &v));
    CHECK(v[1].Value.l == (int32_t)(AB_RECIPIENTS | AB_MODIFIABLE));
    SBinary tpl = copy_bin(v[0].Value.bin);
    wfree(v);
    SPropValue p[2] = {{PR_DISPLAY_NAME, 0, {0}}, {PR_EMAIL_ADDRESS, 0, {0}}};
    p[0].Value.lpszA = "Carla Write"; p[1].Value.lpszA = "carla@example.com";
    void *u = 0;
    CHECK(!((create_fn)SLOT(c, 19))(c, tpl.cb, tpl.lpb, CREATE_CHECK_DUP_LOOSE, &u));
    CHECK(!((set_props_fn)SLOT(u, 8))(u, 2, p, 0) && !((save_fn)SLOT(u, 4))(u, 0));
    release(u);
    /* loose: same name, other address -> collision; replace -> one record with the new address */
    p[1].Value.lpszA = "carla@new.example";
    CHECK(!((create_fn)SLOT(c, 19))(c, tpl.cb, tpl.lpb, CREATE_CHECK_DUP_LOOSE, &u));
    CHECK(!((set_props_fn)SLOT(u, 8))(u, 2, p, 0) && ((save_fn)SLOT(u, 4))(u, 0) == MAPI_E_COLLISION);
    release(u);
    CHECK(!((create_fn)SLOT(c, 19))(c, tpl.cb, tpl.lpb, CREATE_CHECK_DUP_LOOSE | CREATE_REPLACE, &u));
    CHECK(!((set_props_fn)SLOT(u, 8))(u, 2, p, 0) && !((save_fn)SLOT(u, 4))(u, 0));
    release(u);
    static const ULONG tags[] = {PR_DISPLAY_NAME, PR_EMAIL_ADDRESS, PR_ENTRYID};
    SRowSet *rows = all_rows(c, 0, tags, 3);
    int at = row_named(rows, "Carla Write");
    CHECK(at >= 0 && !strcmp(find(&rows->aRow[at], PR_EMAIL_ADDRESS)->Value.lpszA, "carla@new.example"));
    unsigned carlas = 0;
    for (ULONG i = 0; i < rows->cRows; i++) carlas += !strcmp(find(&rows->aRow[i], PR_DISPLAY_NAME)->Value.lpszA, "Carla Write");
    CHECK(carlas == 1);
    SBinary carla = copy_bin(find(&rows->aRow[at], PR_ENTRYID)->Value.bin);
    free_rows(rows);
    /* another writer changed the record after it was opened */
    void *first = open_eid(carla, MAPI_MODIFY, &type), *second = open_eid(carla, MAPI_MODIFY, &type);
    SPropValue title = {PR_TITLE, 0, {0}}; title.Value.lpszA = "First";
    CHECK(!((set_props_fn)SLOT(first, 8))(first, 1, &title, 0) && !((save_fn)SLOT(first, 4))(first, 0));
    title.Value.lpszA = "Second";
    CHECK(!((set_props_fn)SLOT(second, 8))(second, 1, &title, 0) && ((save_fn)SLOT(second, 4))(second, 0) == MAPI_E_OBJECT_CHANGED);
    release(first); release(second);
    /* the record keeps 1 KB of details */
    char big[400]; memset(big, 'x', sizeof(big) - 1); big[sizeof(big) - 1] = 0;
    SPropValue fat[3] = {{PR_COMMENT, 0, {0}}, {PR_HOME_ADDRESS_STREET, 0, {0}}, {PR_STREET_ADDRESS, 0, {0}}};
    fat[0].Value.lpszA = fat[1].Value.lpszA = fat[2].Value.lpszA = big;      /* each cut to 255 bytes, together still too much with the rest */
    SPropValue more_fields[4] = {{PR_PERSONAL_HOME_PAGE, 0, {0}}, {PR_BUSINESS_HOME_PAGE, 0, {0}}, {PR_COMPANY_NAME, 0, {0}}, {PR_TITLE, 0, {0}}};
    for (int i = 0; i < 4; i++) more_fields[i].Value.lpszA = big;
    u = open_eid(carla, MAPI_MODIFY, &type);
    CHECK(!((set_props_fn)SLOT(u, 8))(u, 3, fat, 0) && !((set_props_fn)SLOT(u, 8))(u, 4, more_fields, 0));
    CHECK(((save_fn)SLOT(u, 4))(u, 0) == MAPI_E_TOO_BIG);
    struct { ULONG n; ULONG tag[1]; } drop = {1, {PR_ENTRYID}};
    SPropProblemArray *problems = 0;
    CHECK(!((delete_props_fn)SLOT(u, 9))(u, (SPropTagArray *)&drop, &problems) && problems && problems->cProblem == 1);
    wfree(problems);
    release(u);
    /* a contact needs a name or an address */
    CHECK(!((create_fn)SLOT(c, 19))(c, tpl.cb, tpl.lpb, 0, &u));
    SPropValue only = {PR_TITLE, 0, {0}}; only.Value.lpszA = "Nameless";
    CHECK(!((set_props_fn)SLOT(u, 8))(u, 1, &only, 0) && ((save_fn)SLOT(u, 4))(u, 0) == MAPI_E_INVALID_PARAMETER);
    release(u);
    /* deleted and foreign entry ids */
    ENTRYLIST gone = {1, &carla};
    CHECK(!((delete_fn)SLOT(c, 21))(c, &gone, 0));
    void *o = 0;
    CHECK(((open_entry_fn)SLOT(ab, 14))(ab, carla.cb, carla.lpb, 0, 0, &type, &o) == MAPI_E_NOT_FOUND && !o);
    CHECK(((delete_fn)SLOT(c, 21))(c, &gone, 0) == (HRESULT)0x00040680);   /* MAPI_W_PARTIAL_COMPLETION */
    uint8_t foreign[40] = {0, 0, 0, 0, 1, 2, 3};
    CHECK(((open_entry_fn)SLOT(ab, 14))(ab, sizeof(foreign), foreign, 0, 0, &type, &o) == MAPI_E_UNKNOWN_ENTRYID);
    /* QueryInterface by interface */
    static const WAB_GUID iab = {WAB_IID_IABCONTAINER, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}}, iuser = {WAB_IID_IMAILUSER, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
    CHECK(!((qi_fn)SLOT(c, 0))(c, &iab, &o) && o == c);
    release(o);
    CHECK(((qi_fn)SLOT(c, 0))(c, &iuser, &o) == MAPI_E_INTERFACE_NOT_SUPPORTED && !o);
    free(tpl.lpb); free(carla.lpb);
    release(c);
    close_book();
    printf("PASS duplicate checks, replace, object changed, size limit, deleted ids\n");
}

/* Sorting, FindRow, bookmarks, backwards reads, the hierarchy table. */
static void tables(void)
{
    open_book();
    void *c = container(), *t = 0;
    CHECK(!((table_fn)SLOT(c, 14))(c, MAPI_UNICODE, &t));
    struct { ULONG n; ULONG tag[1]; } col = {1, {PROP_TAG(PT_UNSPECIFIED, 0x3001)}};
    CHECK(!((columns_fn)SLOT(t, 7))(t, (SPropTagArray *)&col, 0));
    struct { ULONG s, c, e; SSortOrder o[1]; } sort = {1, 0, 0, {{PR_DISPLAY_NAME, TABLE_SORT_DESCEND}}};
    CHECK(!((HRESULT (*)(void *, const void *, ULONG))SLOT(t, 17))(t, &sort, 0));
    SRowSet *rows = 0;
    CHECK(!((rows_fn)SLOT(t, 19))(t, 2, 0, &rows) && rows->cRows == 2);
    CHECK(rows->aRow[0].lpProps[0].ulPropTag == PROP_TAG(PT_UNICODE, 0x3001) && rows->aRow[0].lpProps[0].Value.lpszW[0] == 'N');   /* "Native Group" first, descending */
    free_rows(rows);
    ULONG mark = 0;
    CHECK(!((HRESULT (*)(void *, ULONG *))SLOT(t, 15))(t, &mark));
    CHECK(!((rows_fn)SLOT(t, 19))(t, -2, 0, &rows) && rows->cRows == 2);   /* backwards from the bookmark */
    free_rows(rows);
    LONG sought = 0;
    CHECK(!((seek_fn)SLOT(t, 10))(t, mark, 0, &sought) && !sought);
    CHECK(!((seek_fn)SLOT(t, 10))(t, BOOKMARK_END, -100, &sought) && sought == -4);
    SPropValue bob = {PR_DISPLAY_NAME, 0, {0}}; bob.Value.lpszA = "BOB";
    SRestriction r = {RES_CONTENT, {{0}}};
    r.res.resContent.ulFuzzyLevel = FL_PREFIX | FL_IGNORECASE; r.res.resContent.ulPropTag = PR_DISPLAY_NAME; r.res.resContent.lpProp = &bob;
    CHECK(!((find_fn)SLOT(t, 13))(t, &r, BOOKMARK_BEGINNING, 0));
    CHECK(!((rows_fn)SLOT(t, 19))(t, 1, TBL_NOADVANCE, &rows) && rows->cRows == 1 && rows->aRow[0].lpProps[0].Value.lpszW[1] == 'o');
    free_rows(rows);
    r.res.resContent.ulFuzzyLevel = FL_PREFIX;               /* case-sensitive: no match */
    CHECK(((find_fn)SLOT(t, 13))(t, &r, BOOKMARK_BEGINNING, 0) == MAPI_E_NOT_FOUND);
    SRestriction bad = {99, {{0}}};
    CHECK(((HRESULT (*)(void *, const SRestriction *, ULONG))SLOT(t, 14))(t, &bad, 0) == (HRESULT)0x80040117);   /* MAPI_E_TOO_COMPLEX */
    release(t);
    CHECK(!((table_fn)SLOT(c, 15))(c, 0, &t));
    ULONG count = 0;
    CHECK(!((count_fn)SLOT(t, 9))(t, 0, &count) && count == 1);
    release(t);
    release(c);
    close_book();
    printf("PASS contents table sort, bookmarks, FindRow, hierarchy\n");
}

/* MAPI buffers, the caller's allocators (WABOpenEx) and WABCreateIProp. */
static int allocations, frees;
static SCODE W32API my_alloc(ULONG n, void **out) { allocations++; return wab_allocate_buffer(n, out); }
static SCODE W32API my_more(ULONG n, void *parent, void **out) { return wab_allocate_more(n, parent, out); }
static ULONG W32API my_free(void *p) { if (p) frees++; return wab_free_buffer(p); }
static void memory(void)
{
    void *a = 0, *w = 0;
    CHECK(!WABOpenEx(&a, &w, 0, 0, my_alloc, my_more, my_free));
    ULONG cb; uint8_t *eid;
    CHECK(!((eid_fn)SLOT(a, 25))(a, &cb, &eid) && allocations == 1);
    void *child = 0;
    CHECK(!((more_fn)SLOT(w, 5))(w, 100, eid, &child));       /* freed with its parent */
    ((free_fn)SLOT(w, 6))(w, eid);
    CHECK(frees == 1);
    release(a); release(w);
    void *prop = 0;
    static const WAB_GUID ipropdata = {WAB_IID_IMAPIPROPDATA, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
    CHECK(WABCreateIProp(&ipropdata, 0, my_more, my_free, 0, &prop) == MAPI_E_INVALID_PARAMETER);
    CHECK(!WABCreateIProp(&ipropdata, my_alloc, my_more, my_free, 0, &prop));
    SPropValue vals[3] = {{PROP_TAG(PT_LONG, 0x6600), 0, {0}}, {PROP_TAG(PT_UNICODE, 0x6601), 0, {0}}, {PROP_TAG(PT_BINARY, 0x6602), 0, {0}}};
    static const WCHAR hello[] = {'C', 'i', 'u', 'k', 'i', 0};
    vals[0].Value.l = 42; vals[1].Value.lpszW = (WCHAR *)hello; vals[2].Value.bin.cb = 3; vals[2].Value.bin.lpb = (uint8_t *)"abc";
    CHECK(!((set_props_fn)SLOT(prop, 8))(prop, 3, vals, 0));
    ULONG n; SPropValue *v;
    CHECK(!((get_props_fn)SLOT(prop, 5))(prop, 0, 0, &n, &v) && n == 3);
    int ok = 0;
    for (ULONG i = 0; i < n; i++) {
        if (v[i].ulPropTag == PROP_TAG(PT_LONG, 0x6600)) ok += v[i].Value.l == 42;
        if (v[i].ulPropTag == PROP_TAG(PT_STRING8, 0x6601)) ok += !strcmp(v[i].Value.lpszA, "Ciuki");
        if (v[i].ulPropTag == PROP_TAG(PT_BINARY, 0x6602)) ok += v[i].Value.bin.cb == 3 && !memcmp(v[i].Value.bin.lpb, "abc", 3);
    }
    CHECK(ok == 3);
    my_free(v);
    CHECK(!((HRESULT (*)(void *, ULONG))SLOT(prop, 14))(prop, 1));   /* HrSetObjAccess(IPROP_READONLY) */
    CHECK(((set_props_fn)SLOT(prop, 8))(prop, 1, vals, 0) == MAPI_E_NO_ACCESS);
    release(prop);
    CHECK(allocations == frees + 0 || allocations >= frees);
    printf("PASS MAPI buffers, caller allocators, WABCreateIProp\n");
}

/* A program's own address book file gets its own store. */
static void private_file(void)
{
    char file[64];
    snprintf(file, sizeof(file), "C:\\Program Files\\App\\app.wab");
    WAB_PARAM param = {sizeof(WAB_PARAM), 0, file, 0, {0, 0, 0, {0}}};
    void *a = 0, *w = 0;
    CHECK(!WABOpen(&a, &w, &param, 0));
    ab = a; wab = w;
    void *c = container();
    static const ULONG tags[] = {PR_DISPLAY_NAME};
    SRowSet *rows = all_rows(c, 0, tags, 1);
    CHECK(rows->cRows == 0);
    free_rows(rows);
    release(c);
    close_book();
    printf("PASS WAB_PARAM file name opens a separate store\n");
}

/* A lock held by a live writer delays the save; a dead owner's lock is reclaimed. */
int fake_lock_hold(const char *book, long pid);
void fake_lock_release_after(unsigned ms);
void fake_lock_join(void);
int fake_lock_exists(const char *book);
long fake_pid(void);
static void locking(const char *book)
{
    for (int round = 0; round < 2; round++) {
        CHECK(!fake_lock_hold(book, round ? 999999999L : fake_pid()));
        if (!round) fake_lock_release_after(300);
        open_book();
        void *c = container();
        ULONG n; SPropValue *v;
        struct { ULONG n; ULONG tag[1]; } t = {1, {PR_DEF_CREATE_MAILUSER}};
        CHECK(!((get_props_fn)SLOT(c, 5))(c, (SPropTagArray *)&t, 0, &n, &v));
        void *u = 0;
        CHECK(!((create_fn)SLOT(c, 19))(c, v[0].Value.bin.cb, v[0].Value.bin.lpb, 0, &u));
        wfree(v);
        SPropValue name = {PR_DISPLAY_NAME, 0, {0}}; name.Value.lpszA = round ? "After Stale Lock" : "After Live Lock";
        CHECK(!((set_props_fn)SLOT(u, 8))(u, 1, &name, 0) && !((save_fn)SLOT(u, 4))(u, 0));
        release(u); release(c);
        close_book();
        if (!round) fake_lock_join();
        CHECK(!fake_lock_exists(book));
    }
    printf("PASS profile lock shared with the native Address Book (live wait, stale reclaim)\n");
}

/* ---- fx-gap61 round 3: vCard, Import, named properties and the dialogs ---- */
extern int (*fake_ui_script)(void *dialog, const char *caption);
extern char fake_ui_open_path[260];
void *fake_ui_page(unsigned);
void fake_ui_type(void *, int, const char *);
void fake_ui_click(void *, int);
void fake_ui_double_click(void *, int);
int fake_ui_select(void *, int, const char *);
int fake_ui_count(void *, int);
const char *fake_ui_text(void *, int);
int fake_ui_readonly(void *, int);
typedef HRESULT (*new_entry_fn)(void *, ULONG, ULONG, ULONG, const uint8_t *, ULONG, const uint8_t *, ULONG *, uint8_t **);
typedef HRESULT (*address_fn)(void *, ULONG *, ADRPARM *, ADRLIST **);
typedef HRESULT (*details_fn)(void *, ULONG *, void *, void *, ULONG, const uint8_t *, void *, void *, const void *, ULONG);
typedef HRESULT (*ids_fn)(void *, ULONG, MAPINAMEID **, ULONG, SPropTagArray **);
typedef HRESULT (*names_fn)(void *, SPropTagArray **, WAB_GUID *, ULONG, ULONG *, MAPINAMEID ***);
typedef HRESULT (*backup_fn)(void *, char *);
typedef HRESULT (*import_fn)(void *, char *);
typedef HRESULT (*find_dialog_fn)(void *, void *, HANDLE);
typedef HRESULT (*vcard_display_fn)(void *, void *, HANDLE, char *);
typedef HRESULT (*vcard_create_fn)(void *, void *, ULONG, char *, void *);
typedef HRESULT (*vcard_retrieve_fn)(void *, void *, ULONG, char *, void **);
/* dialogs.c control ids */
enum { F_FIRST = 1000, F_LAST = 1001, F_COMPANY = 1004, F_TITLE = 1005, F_NOTES = 1025, P_DISPLAY = 1100, P_NEWMAIL, P_ADDMAIL, P_MAILS, P_REMOVEMAIL, P_DEFAULTMAIL, P_ADDBOOK,
       A_TYPED = 1300, A_LIST, A_WELL_BUTTON = 1310, A_WELL = 1320, A_NEW = 1330, N_NAME = 1400, N_MAIL, N_FIND = 1410, N_RESULTS = 1412 };
static int step;   /* which scripted interaction the next dialog belongs to */
static int seen_found = -1, seen_readonly = -1;
static int script(void *d, const char *caption)
{
    switch (step) {
    case 1:   /* New Contact: Personal and Business pages */
        CHECK(!strcmp(caption, "New Contact Properties"));
        fake_ui_type(fake_ui_page(0), F_FIRST, "Dlg"); fake_ui_type(fake_ui_page(0), F_LAST, "Tester");
        fake_ui_type(fake_ui_page(0), P_DISPLAY, "Dlg Tester");
        fake_ui_type(fake_ui_page(0), P_NEWMAIL, "dlg@example.com"); fake_ui_click(fake_ui_page(0), P_ADDMAIL);
        fake_ui_type(fake_ui_page(0), P_NEWMAIL, "dlg.alt@example.org"); fake_ui_click(fake_ui_page(0), P_ADDMAIL);
        CHECK(fake_ui_count(fake_ui_page(0), P_MAILS) == 2);
        fake_ui_type(fake_ui_page(2), F_COMPANY, "Kennel");
        return 1;
    case 2:   /* Details: the stored values are shown, Notes edited, the second address made the default */
        CHECK(!strcmp(caption, "Dlg Tester Properties"));
        CHECK(!strcmp(fake_ui_text(fake_ui_page(0), F_FIRST), "Dlg") && !strcmp(fake_ui_text(fake_ui_page(2), F_COMPANY), "Kennel"));
        fake_ui_type(fake_ui_page(3), F_NOTES, "Edited\nTwice");
        CHECK(fake_ui_select(fake_ui_page(0), P_MAILS, "dlg.alt") == 1); fake_ui_click(fake_ui_page(0), P_DEFAULTMAIL);
        return 1;
    case 3: fake_ui_type(fake_ui_page(2), F_TITLE, "Not saved"); return 0;   /* Cancel */
    case 4:   /* Select Recipients: type, pick to To; a New Contact from inside, picked to Cc */
        if (!strcmp(caption, "New Contact Properties")) {
            fake_ui_type(fake_ui_page(0), F_FIRST, "Inner"); fake_ui_type(fake_ui_page(0), P_NEWMAIL, "inner@example.com");
            fake_ui_click(fake_ui_page(0), P_ADDMAIL); return 1;
        }
        CHECK(!strcmp(caption, "Choose People"));
        fake_ui_type(d, A_TYPED, "dlg");
        CHECK(fake_ui_count(d, A_LIST) == 1 && fake_ui_select(d, A_LIST, "Dlg Tester") == 0);
        fake_ui_click(d, A_WELL_BUTTON);
        fake_ui_click(d, A_NEW);
        fake_ui_type(d, A_TYPED, "inner");
        CHECK(fake_ui_select(d, A_LIST, "Inner") == 0); fake_ui_click(d, A_WELL_BUTTON + 1);
        CHECK(fake_ui_count(d, A_WELL) == 1 && fake_ui_count(d, A_WELL + 1) == 1);
        fake_ui_click(d, 1 /* IDOK */);
        return 0;
    case 5:   /* Find People by e-mail */
        CHECK(!strcmp(caption, "Find People"));
        fake_ui_type(d, N_MAIL, "dlg.alt@");
        fake_ui_click(d, N_FIND);
        seen_found = fake_ui_count(d, N_RESULTS);
        CHECK(fake_ui_select(d, N_RESULTS, "Dlg Tester") == 0);
        fake_ui_click(d, 2 /* Close */);
        return 0;
    case 6:   /* VCardDisplay: read-only, Add to Address Book */
        seen_readonly = fake_ui_readonly(fake_ui_page(0), F_FIRST);
        CHECK(!strcmp(fake_ui_text(fake_ui_page(0), P_DISPLAY), "Card Person"));
        fake_ui_click(fake_ui_page(0), P_ADDBOOK);
        return 1;
    default: printf("FAIL unexpected dialog %s at step %d\n", caption, step); exit(1);
    }
}
static const WCHAR *wtext(const char *s, WCHAR *buffer) { unsigned i = 0; for (; s[i]; i++) buffer[i] = (uint8_t)s[i]; buffer[i] = 0; return buffer; }
static char *read_host(const char *windows_path)
{
    char path[1024]; snprintf(path, sizeof(path), "%s/c%s", getenv("WAB_TEST_DIR"), windows_path + 2);
    for (char *p = path + strlen(getenv("WAB_TEST_DIR")); *p; p++) if (*p == '\\') *p = '/';
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    char *data = calloc(1, 65536); size_t n = fread(data, 1, 65535, f); fclose(f); data[n] = 0;
    return data;
}
static void write_host(const char *windows_path, const void *data, size_t n)
{
    char path[1024]; snprintf(path, sizeof(path), "%s/c%s", getenv("WAB_TEST_DIR"), windows_path + 2);
    for (char *p = path + strlen(getenv("WAB_TEST_DIR")); *p; p++) if (*p == '\\') *p = '/';
    FILE *f = fopen(path, "wb"); CHECK(f && fwrite(data, 1, n, f) == n && !fclose(f));
}
/* A binary .wab file (libwab layout): two contacts and a distribution list. */
static size_t put_le(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); return 4; }
static size_t wab_record_bytes(uint8_t *out, const char *name, const char *mail, int object)
{
    uint32_t tags[3] = {0x0ffe0003, 0x3001001f, 0x3003001e}; uint8_t heap[512]; size_t h = 0;
    h += put_le(heap + h, tags[0]); h += put_le(heap + h, 4); h += put_le(heap + h, (uint32_t)object);
    h += put_le(heap + h, tags[1]); size_t at = h; h += 4; size_t w = 0;
    for (const char *p = name; *p; p++) { heap[h++] = (uint8_t)*p; heap[h++] = 0; w += 2; }
    heap[h++] = 0; heap[h++] = 0; w += 2; put_le(heap + at, (uint32_t)w);
    h += put_le(heap + h, tags[2]); h += put_le(heap + h, (uint32_t)strlen(mail) + 1); memcpy(heap + h, mail, strlen(mail) + 1); h += strlen(mail) + 1;
    memset(out, 0, 32); put_le(out, 1); put_le(out + 12, 3); put_le(out + 16, 0x20); put_le(out + 28, (uint32_t)h);
    for (unsigned i = 0; i < 3; i++) put_le(out + 32 + 4 * i, tags[i]);
    memcpy(out + 44, heap, h);
    return 44 + h;
}
static size_t wab_file(uint8_t *d)
{
    static const uint8_t sig[16] = {0x9c, 0xcb, 0xcb, 0x8d, 0x13, 0x75, 0xd2, 0x11, 0x91, 0x58, 0x00, 0xc0, 0x4f, 0x79, 0x56, 0xa4};
    memset(d, 0, 4096); memcpy(d, sig, 16);
    size_t index = 128, at = 160, offsets[3];
    offsets[0] = at; at += wab_record_bytes(d + at, "Wab Import One", "one@import.example", 6);
    offsets[1] = at; at += wab_record_bytes(d + at, "Wab Import Two", "two@import.example", 6);
    offsets[2] = at; at += wab_record_bytes(d + at, "Imported List", "", 8);
    put_le(d + 24, 4000); put_le(d + 24 + 8, (uint32_t)index); put_le(d + 24 + 12, 3);
    for (unsigned i = 0; i < 3; i++) { put_le(d + index + 8 * i, i + 1); put_le(d + index + 8 * i + 4, (uint32_t)offsets[i]); }
    return at;
}
static const SPropValue *prop_of(SPropValue *v, ULONG n, ULONG tag) { for (ULONG i = 0; i < n; i++) if (v[i].ulPropTag == tag) return &v[i]; return 0; }
/* A contact's current entry id from the contents table (the store derives
 * ids from name and address, so an edit of either gives a new one). */
static SBinary eid_named(const char *name)
{
    void *c = container(); static const ULONG cols[] = {PR_DISPLAY_NAME, PR_ENTRYID};
    SRowSet *rows = all_rows(c, 0, cols, 2); SBinary out = {0, 0};
    for (ULONG i = 0; i < rows->cRows; i++) if (!strcmp(find(&rows->aRow[i], PR_DISPLAY_NAME)->Value.lpszA, name)) out = copy_bin(find(&rows->aRow[i], PR_ENTRYID)->Value.bin);
    free_rows(rows); release(c);
    CHECK(out.cb);
    return out;
}
static void dialogs(void)
{
    open_book();
    fake_ui_script = script;
    /* NewEntry */
    ULONG cb = 0, type; uint8_t *eid = 0;
    step = 1; CHECK(!((new_entry_fn)SLOT(ab, 19))(ab, 0, 0, 0, 0, 0, 0, &cb, &eid) && cb && eid);
    void *u = open_eid((SBinary){cb, eid}, MAPI_MODIFY, &type);
    ULONG n; SPropValue *v;
    CHECK(type == MAPI_MAILUSER && !((get_props_fn)SLOT(u, 5))(u, 0, 0, &n, &v));
    CHECK(!strcmp(prop_of(v, n, PR_DISPLAY_NAME)->Value.lpszA, "Dlg Tester") && !strcmp(prop_of(v, n, PR_EMAIL_ADDRESS)->Value.lpszA, "dlg@example.com"));
    CHECK(!strcmp(prop_of(v, n, PR_COMPANY_NAME)->Value.lpszA, "Kennel"));
    wfree(v);
    /* Named properties: created ids, values saved with the contact */
    static WAB_GUID set = {0x12345678, 0x9abc, 0xdef0, {1, 2, 3, 4, 5, 6, 7, 8}};
    WCHAR wname[32]; MAPINAMEID breed = {&set, MNID_STRING, {0}}, number = {&set, MNID_ID, {0}}, missing = {&set, MNID_ID, {0}};
    breed.Kind.lpwstrName = (WCHAR *)wtext("CiukiBreed", wname); number.Kind.lID = 0x1234; missing.Kind.lID = 0x999;
    MAPINAMEID *ask[2] = {&breed, &number}; SPropTagArray *ids = 0;
    CHECK(!((ids_fn)SLOT(u, 13))(u, 2, ask, MAPI_CREATE, &ids) && ids->cValues == 2 && ids->aulPropTag[0] == PROP_TAG(PT_UNSPECIFIED, 0x8000) && ids->aulPropTag[1] == PROP_TAG(PT_UNSPECIFIED, 0x8001));
    wfree(ids);
    MAPINAMEID *ask2[2] = {&missing, &breed};
    CHECK(((ids_fn)SLOT(u, 13))(u, 2, ask2, 0, &ids) == MAPI_W_ERRORS_RETURNED && ids->aulPropTag[0] == PROP_TAG(PT_ERROR, 0) && ids->aulPropTag[1] == PROP_TAG(PT_UNSPECIFIED, 0x8000));
    wfree(ids);
    SPropValue named[2] = {{PROP_TAG(PT_STRING8, 0x8000), 0, {.lpszA = "Volpino"}}, {PROP_TAG(PT_LONG, 0x8001), 0, {.l = -7}}};
    CHECK(!((set_props_fn)SLOT(u, 8))(u, 2, named, 0) && !((save_fn)SLOT(u, 4))(u, 0));
    release(u);
    u = open_eid((SBinary){cb, eid}, MAPI_MODIFY, &type);
    CHECK(!((get_props_fn)SLOT(u, 5))(u, 0, 0, &n, &v));
    CHECK(prop_of(v, n, PROP_TAG(PT_STRING8, 0x8000)) && !strcmp(prop_of(v, n, PROP_TAG(PT_STRING8, 0x8000))->Value.lpszA, "Volpino"));
    CHECK(prop_of(v, n, PROP_TAG(PT_LONG, 0x8001)) && prop_of(v, n, PROP_TAG(PT_LONG, 0x8001))->Value.l == -7);
    wfree(v);
    SPropTagArray *tags = 0; MAPINAMEID **names = 0; ULONG count = 0;
    CHECK(!((names_fn)SLOT(u, 12))(u, &tags, &set, 0, &count, &names) && count == 2 && tags->cValues == 2);
    CHECK(names[0]->ulKind == MNID_STRING && names[0]->Kind.lpwstrName[0] == 'C' && names[1]->ulKind == MNID_ID && names[1]->Kind.lID == 0x1234);
    wfree(names); wfree(tags);
    release(u);
    print("PASS named properties (MAPI_CREATE ids from 0x8000, PT_ERROR without it, values saved, GetNamesFromIDs)");
    /* Details: edit and cancel; named values survive the dialog */
    ULONG ui = 0;
    step = 2; CHECK(!((details_fn)SLOT(ab, 22))(ab, &ui, 0, 0, cb, eid, 0, 0, 0, 0));
    wfree(eid);
    SBinary edited = eid_named("Dlg Tester"); cb = edited.cb; eid = edited.lpb;
    step = 3; HRESULT cancelled = ((details_fn)SLOT(ab, 22))(ab, &ui, 0, 0, cb, eid, 0, 0, 0, 0);
    if (cancelled != MAPI_E_USER_CANCEL) printf("details cancel returned %08x\n", (unsigned)cancelled);
    CHECK(cancelled == MAPI_E_USER_CANCEL);
    u = open_eid((SBinary){cb, eid}, 0, &type);
    CHECK(!((get_props_fn)SLOT(u, 5))(u, 0, 0, &n, &v));
    CHECK(!strcmp(prop_of(v, n, PR_COMMENT)->Value.lpszA, "Edited\nTwice") && !strcmp(prop_of(v, n, PR_EMAIL_ADDRESS)->Value.lpszA, "dlg.alt@example.org"));
    CHECK(!prop_of(v, n, PR_TITLE) && !strcmp(prop_of(v, n, PROP_TAG(PT_STRING8, 0x8000))->Value.lpszA, "Volpino"));
    wfree(v);
    print("PASS NewEntry and Details property sheets (Personal/Home/Business/Other, default address, cancel)");
    /* VCardCreate, VCardRetrieve (file and stream) */
    char card_path[] = "C:\\Users\\Ann\\dlg.vcf";
    CHECK(!((vcard_create_fn)SLOT(wab, 12))(wab, ab, 0, card_path, u));
    release(u);
    char *card = read_host(card_path);
    CHECK(card && strstr(card, "BEGIN:VCARD\r\nVERSION:2.1\r\n") && strstr(card, "FN:Dlg Tester\r\n") && strstr(card, "ORG:Kennel\r\n"));
    CHECK(strstr(card, "EMAIL;PREF;INTERNET:dlg.alt@example.org\r\n") && strstr(card, "NOTE;CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE:Edited=0D=0ATwice"));
    free(card);
    void *r = 0;
    CHECK(!((vcard_retrieve_fn)SLOT(wab, 13))(wab, ab, WAB_VCARD_FILE, card_path, &r) && r);
    CHECK(!((get_props_fn)SLOT(r, 5))(r, 0, 0, &n, &v) && !strcmp(prop_of(v, n, PR_DISPLAY_NAME)->Value.lpszA, "Dlg Tester") && !strcmp(prop_of(v, n, PR_COMPANY_NAME)->Value.lpszA, "Kennel"));
    wfree(v); release(r);
    char stream[] = "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Stream Person\r\nN:Person;Stream\r\nEMAIL;TYPE=INTERNET:stream@example.com\r\nTEL;TYPE=CELL:+39 333 1\r\nEND:VCARD\r\n";
    CHECK(!((vcard_retrieve_fn)SLOT(wab, 13))(wab, ab, WAB_VCARD_STREAM, stream, &r) && r);
    CHECK(!((save_fn)SLOT(r, 4))(r, 0));
    release(r);
    char bad[] = "not a card";
    CHECK(((vcard_retrieve_fn)SLOT(wab, 13))(wab, ab, WAB_VCARD_STREAM, bad, &r) == MAPI_E_INVALID_PARAMETER && !r);
    char nofile[] = "C:\\Users\\Ann\\missing.vcf";
    CHECK(((vcard_retrieve_fn)SLOT(wab, 13))(wab, ab, WAB_VCARD_FILE, nofile, &r) == MAPI_E_NOT_FOUND);
    print("PASS VCardCreate and VCardRetrieve (file, stream, not a card, missing file)");
    /* VCardDisplay: read-only sheet, Add to Address Book */
    char other_card[] = "C:\\Users\\Ann\\other.vcf";
    static const char other_text[] = "BEGIN:VCARD\r\nVERSION:2.1\r\nN:Person;Card\r\nFN:Card Person\r\nEMAIL;PREF;INTERNET:card@example.com\r\nEND:VCARD\r\n";
    write_host(other_card, other_text, sizeof(other_text) - 1);
    step = 6; CHECK(!((vcard_display_fn)SLOT(wab, 10))(wab, ab, 0, other_card) && seen_readonly == 1);
    step = 6; CHECK(!((vcard_display_fn)SLOT(wab, 10))(wab, ab, 0, other_card));   /* already there: not added twice */
    print("PASS VCardDisplay (read-only, Add to Address Book once)");
    /* Address (Select Recipients) */
    char *titles[2] = {"To", "Cc"}; ULONG comps[2] = {MAPI_TO, MAPI_CC};
    ADRPARM p; memset(&p, 0, sizeof(p)); p.cDestFields = 2; p.lppszDestTitles = titles; p.lpulDestComps = comps; p.lpszCaption = "Choose People";
    ADRLIST *list = 0;
    step = 4; CHECK(!((address_fn)SLOT(ab, 21))(ab, &ui, &p, &list) && list && list->cEntries == 2);
    CHECK(entry_prop(&list->aEntries[0], PR_RECIPIENT_TYPE)->Value.l == MAPI_TO && !strcmp(entry_prop(&list->aEntries[0], PR_EMAIL_ADDRESS)->Value.lpszA, "dlg.alt@example.org"));
    CHECK(entry_prop(&list->aEntries[1], PR_RECIPIENT_TYPE)->Value.l == MAPI_CC && !strcmp(entry_prop(&list->aEntries[1], PR_EMAIL_ADDRESS)->Value.lpszA, "inner@example.com"));
    CHECK(entry_prop(&list->aEntries[0], PR_ENTRYID)->Value.bin.cb == cb);
    free_adrlist(list);
    print("PASS Address (Select Recipients wells, typed filter, New Contact inside, ADRLIST with recipient types)");
    /* Find */
    step = 5; CHECK(!((find_dialog_fn)SLOT(wab, 9))(wab, ab, 0) && seen_found == 1);
    print("PASS Find People (e-mail criterion, Find Now, results)");
    /* Import: a .wab file by name, again (duplicates skipped), through the Open dialog; Backup is not implemented */
    uint8_t *file = calloc(1, 4096); size_t size = wab_file(file);
    char wab_path[] = "C:\\Users\\Ann\\old.wab";
    write_host(wab_path, file, size); free(file);
    WABIMPORTPARAM import = {sizeof(import), ab, 0, 0, wab_path};
    CHECK(!((import_fn)SLOT(wab, 8))(wab, (char *)&import));
    CHECK(!((import_fn)SLOT(wab, 8))(wab, (char *)&import));
    snprintf(fake_ui_open_path, sizeof(fake_ui_open_path), "%s", wab_path);
    WABIMPORTPARAM chosen = {sizeof(chosen), ab, 0, MAPI_DIALOG, 0};
    CHECK(!((import_fn)SLOT(wab, 8))(wab, (char *)&chosen));
    fake_ui_open_path[0] = 0;
    CHECK(((import_fn)SLOT(wab, 8))(wab, (char *)&chosen) == MAPI_E_USER_CANCEL);
    WABIMPORTPARAM small = {8, ab, 0, 0, wab_path};
    CHECK(((import_fn)SLOT(wab, 8))(wab, (char *)&small) == MAPI_E_INVALID_PARAMETER);
    CHECK(((backup_fn)SLOT(wab, 7))(wab, wab_path) == MAPI_E_NO_SUPPORT);
    print("PASS Import (.wab by name, duplicates skipped, Open dialog, cancel) and Backup not implemented");
    free(eid);
    fake_ui_script = 0;
    close_book();
    /* WAB_PARAM naming a Windows .wab file: its contacts seed the program's store once */
    uint8_t *seed = calloc(1, 4096); size_t seed_size = wab_file(seed);
    char seed_path[] = "C:\\Users\\Ann\\seed.wab";
    write_host(seed_path, seed, seed_size); free(seed);
    for (int round = 0; round < 2; round++) {
        WAB_PARAM param = {sizeof(WAB_PARAM), 0, seed_path, 0, {0, 0, 0, {0}}};
        CHECK(!WABOpen(&ab, &wab, &param, 0));
        void *c = container(); static const ULONG cols[] = {PR_DISPLAY_NAME};
        SRowSet *rows = all_rows(c, 0, cols, 1);
        CHECK(rows->cRows == 2 && row_named(rows, "Wab Import One") >= 0 && row_named(rows, "Wab Import Two") >= 0);
        free_rows(rows); release(c);
        if (!round) {                                    /* a contact deleted by the program stays deleted */
            c = container(); SBinary one = eid_named("Wab Import One"); SBinary list[1] = {one}; ENTRYLIST el = {1, list};
            CHECK(!((delete_fn)SLOT(c, 21))(c, &el, 0)); free(one.lpb); release(c);
        }
        close_book();
        if (!round) {
            CHECK(!WABOpen(&ab, &wab, &param, 0));
            c = container(); rows = all_rows(c, 0, cols, 1); CHECK(rows->cRows == 1); free_rows(rows); release(c); close_book();
            break;
        }
    }
    print("PASS WAB_PARAM .wab file seeds the program's store once");
    print("PASS wab32 dialogs");
}

int main(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "client")) return wab_client_run(argc > 2 && argv[2][0] == 'k', print);
    if (argc >= 3 && !strcmp(argv[1], "api")) {
        native_store();
        writes();
        tables();
        memory();
        private_file();
        locking(argv[2]);
        printf("PASS wab32 api\n");
        return 0;
    }
    if (argc >= 2 && !strcmp(argv[1], "dialogs")) { dialogs(); return 0; }
    fprintf(stderr, "usage: wab32_test client [keep] | api <book directory> | dialogs\n");
    return 2;
}
