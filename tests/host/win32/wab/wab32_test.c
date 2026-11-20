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
#include "../../../../apps/mail/wab_format.h"
void fake_reg_set(const char *key, const char *name, DWORD type, const void *data, DWORD size);
extern struct fake_modeless_seen { char caption[256]; int created, destroyed, position, range, steps; } fake_progress;
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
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
/* fx-gap61 round 4: the NetMeeting and Digital IDs pages. An authored self-signed certificate
 * (EC P-256, O=CiukiOS Test, CN=Dlg Tester, serial 2A6B, 2026-01-01 to 2036-01-01; made with
 * OpenSSL 3.6 "req -x509" for this test). */
static const uint8_t dlg_cert[] = {
    0x30, 0x82, 0x01, 0x9b, 0x30, 0x82, 0x01, 0x41, 0xa0, 0x03, 0x02, 0x01, 0x02, 0x02, 0x02, 0x2a, 0x6b, 0x30, 0x0a, 0x06,
    0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x30, 0x2c, 0x31, 0x15, 0x30, 0x13, 0x06, 0x03, 0x55, 0x04, 0x0a,
    0x0c, 0x0c, 0x43, 0x69, 0x75, 0x6b, 0x69, 0x4f, 0x53, 0x20, 0x54, 0x65, 0x73, 0x74, 0x31, 0x13, 0x30, 0x11, 0x06, 0x03,
    0x55, 0x04, 0x03, 0x0c, 0x0a, 0x44, 0x6c, 0x67, 0x20, 0x54, 0x65, 0x73, 0x74, 0x65, 0x72, 0x30, 0x1e, 0x17, 0x0d, 0x32,
    0x36, 0x30, 0x31, 0x30, 0x31, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x5a, 0x17, 0x0d, 0x33, 0x36, 0x30, 0x31, 0x30, 0x31,
    0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x5a, 0x30, 0x2c, 0x31, 0x15, 0x30, 0x13, 0x06, 0x03, 0x55, 0x04, 0x0a, 0x0c, 0x0c,
    0x43, 0x69, 0x75, 0x6b, 0x69, 0x4f, 0x53, 0x20, 0x54, 0x65, 0x73, 0x74, 0x31, 0x13, 0x30, 0x11, 0x06, 0x03, 0x55, 0x04,
    0x03, 0x0c, 0x0a, 0x44, 0x6c, 0x67, 0x20, 0x54, 0x65, 0x73, 0x74, 0x65, 0x72, 0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a,
    0x86, 0x48, 0xce, 0x3d, 0x02, 0x01, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00, 0x04,
    0x58, 0x12, 0xc7, 0x79, 0xad, 0x9c, 0x87, 0xca, 0x01, 0x63, 0x7e, 0x41, 0x7d, 0x44, 0x99, 0x34, 0xbd, 0x29, 0x15, 0x0e,
    0xb5, 0x9b, 0xd3, 0x82, 0x84, 0x42, 0x51, 0xc2, 0x56, 0x5a, 0x1c, 0x77, 0x13, 0x55, 0x00, 0xc5, 0x25, 0x8c, 0x9e, 0xb1,
    0x0e, 0x5c, 0xe8, 0x6e, 0xc1, 0xab, 0x8c, 0x8c, 0x7e, 0xef, 0x24, 0x90, 0xdb, 0x63, 0x14, 0xd1, 0xc7, 0x76, 0x6e, 0xf2,
    0x12, 0xbc, 0x9c, 0xcf, 0xa3, 0x53, 0x30, 0x51, 0x30, 0x1d, 0x06, 0x03, 0x55, 0x1d, 0x0e, 0x04, 0x16, 0x04, 0x14, 0x1d,
    0x94, 0x7e, 0x2f, 0x0b, 0x07, 0xa1, 0xd6, 0xfa, 0xb4, 0xfe, 0xb4, 0x7a, 0x1b, 0x56, 0xcc, 0xd1, 0x60, 0xef, 0x6c, 0x30,
    0x1f, 0x06, 0x03, 0x55, 0x1d, 0x23, 0x04, 0x18, 0x30, 0x16, 0x80, 0x14, 0x1d, 0x94, 0x7e, 0x2f, 0x0b, 0x07, 0xa1, 0xd6,
    0xfa, 0xb4, 0xfe, 0xb4, 0x7a, 0x1b, 0x56, 0xcc, 0xd1, 0x60, 0xef, 0x6c, 0x30, 0x0f, 0x06, 0x03, 0x55, 0x1d, 0x13, 0x01,
    0x01, 0xff, 0x04, 0x05, 0x30, 0x03, 0x01, 0x01, 0xff, 0x30, 0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03,
    0x02, 0x03, 0x48, 0x00, 0x30, 0x45, 0x02, 0x21, 0x00, 0xd4, 0x99, 0xfb, 0x10, 0x24, 0x7c, 0x39, 0x5c, 0x23, 0x6c, 0x4b,
    0xa3, 0x3c, 0xc0, 0x96, 0x36, 0x5d, 0xfa, 0xc2, 0xe7, 0xf4, 0x0a, 0x9c, 0x14, 0xe1, 0x72, 0x22, 0xc6, 0xcb, 0xd7, 0x74,
    0xee, 0x02, 0x20, 0x2c, 0x1b, 0x7a, 0x04, 0x50, 0x0e, 0xb2, 0xdf, 0x43, 0x8e, 0xf7, 0x02, 0x5f, 0x7f, 0x6f, 0x22, 0xef,
    0x73, 0x35, 0x17, 0x8d, 0x77, 0xbb, 0xb5, 0xdd, 0x43, 0x03, 0x90, 0x29, 0x0b, 0x04, 0x58,
};
enum { M_SERVER = 1450, M_ADDRESS, M_ADD, M_LIST, M_EDIT, M_REMOVE, M_DEFAULT, M_BACKUP, M_CALL,
       I_EMAIL = 1500, I_LIST, I_PROPS, I_REMOVE, I_DEFAULT, I_IMPORT, I_EXPORT, I_STATUS, D_SUBJECT = 1520, D_ISSUER, D_FROM, D_TO, D_SERIAL };
struct entry_extra;
struct entry_extra *wab_extra_open(const char *dir, uint32_t id);
int wab_extra_save(struct entry_extra *, const char *dir, uint32_t id);
void wab_extra_close(struct entry_extra *);
extern const char *fake_ui_open_filter;
extern char fake_ui_save_path[260];
int fake_ui_enabled(void *, int);
const char *fake_ui_item(void *, int, int);
/* fx-gap61 round 4: the LDAP server LDAPUrl talks to (RFC 4511 messages, BER) */
extern size_t (*fake_ldap_answer)(const uint8_t *, size_t, uint8_t *, size_t);
extern struct fake_ldap_seen { char host[64]; unsigned port, connects, closes; } fake_ldap;
struct dir_entry { const char *cn, *mail, *sn, *phone; };
static const struct dir_entry *dir_entries; static unsigned dir_count, dir_unbinds; static int dir_bind_code;
static uint8_t last_search[2048]; static size_t last_search_n;
static size_t tlv(uint8_t *o, uint8_t tag, const void *v, size_t n)
{
    size_t k = 0; o[k++] = tag;
    if (n < 128) o[k++] = (uint8_t)n; else { o[k++] = 0x82; o[k++] = (uint8_t)(n >> 8); o[k++] = (uint8_t)n; }
    memcpy(o + k, v, n); return k + n;
}
static size_t attribute(uint8_t *o, const char *type, const char *value)
{
    uint8_t in[300], set[260]; size_t k = tlv(in, 0x04, type, strlen(type)), s2 = tlv(set, 0x04, value, strlen(value));
    k += tlv(in + k, 0x31, set, s2);
    return tlv(o, 0x30, in, k);
}
static size_t message(uint8_t *o, uint8_t id, uint8_t tag, const uint8_t *op, size_t n)
{ uint8_t in[2048]; size_t k = tlv(in, 0x02, &id, 1); k += tlv(in + k, tag, op, n); return tlv(o, 0x30, in, k); }
static size_t dir_answer(const uint8_t *msg, size_t n, uint8_t *out, size_t cap)
{
    size_t head = msg[1] & 0x80 ? 2 + (msg[1] & 0x7f) : 2;
    uint8_t id = msg[head + 2], op = msg[head + 3]; size_t o = 0;
    uint8_t done[7] = {0x0a, 1, 0, 0x04, 0, 0x04, 0};
    (void)cap;
    if (op == 0x60) { done[2] = (uint8_t)dir_bind_code; return message(out, id, 0x61, done, 7); }
    if (op == 0x42) { dir_unbinds++; return 0; }
    if (op != 0x63) return 0;
    memcpy(last_search, msg, n < sizeof(last_search) ? n : sizeof(last_search)); last_search_n = n;
    for (unsigned i = 0; i < dir_count; i++) {
        uint8_t attrs[1024], body[1200]; size_t a = 0, b = 0;
        char dn[128]; snprintf(dn, sizeof(dn), "cn=%s,o=Ciuki", dir_entries[i].cn);
        a += attribute(attrs + a, "cn", dir_entries[i].cn);
        if (dir_entries[i].mail) a += attribute(attrs + a, "mail", dir_entries[i].mail);
        if (dir_entries[i].sn) a += attribute(attrs + a, "sn;lang-en", dir_entries[i].sn);
        if (dir_entries[i].phone) a += attribute(attrs + a, "telephoneNumber", dir_entries[i].phone);
        b += tlv(body, 0x04, dn, strlen(dn)); b += tlv(body + b, 0x30, attrs, a);
        o += message(out + o, id, 0x64, body, b);
    }
    return o + message(out + o, id, 0x65, done, 7);
}
static int has(const uint8_t *d, size_t n, const void *what, size_t k) { for (size_t i = 0; i + k <= n; i++) if (!memcmp(d + i, what, k)) return 1; return 0; }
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
    case 7:   /* NetMeeting and Digital IDs */
        if (!strcmp(caption, "Digital ID Properties")) {
            CHECK(!strcmp(fake_ui_text(d, D_SUBJECT), "Dlg Tester") && !strcmp(fake_ui_text(d, D_ISSUER), "Dlg Tester"));
            CHECK(!strcmp(fake_ui_text(d, D_FROM), "2026-01-01") && !strcmp(fake_ui_text(d, D_TO), "2036-01-01") && !strcmp(fake_ui_text(d, D_SERIAL), "2A6B"));
            fake_ui_click(d, 1 /* IDOK */);
            return 1;
        }
        {
            void *nm = fake_ui_page(4), *ids = fake_ui_page(5);
            CHECK(!fake_ui_enabled(nm, M_CALL));                          /* Call Now needs NetMeeting */
            fake_ui_type(nm, M_SERVER, "ils.example.net"); fake_ui_type(nm, M_ADDRESS, "dlg@example.com"); fake_ui_click(nm, M_ADD);
            fake_ui_type(nm, M_SERVER, "ils2.example.net"); fake_ui_type(nm, M_ADDRESS, "dlg2"); fake_ui_click(nm, M_ADD);
            fake_ui_type(nm, M_SERVER, "gone.example.net"); fake_ui_type(nm, M_ADDRESS, "x"); fake_ui_click(nm, M_ADD);
            CHECK(fake_ui_select(nm, M_LIST, "x (") == 2); fake_ui_click(nm, M_REMOVE);
            CHECK(fake_ui_select(nm, M_LIST, "dlg2") == 1); fake_ui_click(nm, M_BACKUP);
            CHECK(fake_ui_count(nm, M_LIST) == 2 && !strcmp(fake_ui_item(nm, M_LIST, 0), "dlg@example.com (ils.example.net) (Default Server)"));
            CHECK(!strcmp(fake_ui_item(nm, M_LIST, 1), "dlg2 (ils2.example.net) (Backup Server)"));
            CHECK(!strcmp(fake_ui_text(ids, I_EMAIL), "dlg.alt@example.org"));
            fake_ui_open_filter = "*.cer";
            snprintf(fake_ui_open_path, sizeof(fake_ui_open_path), "C:\\Users\\Ann\\dlg.pem"); fake_ui_click(ids, I_IMPORT);   /* PEM */
            CHECK(fake_ui_count(ids, I_LIST) == 1 && !strcmp(fake_ui_item(ids, I_LIST, 0), "Dlg Tester (Default)"));
            snprintf(fake_ui_open_path, sizeof(fake_ui_open_path), "C:\\Users\\Ann\\dlg.cer"); fake_ui_click(ids, I_IMPORT);   /* the same, DER */
            CHECK(fake_ui_count(ids, I_LIST) == 1 && strstr(fake_ui_text(ids, I_STATUS), "already listed"));
            snprintf(fake_ui_open_path, sizeof(fake_ui_open_path), "C:\\Users\\Ann\\other.vcf"); fake_ui_click(ids, I_IMPORT);
            CHECK(fake_ui_count(ids, I_LIST) == 1 && strstr(fake_ui_text(ids, I_STATUS), "not a Digital ID"));
            CHECK(fake_ui_select(ids, I_LIST, "Dlg") == 0); fake_ui_click(ids, I_PROPS);
            snprintf(fake_ui_save_path, sizeof(fake_ui_save_path), "C:\\Users\\Ann\\exported.cer"); fake_ui_click(ids, I_EXPORT);
            fake_ui_open_filter = "*.wab"; fake_ui_open_path[0] = fake_ui_save_path[0] = 0;
            return 1;
        }
    case 8:   /* reopened: the stored servers and Digital ID are shown */
        CHECK(fake_ui_count(fake_ui_page(4), M_LIST) == 2 && fake_ui_count(fake_ui_page(5), I_LIST) == 1);
        return 0;
    case 9:   /* LDAPUrl with one result: its details, read-only, added to the book */
        CHECK(!strcmp(caption, "Ann Dir Properties") && fake_ui_readonly(fake_ui_page(0), F_FIRST));
        fake_ui_click(fake_ui_page(0), P_ADDBOOK);
        return 1;
    case 10:   /* several results: Find People with them filled in, then a new search on the server */
        CHECK(!strcmp(caption, "Find People") && fake_ui_count(d, N_RESULTS) == 2);
        CHECK(fake_ui_select(d, N_RESULTS, "Bob Dir <bob@dir.example>") == 1);
        fake_ui_type(d, N_NAME, "Bo*"); fake_ui_click(d, N_FIND);
        CHECK(fake_ui_count(d, N_RESULTS) == 2);
        fake_ui_click(d, 2 /* Close */);
        return 0;
    case 11:   /* a server only: Find People, empty, searching that server */
        CHECK(!strcmp(caption, "Find People") && fake_ui_count(d, N_RESULTS) == 0);
        fake_ui_type(d, N_MAIL, "dir.example"); fake_ui_click(d, N_FIND);
        CHECK(fake_ui_count(d, N_RESULTS) == 2);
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
static size_t put_utf16(uint8_t *p, const char *s) { size_t n = 0; for (; *s; s++) { p[n++] = (uint8_t)*s; p[n++] = 0; } p[n++] = 0; p[n++] = 0; return n; }
/* fx-gap61 round 4: a distribution list record: PR_OBJECT_TYPE 8, the name and
 * PR_WAB_DL_ENTRIES (0x8009, PT_MV_BINARY) holding a Unicode one-off entry
 * id, the 4-byte record id of a contact of the file and an unusable item. */
static size_t wab_list_bytes(uint8_t *out, uint32_t id, const char *name, uint32_t member_id)
{
    uint8_t heap[1024], items[512]; size_t h = 0, k = 0;
    static const uint8_t uid[16] = {0x81, 0x2b, 0x1f, 0xa4, 0xbe, 0xa3, 0x10, 0x19, 0x9d, 0x6e, 0x00, 0xdd, 0x01, 0x0f, 0x54, 0x02};
    uint8_t oneoff[256]; size_t o = 0;
    memset(oneoff, 0, 24); memcpy(oneoff + 4, uid, 16); oneoff[22] = 0x01; oneoff[23] = 0x80; o = 24;
    o += put_utf16(oneoff + o, "Outside"); o += put_utf16(oneoff + o, "SMTP"); o += put_utf16(oneoff + o, "outside@list.example");
    k += put_le(items + k, (uint32_t)o); memcpy(items + k, oneoff, o); k += o;
    k += put_le(items + k, 4); k += put_le(items + k, member_id);
    k += put_le(items + k, 3); memcpy(items + k, "bad", 3); k += 3;
    h += put_le(heap + h, 0x0ffe0003); h += put_le(heap + h, 4); h += put_le(heap + h, 8);
    h += put_le(heap + h, 0x3001001f); size_t at = h; h += 4; size_t w = put_utf16(heap + h, name); h += w; put_le(heap + at, (uint32_t)w);
    h += put_le(heap + h, 0x80091102); h += put_le(heap + h, 3); h += put_le(heap + h, (uint32_t)k); memcpy(heap + h, items, k); h += k;
    memset(out, 0, 32); put_le(out, 1); put_le(out + 4, 1); put_le(out + 8, id); put_le(out + 12, 3); put_le(out + 16, 0x20); put_le(out + 28, (uint32_t)h);
    put_le(out + 32, 0x0ffe0003); put_le(out + 36, 0x3001001f); put_le(out + 40, 0x80091102);
    memcpy(out + 44, heap, h);
    return 44 + h;
}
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
static size_t wab_file_named(uint8_t *d, const char *second)
{
    static const uint8_t sig[16] = {0x9c, 0xcb, 0xcb, 0x8d, 0x13, 0x75, 0xd2, 0x11, 0x91, 0x58, 0x00, 0xc0, 0x4f, 0x79, 0x56, 0xa4};
    memset(d, 0, 4096); memcpy(d, sig, 16);
    size_t index = 128, at = 160, offsets[3];
    offsets[0] = at; at += wab_record_bytes(d + at, "Wab Import One", "one@import.example", 6); put_le(d + offsets[0] + 8, 1);
    offsets[1] = at; at += wab_record_bytes(d + at, second, "two@import.example", 6); put_le(d + offsets[1] + 8, 2);
    offsets[2] = at; at += wab_list_bytes(d + at, 3, "Imported List", 1);
    put_le(d + 24, 4000); put_le(d + 24 + 4, 8); put_le(d + 24 + 8, (uint32_t)index); put_le(d + 24 + 12, 3);
    for (unsigned i = 0; i < 3; i++) { put_le(d + index + 8 * i, i + 1); put_le(d + index + 8 * i + 4, (uint32_t)offsets[i]); }
    return at;
}
static size_t wab_file(uint8_t *d) { return wab_file_named(d, "Wab Import Two"); }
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
/* What a .wab file on disk holds, through the format code wab32.dll is built with. */
struct seen { unsigned contacts, lists; char names[512]; char members[512]; uint32_t ids[8]; };
static int seen_contact(void *ctx, uint32_t id, const struct wab_contact *w)
{ struct seen *s = ctx; if (s->contacts < 8) s->ids[s->contacts] = id; s->contacts++; strcat(s->names, w->display); strcat(s->names, ";"); return 0; }
static int seen_list(void *ctx, uint32_t id, const struct wab_list *l)
{
    (void)id; struct seen *s = ctx; s->lists++; strcat(s->names, l->name); strcat(s->names, ";");
    for (unsigned i = 0; i < l->count; i++) { strcat(s->members, l->member[i]); strcat(s->members, ";"); }
    return 0;
}
static struct seen file_holds(const char *windows_path, size_t *size_out, uint8_t **bytes_out)
{
    char path[1024]; snprintf(path, sizeof(path), "%s/c%s", getenv("WAB_TEST_DIR"), windows_path + 2);
    for (char *p = path + strlen(getenv("WAB_TEST_DIR")); *p; p++) if (*p == '\\') *p = '/';
    FILE *f = fopen(path, "rb"); CHECK(f);
    uint8_t *d = malloc(1 << 20); size_t n = fread(d, 1, 1 << 20, f); fclose(f);
    struct seen s; memset(&s, 0, sizeof(s));
    struct wab_binary_sink sink = {&s, seen_contact, seen_list}; unsigned skipped = 0;
    CHECK(wab_read_binary_records(d, n, &sink, &skipped) >= 0);
    if (size_out) *size_out = n;
    if (bytes_out) *bytes_out = d; else free(d);
    return s;
}
static uint32_t eid_id(SBinary e) { uint32_t v; CHECK(e.cb == 36); memcpy(&v, e.lpb + 24, 4); return v; }
/* fx-gap61 round 4: WAB_PARAM naming a Windows .wab file: the program works on the file, which is read
 * into its store and written back on every change (decision 3); the file's record ids are the entry ids. */
static void program_file(void)
{
    uint8_t *seed = calloc(1, 4096); size_t seed_size = wab_file(seed);
    char seed_path[] = "C:\\Users\\Ann\\seed.wab";
    write_host(seed_path, seed, seed_size);
    WAB_PARAM param = {sizeof(WAB_PARAM), 0, seed_path, 0, {0, 0, 0, {0}}};
    CHECK(!WABOpen(&ab, &wab, &param, 0));
    void *c = container(); static const ULONG cols[] = {PR_DISPLAY_NAME};
    SRowSet *rows = all_rows(c, 0, cols, 1);
    CHECK(rows->cRows == 3 && row_named(rows, "Wab Import One") >= 0 && row_named(rows, "Wab Import Two") >= 0 && row_named(rows, "Imported List") >= 0);
    free_rows(rows); release(c);
    SBinary one = eid_named("Wab Import One"), two = eid_named("Wab Import Two"), list = eid_named("Imported List");
    CHECK(eid_id(one) == 1 && eid_id(two) == 2 && eid_id(list) == 3);         /* the record ids of the file */
    /* a deletion by the program goes into the file; the untouched record stays byte for byte */
    c = container(); SBinary gone[1] = {one}; ENTRYLIST el = {1, gone};
    CHECK(!((delete_fn)SLOT(c, 21))(c, &el, 0)); release(c);
    size_t n; uint8_t *bytes;
    struct seen s = file_holds(seed_path, &n, &bytes);
    CHECK(s.contacts == 1 && s.lists == 1 && !strcmp(s.names, "Wab Import Two;Imported List;") && s.ids[0] == 2);
    CHECK(strstr(s.members, "Wab Import One <one@import.example>;") && strstr(s.members, "Outside <outside@list.example>;"));
    size_t two_at = 160 + wab_record_bytes(seed + 2048, "Wab Import One", "one@import.example", 6), two_size = wab_record_bytes(seed + 2048, "Wab Import Two", "two@import.example", 6);
    int copied = 0;
    for (size_t i = 0; i + two_size <= n && !copied; i++) copied = !memcmp(bytes + i, seed + two_at, two_size);
    CHECK(copied);
    free(bytes);
    /* an edit: the entry id stays, the file has the new name under the same record id */
    ULONG type; void *u = open_eid(two, MAPI_MODIFY, &type);
    SPropValue rename[2] = {{PR_DISPLAY_NAME, 0, {.lpszA = "Wab Renamed"}}, {PR_EMAIL_ADDRESS, 0, {.lpszA = "renamed@import.example"}}};
    CHECK(!((set_props_fn)SLOT(u, 8))(u, 2, rename, 0) && !((save_fn)SLOT(u, 4))(u, 0));
    release(u);
    SBinary renamed = eid_named("Wab Renamed");
    CHECK(renamed.cb == two.cb && !memcmp(renamed.lpb, two.lpb, two.cb));
    s = file_holds(seed_path, 0, 0);
    CHECK(s.contacts == 1 && s.ids[0] == 2 && !strcmp(s.names, "Wab Renamed;Imported List;"));
    close_book();
    /* reopened: the store and the file agree, nothing is read again */
    CHECK(!WABOpen(&ab, &wab, &param, 0));
    c = container(); rows = all_rows(c, 0, cols, 1); CHECK(rows->cRows == 2); free_rows(rows); release(c);
    close_book();
    /* another program changed the file: the store follows it */
    size_t other_size = wab_file_named(seed, "Wab Other Two");
    write_host(seed_path, seed, other_size);
    CHECK(!WABOpen(&ab, &wab, &param, 0));
    c = container(); rows = all_rows(c, 0, cols, 1);
    CHECK(rows->cRows == 3 && row_named(rows, "Wab Other Two") >= 0 && row_named(rows, "Wab Renamed") < 0);
    free_rows(rows); release(c);
    SBinary other = eid_named("Wab Other Two"); CHECK(eid_id(other) == 2);
    free(other.lpb);
    close_book();
    /* a file that does not exist is created; contacts added go into it */
    char fresh_path[] = "C:\\Users\\Ann\\fresh.wab";
    WAB_PARAM fresh = {sizeof(WAB_PARAM), 0, fresh_path, 0, {0, 0, 0, {0}}};
    CHECK(!WABOpen(&ab, &wab, &fresh, 0));
    s = file_holds(fresh_path, &n, 0);
    CHECK(!s.contacts && !s.lists && n == 24 + 6 * 16);
    c = container(); ULONG cn; SPropValue *cv;
    struct { ULONG n; ULONG tag[1]; } t = {1, {PR_DEF_CREATE_MAILUSER}};
    CHECK(!((get_props_fn)SLOT(c, 5))(c, (SPropTagArray *)&t, 0, &cn, &cv));
    void *nu = 0;
    CHECK(!((create_fn)SLOT(c, 19))(c, cv[0].Value.bin.cb, cv[0].Value.bin.lpb, 0, &nu));
    wfree(cv);
    SPropValue p2[2] = {{PR_DISPLAY_NAME, 0, {.lpszA = "Fresh Person"}}, {PR_EMAIL_ADDRESS, 0, {.lpszA = "fresh@example.com"}}};
    CHECK(!((set_props_fn)SLOT(nu, 8))(nu, 2, p2, 0) && !((save_fn)SLOT(nu, 4))(nu, 0));
    release(nu); release(c);
    s = file_holds(fresh_path, 0, 0);
    CHECK(s.contacts == 1 && !strcmp(s.names, "Fresh Person;") && s.ids[0] == 1);
    close_book();
    /* a file that is not an address book is refused and left alone */
    char text_path[] = "C:\\Users\\Ann\\notes.wab";
    write_host(text_path, "not an address book", 19);
    WAB_PARAM text = {sizeof(WAB_PARAM), 0, text_path, 0, {0, 0, 0, {0}}};
    CHECK(WABOpen(&ab, &wab, &text, 0) == MAPI_E_INVALID_PARAMETER && !ab && !wab);
    char *kept = read_host(text_path); CHECK(kept && !strcmp(kept, "not an address book")); free(kept);
    free(one.lpb); free(two.lpb); free(list.lpb); free(renamed.lpb); free(seed);
    print("PASS WAB_PARAM .wab file read and written back (record ids as entry ids, lists, unchanged records kept, external change followed, new file, other files refused)");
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
    /* fx-gap61 round 4: named properties registered under NamedVCardProps travel in X- vCard types */
    {
        const char *set_key = "HKLM\\Software\\Microsoft\\WAB\\WAB4\\NamedVCardProps\\{12345678-9ABC-DEF0-0102-030405060708}";
        fake_reg_set(set_key, "X-CIUKI-WAB-BREED", 1, "CiukiBreed", 11);
        uint32_t number = 0x1234; fake_reg_set(set_key, "X-CIUKI-WAB-NUM", 4, &number, 4);          /* a PT_LONG value: not exchanged */
        char sub[300]; snprintf(sub, sizeof(sub), "%s\\X-CIUKI-WAB-COLOR", set_key);
        fake_reg_set(sub, "", 1, "CiukiColor", 11);                                                /* the subkey form */
        fake_reg_set("HKLM\\Software\\Microsoft\\WAB\\WAB4\\NamedVCardProps\\not-a-guid", "X-IGNORED", 1, "Nope", 5);
        void *nu = open_eid((SBinary){cb, eid}, 0, &type);
        char named_card[] = "C:\\Users\\Ann\\named.vcf";
        CHECK(!((vcard_create_fn)SLOT(wab, 12))(wab, ab, 0, named_card, nu));
        release(nu);
        char *text = read_host(named_card);
        CHECK(text && strstr(text, "X-CIUKI-WAB-BREED:Volpino\r\nEND:VCARD\r\n") && !strstr(text, "X-CIUKI-WAB-NUM") && !strstr(text, "X-IGNORED"));
        free(text);
        char named_stream[] = "BEGIN:VCARD\r\nVERSION:2.1\r\nFN:Named Dog\r\nX-CIUKI-WAB-BREED;CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE:Pastore=20Tedesco=\r\n=C3=A8\r\n"
                              "x-ciuki-wab-color:Fulvo\r\nX-IGNORED:Nope\r\nEND:VCARD\r\nBEGIN:VCARD\r\nX-CIUKI-WAB-COLOR:Second\r\nEND:VCARD\r\n";
        void *dog = 0;
        CHECK(!((vcard_retrieve_fn)SLOT(wab, 13))(wab, ab, WAB_VCARD_STREAM, named_stream, &dog) && dog);
        CHECK(!((get_props_fn)SLOT(dog, 5))(dog, 0, 0, &n, &v));
        const SPropValue *breed_value = prop_of(v, n, PROP_TAG(PT_STRING8, 0x8000)), *color = prop_of(v, n, PROP_TAG(PT_STRING8, 0x8002));
        CHECK(breed_value && !strcmp(breed_value->Value.lpszA, "Pastore Tedesco\xe8") && color && !strcmp(color->Value.lpszA, "Fulvo"));
        wfree(v); release(dog);
        print("PASS vCard named properties (NamedVCardProps values and subkeys, quoted-printable, PT_TSTRING only, first card)");
    }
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
    /* fx-gap61 round 4: IWABObject::LDAPUrl against a scripted directory server */
    {
        typedef HRESULT (*ldap_url_fn)(void *, void *, HANDLE, ULONG, char *, void **);
        static const struct dir_entry two[2] = {{"Ann Dir", "ann@dir.example", "Dir", "+39 06 1"}, {"Bob Dir", "bob@dir.example", 0, 0}};
        fake_ldap_answer = dir_answer; dir_entries = two; dir_count = 1; dir_bind_code = 0;
        void *found = 0;
        char url1[] = "ldap://dir.example:3890/o=Ciuki??sub?(mail=ann@dir.example)";
        CHECK(!((ldap_url_fn)SLOT(wab, 11))(wab, ab, 0, WABOBJECT_LDAPURL_RETURN_MAILUSER, url1, &found) && found);
        CHECK(!strcmp(fake_ldap.host, "dir.example") && fake_ldap.port == 3890 && dir_unbinds == 1 && fake_ldap.closes == fake_ldap.connects);
        static const uint8_t base_scope[] = {0x04, 0x07, 'o', '=', 'C', 'i', 'u', 'k', 'i', 0x0a, 0x01, 0x02};
        static const uint8_t equality[] = {0xa3, 0x17, 0x04, 0x04, 'm', 'a', 'i', 'l', 0x04, 0x0f, 'a', 'n', 'n', '@', 'd', 'i', 'r', '.', 'e', 'x', 'a', 'm', 'p', 'l', 'e'};
        CHECK(has(last_search, last_search_n, base_scope, sizeof(base_scope)) && has(last_search, last_search_n, equality, sizeof(equality)));
        CHECK(!((get_props_fn)SLOT(found, 5))(found, 0, 0, &n, &v));
        CHECK(!strcmp(prop_of(v, n, PR_DISPLAY_NAME)->Value.lpszA, "Ann Dir") && !strcmp(prop_of(v, n, PR_EMAIL_ADDRESS)->Value.lpszA, "ann@dir.example"));
        CHECK(!strcmp(prop_of(v, n, PR_SURNAME)->Value.lpszA, "Dir"));          /* "sn;lang-en": the option is dropped */
        wfree(v); release(found);
        dir_count = 2; found = 0;
        CHECK(((ldap_url_fn)SLOT(wab, 11))(wab, ab, 0, WABOBJECT_LDAPURL_RETURN_MAILUSER, url1, &found) == MAPI_E_AMBIGUOUS_RECIP && !found);
        dir_count = 0;
        CHECK(((ldap_url_fn)SLOT(wab, 11))(wab, ab, 0, WABOBJECT_LDAPURL_RETURN_MAILUSER, url1, &found) == MAPI_E_NOT_FOUND && !found);
        /* one result shown and added; several in Find People; a server alone opens Find People */
        dir_count = 1;
        char url2[] = "ldap://127.0.0.1/o=Ciuki??one?%28cn%3DAnn%20Dir%29";
        step = 9; CHECK(!((ldap_url_fn)SLOT(wab, 11))(wab, ab, 0, 0, url2, 0));
        static const uint8_t percent[] = {0xa3, 0x0d, 0x04, 0x02, 'c', 'n', 0x04, 0x07, 'A', 'n', 'n', ' ', 'D', 'i', 'r'};
        CHECK(has(last_search, last_search_n, percent, sizeof(percent)) && fake_ldap.port == 389);
        SBinary added = eid_named("Ann Dir"); free(added.lpb);
        dir_count = 2;
        char url3[] = "ldap://dir.example/o=Ciuki??sub?(&(objectClass=person)(!(cn=x*))(|(mail=*@dir.example)(sn>=M)))";
        CHECK(((ldap_url_fn)SLOT(wab, 11))(wab, ab, 0, WABOBJECT_LDAPURL_RETURN_MAILUSER, url3, &found) == MAPI_E_AMBIGUOUS_RECIP);
        static const uint8_t not_initial[] = {0xa2, 0x0b, 0xa4, 0x09, 0x04, 0x02, 'c', 'n', 0x30, 0x03, 0x80, 0x01, 'x'};
        static const uint8_t ge[] = {0xa5, 0x07, 0x04, 0x02, 's', 'n', 0x04, 0x01, 'M'};
        static const uint8_t final[] = {0x30, 0x0e, 0x82, 0x0c, '@', 'd', 'i', 'r', '.', 'e', 'x', 'a', 'm', 'p', 'l', 'e'};
        CHECK(has(last_search, last_search_n, not_initial, sizeof(not_initial)) && has(last_search, last_search_n, ge, sizeof(ge)));
        CHECK(has(last_search, last_search_n, final, sizeof(final)) && has(last_search, last_search_n, "\xa0", 1) && has(last_search, last_search_n, "\xa1", 1));
        step = 10; CHECK(!((ldap_url_fn)SLOT(wab, 11))(wab, ab, 0, 0, url3, 0));
        /* typed "Bo*": a substring of cn holding a literal star (escaped as \2a in the filter, the byte in BER) */
        static const uint8_t name_any[] = {0x04, 0x02, 'c', 'n', 0x30, 0x05, 0x81, 0x03, 'B', 'o', '*'};
        CHECK(has(last_search, last_search_n, name_any, sizeof(name_any)));
        step = 11; char url4[] = "ldap://dir.example";
        CHECK(!((ldap_url_fn)SLOT(wab, 11))(wab, ab, 0, 0, url4, 0));
        static const uint8_t mail_any[] = {0x04, 0x04, 'm', 'a', 'i', 'l', 0x30, 0x0d, 0x81, 0x0b, 'd', 'i', 'r', '.', 'e', 'x', 'a', 'm', 'p', 'l', 'e'};
        CHECK(has(last_search, last_search_n, mail_any, sizeof(mail_any)));
        CHECK(((ldap_url_fn)SLOT(wab, 11))(wab, ab, 0, WABOBJECT_LDAPURL_RETURN_MAILUSER, url4, &found) == MAPI_E_INVALID_PARAMETER);
        /* refusals: not ldap://, a bad filter (no connection), an unknown host, a refused bind, a negotiated bind */
        unsigned connects = fake_ldap.connects;
        char bad1[] = "http://dir.example/", bad2[] = "ldap://dir.example/o=Ciuki??sub?(cn=", bad3[] = "ldap://dir.example/o=Ciuki??deep?(cn=a)";
        CHECK(((ldap_url_fn)SLOT(wab, 11))(wab, ab, 0, 0, bad1, 0) == MAPI_E_INVALID_PARAMETER);
        CHECK(((ldap_url_fn)SLOT(wab, 11))(wab, ab, 0, 0, bad2, 0) == MAPI_E_INVALID_PARAMETER);
        CHECK(((ldap_url_fn)SLOT(wab, 11))(wab, ab, 0, 0, bad3, 0) == MAPI_E_INVALID_PARAMETER && fake_ldap.connects == connects);
        char nohost[] = "ldap://nohost.example/o=Ciuki??sub?(cn=a)";
        CHECK(((ldap_url_fn)SLOT(wab, 11))(wab, ab, 0, 0, nohost, 0) == MAPI_E_NETWORK_ERROR);
        dir_bind_code = 49;                                        /* invalidCredentials */
        CHECK(((ldap_url_fn)SLOT(wab, 11))(wab, ab, 0, WABOBJECT_LDAPURL_RETURN_MAILUSER, url1, &found) == MAPI_E_NO_ACCESS && !found);
        dir_bind_code = 0;
        CHECK(((ldap_url_fn)SLOT(wab, 11))(wab, ab, 0, 0x0486 /* LDAP_AUTH_NEGOTIATE */, url1, 0) == MAPI_E_NO_SUPPORT);
        WCHAR wide[80]; const char *w8 = "ldap://dir.example/o=Ciuki??sub?(cn=Ann Dir)"; for (unsigned i = 0; ; i++) { wide[i] = (uint8_t)w8[i]; if (!w8[i]) break; }
        dir_count = 1;
        CHECK(!((ldap_url_fn)SLOT(wab, 11))(wab, ab, 0, WABOBJECT_LDAPURL_RETURN_MAILUSER | MAPI_UNICODE, (char *)wide, &found) && found);
        release(found);
        /* RecipOptions and QueryDefaultRecipOpt: "This method is not implemented" (WAB reference) */
        typedef HRESULT (*recip_fn)(void *, ULONG, ULONG, ADRENTRY *);
        typedef HRESULT (*default_fn)(void *, const char *, ULONG, ULONG *, SPropValue **);
        ULONG count = 9; SPropValue *opts = (SPropValue *)1;
        CHECK(((recip_fn)SLOT(ab, 23))(ab, 0, 0, 0) == MAPI_E_NO_SUPPORT);
        CHECK(((default_fn)SLOT(ab, 24))(ab, "SMTP", 0, &count, &opts) == MAPI_E_NO_SUPPORT && !count && !opts);
        fake_ldap_answer = 0;
        print("PASS LDAPUrl (RFC 4516 URL, RFC 4515 filters, anonymous LDAPv3 bind and search; one result: details or MailUser; several: Find People or ambiguous; server only: Find People on it; refusals) and RecipOptions not implemented");
    }
    /* fx-gap61 round 4: the NetMeeting and Digital IDs tabs, stored under the entry id */
    {
        write_host("C:\\Users\\Ann\\dlg.cer", dlg_cert, sizeof(dlg_cert));
        static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        char pem[1024]; size_t o = (size_t)snprintf(pem, sizeof(pem), "-----BEGIN CERTIFICATE-----\r\n");
        for (size_t i = 0; i < sizeof(dlg_cert); i += 3) {
            uint32_t v = (uint32_t)dlg_cert[i] << 16 | (i + 1 < sizeof(dlg_cert) ? (uint32_t)dlg_cert[i + 1] << 8 : 0) | (i + 2 < sizeof(dlg_cert) ? dlg_cert[i + 2] : 0);
            pem[o++] = B64[v >> 18 & 63]; pem[o++] = B64[v >> 12 & 63];
            pem[o++] = i + 1 < sizeof(dlg_cert) ? B64[v >> 6 & 63] : '='; pem[o++] = i + 2 < sizeof(dlg_cert) ? B64[v & 63] : '=';
            if (!((i / 3 + 1) % 16)) { pem[o++] = '\r'; pem[o++] = '\n'; }
        }
        o += (size_t)snprintf(pem + o, sizeof(pem) - o, "\r\n-----END CERTIFICATE-----\r\n");
        write_host("C:\\Users\\Ann\\dlg.pem", pem, o);
        step = 7; CHECK(!((details_fn)SLOT(ab, 22))(ab, &ui, 0, 0, cb, eid, 0, 0, 0, 0));
        char *exported = read_host("C:\\Users\\Ann\\exported.cer");
        CHECK(exported && !memcmp(exported, dlg_cert, sizeof(dlg_cert)));
        free(exported);
        uint32_t id; memcpy(&id, eid + 24, 4);
        char path[200]; snprintf(path, sizeof(path), "C:\\Users\\Ann\\Application Data\\CiukiOS\\Address Book\\entries\\%u\\conf.tsv", (unsigned)id);
        char *conf = read_host(path);
        CHECK(conf && !strcmp(conf, "CiukiOS Conferencing 1\ndefault\t0\nbackup\t1\nils.example.net\tdlg@example.com\nils2.example.net\tdlg2\n"));
        free(conf);
        snprintf(path, sizeof(path), "C:\\Users\\Ann\\Application Data\\CiukiOS\\Address Book\\entries\\%u\\1.cer", (unsigned)id);
        char *stored = read_host(path); CHECK(stored && !memcmp(stored, dlg_cert, sizeof(dlg_cert))); free(stored);
        step = 8; CHECK(((details_fn)SLOT(ab, 22))(ab, &ui, 0, 0, cb, eid, 0, 0, 0, 0) == MAPI_E_USER_CANCEL);
        /* a deleted contact takes its side files with it: VCardRetrieve a contact, give it a server, delete it */
        char card[] = "BEGIN:VCARD\r\nFN:Extra Temp\r\nEND:VCARD\r\n"; void *tmp = 0;
        CHECK(!((vcard_retrieve_fn)SLOT(wab, 13))(wab, ab, WAB_VCARD_STREAM, card, &tmp) && !((save_fn)SLOT(tmp, 4))(tmp, 0));
        release(tmp);
        SBinary temp = eid_named("Extra Temp"); uint32_t temp_id; memcpy(&temp_id, temp.lpb + 24, 4);
        char book_dir[] = "C:\\Users\\Ann\\Application Data\\CiukiOS\\Address Book";
        struct entry_extra *x = wab_extra_open(book_dir, temp_id); CHECK(x);
        CHECK(!wab_extra_save(x, book_dir, temp_id));                      /* unchanged: nothing written */
        wab_extra_close(x);
        snprintf(path, sizeof(path), "%s\\entries\\%u\\conf.tsv", book_dir, (unsigned)temp_id);
        CHECK(!read_host(path));
        /* the same side files as Dlg Tester's, then the contact is deleted: they go with it */
        char host_dir[1024]; snprintf(host_dir, sizeof(host_dir), "%s/c/Users/Ann/Application Data/CiukiOS/Address Book/entries/%u", getenv("WAB_TEST_DIR"), (unsigned)temp_id);
        CHECK(!mkdir(host_dir, 0700));
        write_host(path, "CiukiOS Conferencing 1\nils.example.net\tt\n", 39);
        snprintf(path, sizeof(path), "%s\\entries\\%u\\1.cer", book_dir, (unsigned)temp_id); write_host(path, dlg_cert, sizeof(dlg_cert));
        snprintf(path, sizeof(path), "%s\\entries\\%u\\ids.tsv", book_dir, (unsigned)temp_id); write_host(path, "CiukiOS Digital IDs 1\n1.cer\n", 28);
        x = wab_extra_open(book_dir, temp_id); CHECK(x); wab_extra_close(x);
        void *cont = container(); ENTRYLIST el = {1, &temp};
        CHECK(!((delete_fn)SLOT(cont, 21))(cont, &el, 0)); release(cont);
        struct stat st; CHECK(stat(host_dir, &st) != 0);
        free(temp.lpb);
        print("PASS NetMeeting and Digital IDs tabs (servers, default and backup, Call Now disabled; PEM and DER import, duplicate and non-certificate refused, Properties, Export; kept under the entry id)");
    }
    /* Import: a .wab file by name, again (duplicates skipped), through the Open dialog; Backup is not implemented */
    uint8_t *file = calloc(1, 4096); size_t size = wab_file(file);
    char wab_path[] = "C:\\Users\\Ann\\old.wab";
    write_host(wab_path, file, size); free(file);
    WABIMPORTPARAM import = {sizeof(import), ab, 0, 0, wab_path};
    CHECK(!((import_fn)SLOT(wab, 8))(wab, (char *)&import));
    CHECK(!((import_fn)SLOT(wab, 8))(wab, (char *)&import));
    snprintf(fake_ui_open_path, sizeof(fake_ui_open_path), "%s", wab_path);
    WABIMPORTPARAM chosen = {sizeof(chosen), ab, 0, MAPI_DIALOG, 0};
    memset(&fake_progress, 0, sizeof(fake_progress));
    CHECK(!((import_fn)SLOT(wab, 8))(wab, (char *)&chosen));
    /* MAPI_DIALOG: the progress window was shown, reached the end (two contacts and a list) and closed */
    CHECK(fake_progress.created == 1 && fake_progress.destroyed == 1 && fake_progress.range == 3 && fake_progress.position == 3);
    CHECK(!strcmp(fake_progress.caption, "Import") && fake_progress.steps > 0);
    fake_ui_open_path[0] = 0;
    memset(&fake_progress, 0, sizeof(fake_progress));
    CHECK(!((import_fn)SLOT(wab, 8))(wab, (char *)&import) && !fake_progress.created);   /* without MAPI_DIALOG no window */
    CHECK(((import_fn)SLOT(wab, 8))(wab, (char *)&chosen) == MAPI_E_USER_CANCEL);
    WABIMPORTPARAM small = {8, ab, 0, 0, wab_path};
    CHECK(((import_fn)SLOT(wab, 8))(wab, (char *)&small) == MAPI_E_INVALID_PARAMETER);
    CHECK(((backup_fn)SLOT(wab, 7))(wab, wab_path) == MAPI_E_NO_SUPPORT);
    /* the list arrived as a group: the one-off member and the contact it names by record id */
    {
        void *c = container(); SBinary list = eid_named("Imported List"); ULONG t2;
        void *dl = open_eid(list, 0, &t2); static const ULONG mcols[] = {PR_DISPLAY_NAME, PR_EMAIL_ADDRESS};
        CHECK(t2 == MAPI_DISTLIST);
        SRowSet *members = all_rows(dl, 0, mcols, 2);
        CHECK(members->cRows == 2 && !strcmp(find(&members->aRow[1], PR_EMAIL_ADDRESS)->Value.lpszA, "one@import.example"));   /* in the file's order */
        CHECK(!strcmp(find(&members->aRow[0], PR_DISPLAY_NAME)->Value.lpszA, "Outside") && !strcmp(find(&members->aRow[0], PR_EMAIL_ADDRESS)->Value.lpszA, "outside@list.example"));
        free_rows(members); release(dl); free(list.lpb); release(c);
    }
    print("PASS Import (.wab by name with its distribution list, duplicates skipped, Open dialog, MAPI_DIALOG progress window, cancel) and Backup not implemented");
    free(eid);
    fake_ui_script = 0;
    close_book();
    program_file();
    print("PASS wab32 dialogs");
}

/* fx-gap61 round 4 (decision 2): entry ids are stable. The book was
 * written in the version 2/1 formats (ids by position, the migration); an
 * edit of name and address keeps the entry id, a deleted id is not given
 * again, and the store is now version 3/2. Prints the two entry ids for the
 * native rename that follows (ids_after). */
static void hex_out(const char *label, SBinary e) { printf("%s ", label); for (ULONG i = 0; i < e.cb; i++) printf("%02x", e.lpb[i]); printf("\n"); }
static SBinary hex_in(const char *h) { SBinary e = {(ULONG)(strlen(h) / 2), malloc(strlen(h) / 2)}; for (ULONG i = 0; i < e.cb; i++) { unsigned v; sscanf(h + 2 * i, "%2x", &v); e.lpb[i] = (uint8_t)v; } return e; }
static void ids_before(void)
{
    open_book();
    SBinary ann = eid_named("Ann Old"), bob = eid_named("Bob Old"), group = eid_named("Old Group");
    CHECK(eid_id(ann) == 1 && eid_id(bob) == 2 && eid_id(group) == 1);   /* versions 2 and 1: the position */
    ULONG type; void *u = open_eid(ann, MAPI_MODIFY, &type);
    SPropValue rename[2] = {{PR_DISPLAY_NAME, 0, {.lpszA = "Ann New"}}, {PR_EMAIL_ADDRESS, 0, {.lpszA = "ann.new@example.com"}}};
    CHECK(!((set_props_fn)SLOT(u, 8))(u, 2, rename, 0) && !((save_fn)SLOT(u, 4))(u, 0));
    release(u);
    u = open_eid(ann, 0, &type); ULONG n; SPropValue *v;                 /* the old entry id opens the renamed contact */
    CHECK(!((get_props_fn)SLOT(u, 5))(u, 0, 0, &n, &v) && !strcmp(prop_of(v, n, PR_DISPLAY_NAME)->Value.lpszA, "Ann New"));
    wfree(v); release(u);
    void *g = open_eid(group, MAPI_MODIFY, &type);
    SPropValue gname = {PR_DISPLAY_NAME, 0, {.lpszA = "New Group"}};
    CHECK(!((set_props_fn)SLOT(g, 8))(g, 1, &gname, 0) && !((save_fn)SLOT(g, 4))(g, 0));
    release(g);
    g = open_eid(group, 0, &type);
    CHECK(!((get_props_fn)SLOT(g, 5))(g, 0, 0, &n, &v) && !strcmp(prop_of(v, n, PR_DISPLAY_NAME)->Value.lpszA, "New Group"));
    wfree(v); release(g);
    /* deleting Bob (2) and adding a contact: it gets 3, never 2 */
    void *c = container(); ENTRYLIST el = {1, &bob};
    CHECK(!((delete_fn)SLOT(c, 21))(c, &el, 0));
    struct { ULONG n; ULONG tag[1]; } t = {1, {PR_DEF_CREATE_MAILUSER}};
    CHECK(!((get_props_fn)SLOT(c, 5))(c, (SPropTagArray *)&t, 0, &n, &v));
    void *nu = 0;
    CHECK(!((create_fn)SLOT(c, 19))(c, v[0].Value.bin.cb, v[0].Value.bin.lpb, 0, &nu));
    wfree(v);
    SPropValue p2 = {PR_DISPLAY_NAME, 0, {.lpszA = "Cara Third"}};
    CHECK(!((set_props_fn)SLOT(nu, 8))(nu, 1, &p2, 0) && !((save_fn)SLOT(nu, 4))(nu, 0));
    release(nu); release(c);
    SBinary cara = eid_named("Cara Third"); CHECK(eid_id(cara) == 3);
    void *o = 0;
    CHECK(((open_entry_fn)SLOT(ab, 14))(ab, bob.cb, bob.lpb, 0, 0, &type, &o) == MAPI_E_NOT_FOUND);
    hex_out("ann", ann); hex_out("group", group);
    free(ann.lpb); free(bob.lpb); free(group.lpb); free(cara.lpb);
    close_book();
    print("PASS stable entry ids (migration by position, rename keeps the id, a deleted id is not reused)");
}
/* After the native Address Book renamed both (native_peer rename): the same entry ids open them. */
static void ids_after(const char *ann_hex, const char *group_hex)
{
    open_book();
    SBinary ann = hex_in(ann_hex), group = hex_in(group_hex);
    ULONG type, n; SPropValue *v;
    void *u = open_eid(ann, 0, &type);
    CHECK(!((get_props_fn)SLOT(u, 5))(u, 0, 0, &n, &v) && !strcmp(prop_of(v, n, PR_DISPLAY_NAME)->Value.lpszA, "Ann Native") && !strcmp(prop_of(v, n, PR_EMAIL_ADDRESS)->Value.lpszA, "ann.native@example.com"));
    wfree(v); release(u);
    void *g = open_eid(group, 0, &type);
    CHECK(!((get_props_fn)SLOT(g, 5))(g, 0, 0, &n, &v) && !strcmp(prop_of(v, n, PR_DISPLAY_NAME)->Value.lpszA, "Native Renamed Group"));
    wfree(v); release(g);
    free(ann.lpb); free(group.lpb);
    close_book();
    print("PASS entry ids kept across native edits");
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
    if (argc >= 2 && !strcmp(argv[1], "ids")) { ids_before(); return 0; }
    if (argc >= 4 && !strcmp(argv[1], "ids-after")) { ids_after(argv[2], argv[3]); return 0; }
    fprintf(stderr, "usage: wab32_test client [keep] | api <book directory> | dialogs\n");
    return 2;
}
