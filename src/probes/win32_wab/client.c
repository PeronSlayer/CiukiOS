/* Authored Win32 Windows Address Book client fixture (fx-bc-net7 round 4):
 * reads and writes contacts through wab32.dll exactly as a Windows 98
 * program does, calling every method through its vtable slot as numbered by
 * the public declarations (mingw-w64 wabapi.h, wabiab.h, wabdefs.h), not by
 * the DLL's own tables: WABOpen, IAddrBook::GetPAB/OpenEntry, the
 * container's PR_DEF_CREATE_MAILUSER template, IABContainer::CreateEntry
 * with CREATE_CHECK_DUP_STRICT, IMAPIProp::SetProps/SaveChanges/GetProps,
 * the contents table (SetColumns, GetRowCount, Restrict, QueryRows),
 * IAddrBook::ResolveName, a distribution list with a member,
 * CreateOneOff/CompareEntryIDs and IABContainer::DeleteEntries; buffers are
 * released with IWABObject::FreeBuffer.
 * The same source runs in the host model (tests/host/win32/wab) and as
 * WABCLIENT.EXE in the guest: "wabclient" prints one line per step and
 * "PASS wab client" or "FAIL ..."; "wabclient keep" leaves its contact and
 * group in the Address Book so that Mail and News shows them.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/wab.h>
#include "client.h"

/* vtable slots */
enum { QI, ADDREF, RELEASE, LAST_ERROR, SAVE_CHANGES, GET_PROPS, GET_PROP_LIST, OPEN_PROPERTY, SET_PROPS, DELETE_PROPS };
enum { AB_OPEN_ENTRY = 14, AB_COMPARE = 15, AB_CREATE_ONE_OFF = 18, AB_RESOLVE_NAME = 20, AB_GET_PAB = 25, AB_GET_SEARCH_PATH = 29 };
enum { C_CONTENTS = 14, C_HIERARCHY = 15, C_OPEN_ENTRY = 16, C_CREATE_ENTRY = 19, C_DELETE_ENTRIES = 21 };
enum { T_SET_COLUMNS = 7, T_ROW_COUNT = 9, T_SEEK = 10, T_RESTRICT = 14, T_SORT = 17, T_QUERY_ROWS = 19 };
enum { W_ALLOCATE = 4, W_MORE = 5, W_FREE = 6 };
#define SLOT(obj, index) ((*(void ***)(obj))[index])
typedef ULONG (W32API *unknown_fn)(void *);
typedef HRESULT (W32API *save_fn)(void *, ULONG);
typedef HRESULT (W32API *get_props_fn)(void *, const SPropTagArray *, ULONG, ULONG *, SPropValue **);
typedef HRESULT (W32API *set_props_fn)(void *, ULONG, const SPropValue *, SPropProblemArray **);
typedef HRESULT (W32API *open_entry_fn)(void *, ULONG, const uint8_t *, const WAB_GUID *, ULONG, ULONG *, void **);
typedef HRESULT (W32API *compare_fn)(void *, ULONG, const uint8_t *, ULONG, const uint8_t *, ULONG, ULONG *);
typedef HRESULT (W32API *one_off_fn)(void *, const char *, const char *, const char *, ULONG, ULONG *, uint8_t **);
typedef HRESULT (W32API *resolve_fn)(void *, uintptr_t, ULONG, const char *, ADRLIST *);
typedef HRESULT (W32API *eid_fn)(void *, ULONG *, uint8_t **);
typedef HRESULT (W32API *table_fn)(void *, ULONG, void **);
typedef HRESULT (W32API *create_fn)(void *, ULONG, const uint8_t *, ULONG, void **);
typedef HRESULT (W32API *delete_fn)(void *, const ENTRYLIST *, ULONG);
typedef HRESULT (W32API *columns_fn)(void *, const SPropTagArray *, ULONG);
typedef HRESULT (W32API *count_fn)(void *, ULONG, ULONG *);
typedef HRESULT (W32API *seek_fn)(void *, ULONG, LONG, LONG *);
typedef HRESULT (W32API *restrict_fn)(void *, const SRestriction *, ULONG);
typedef HRESULT (W32API *sort_fn)(void *, const SSortOrderSet *, ULONG);
typedef HRESULT (W32API *rows_fn)(void *, LONG, ULONG, SRowSet **);
typedef HRESULT (W32API *alloc_fn)(void *, ULONG, void **);
typedef HRESULT (W32API *more_fn)(void *, ULONG, void *, void **);
typedef HRESULT (W32API *free_fn)(void *, void *);

static void (*out)(const char *);
static char line_buf[512];
static void say(const char *a, const char *b)
{
    unsigned n = 0;
    for (const char *p = a; p && *p && n + 1 < sizeof(line_buf); p++) line_buf[n++] = *p;
    for (const char *p = b; p && *p && n + 1 < sizeof(line_buf); p++) line_buf[n++] = *p;
    line_buf[n] = 0;
    out(line_buf);
}
static void hex(char *s, uint32_t v) { static const char d[] = "0123456789abcdef"; s[0] = '0'; s[1] = 'x'; for (int i = 0; i < 8; i++) s[2 + i] = d[(v >> (28 - 4 * i)) & 15]; s[10] = 0; }
static void dec(char *s, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); int i = 0; while (n) s[i++] = t[--n]; s[i] = 0; }
static int fail(const char *what, HRESULT e) { char h[12]; hex(h, (uint32_t)e); say("FAIL ", what); say("  error ", h); return 1; }
static int same(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static void release(void *o) { if (o) ((unknown_fn)SLOT(o, RELEASE))(o); }

static void *wab;
static void wfree(void *p) { if (p) ((free_fn)SLOT(wab, W_FREE))(wab, p); }
static const char *string_of(const SPropValue *v) { return PROP_TYPE(v->ulPropTag) == PT_STRING8 ? v->Value.lpszA : "(missing)"; }
static HRESULT entry_id(void *object, SBinary *eid)
{
    struct { ULONG n; ULONG tag[1]; } tags = {1, {PR_ENTRYID}};
    ULONG count = 0; SPropValue *v = 0;
    HRESULT hr = ((get_props_fn)SLOT(object, GET_PROPS))(object, (const SPropTagArray *)&tags, 0, &count, &v);
    if (hr || count != 1 || v[0].ulPropTag != PR_ENTRYID) { wfree(v); return hr ? hr : MAPI_E_NOT_FOUND; }
    void *copy = 0;
    if ((hr = ((alloc_fn)SLOT(wab, W_ALLOCATE))(wab, v[0].Value.bin.cb, &copy))) { wfree(v); return hr; }
    for (ULONG i = 0; i < v[0].Value.bin.cb; i++) ((uint8_t *)copy)[i] = v[0].Value.bin.lpb[i];
    eid->cb = v[0].Value.bin.cb; eid->lpb = copy;
    wfree(v);
    return S_OK;
}
static HRESULT template_of(void *container, ULONG tag, SBinary *eid)
{
    struct { ULONG n; ULONG tag[1]; } tags = {1, {tag}};
    ULONG count = 0; SPropValue *v = 0;
    HRESULT hr = ((get_props_fn)SLOT(container, GET_PROPS))(container, (const SPropTagArray *)&tags, 0, &count, &v);
    if (!hr && v[0].ulPropTag == tag) {
        void *copy = 0;
        if (!(hr = ((alloc_fn)SLOT(wab, W_ALLOCATE))(wab, v[0].Value.bin.cb, &copy))) {
            for (ULONG i = 0; i < v[0].Value.bin.cb; i++) ((uint8_t *)copy)[i] = v[0].Value.bin.lpb[i];
            eid->cb = v[0].Value.bin.cb; eid->lpb = copy;
        }
    } else if (!hr) hr = MAPI_E_NOT_FOUND;
    wfree(v);
    return hr;
}
static unsigned rows_now(void *container, const char *substring)
{
    void *table = 0; ULONG n = 0;
    if (((table_fn)SLOT(container, C_CONTENTS))(container, 0, &table)) return 9999;
    SPropValue value = {PR_DISPLAY_NAME, 0, {0}}; value.Value.lpszA = (char *)substring;
    SRestriction r = {RES_CONTENT, {{0}}};
    r.res.resContent.ulFuzzyLevel = FL_SUBSTRING | FL_IGNORECASE; r.res.resContent.ulPropTag = PR_DISPLAY_NAME; r.res.resContent.lpProp = &value;
    if (substring && ((restrict_fn)SLOT(table, T_RESTRICT))(table, &r, 0)) n = 9998;
    else if (((count_fn)SLOT(table, T_ROW_COUNT))(table, 0, &n)) n = 9997;
    release(table);
    return n;
}

int wab_client_run(int keep, void (*print)(const char *))
{
    out = print;
    void *ab = 0, *container = 0, *user = 0, *list = 0, *member = 0, *table = 0;
    SBinary pab = {0, 0}, tpl = {0, 0}, tpl_dl = {0, 0}, eid = {0, 0}, dl_eid = {0, 0};
    uint8_t *oneoff = 0, *oneoff2 = 0;
    HRESULT hr; ULONG type = 0, n = 0;
    char text[16];
    int result = 1;
    if ((hr = WABOpen(&ab, &wab, 0, 0)) || !ab || !wab) return fail("WABOpen", hr);
    if ((hr = ((eid_fn)SLOT(ab, AB_GET_PAB))(ab, &pab.cb, &pab.lpb))) { fail("IAddrBook::GetPAB", hr); goto done; }
    if ((hr = ((open_entry_fn)SLOT(ab, AB_OPEN_ENTRY))(ab, pab.cb, pab.lpb, 0, MAPI_BEST_ACCESS, &type, &container)) || type != MAPI_ABCONT) { fail("IAddrBook::OpenEntry(PAB)", hr); goto done; }
    say("container: ", "opened");
    unsigned before = rows_now(container, 0);
    dec(text, before); say("entries before: ", text);
    if ((hr = template_of(container, PR_DEF_CREATE_MAILUSER, &tpl))) { fail("PR_DEF_CREATE_MAILUSER", hr); goto done; }
    if ((hr = ((create_fn)SLOT(container, C_CREATE_ENTRY))(container, tpl.cb, tpl.lpb, CREATE_CHECK_DUP_STRICT, &user))) { fail("IABContainer::CreateEntry", hr); goto done; }
    SPropValue props[6];
    for (unsigned i = 0; i < 6; i++) { props[i].dwAlignPad = 0; props[i].Value.li = 0; }
    props[0].ulPropTag = PR_DISPLAY_NAME; props[0].Value.lpszA = "Wab Client Fixture";
    props[1].ulPropTag = PR_EMAIL_ADDRESS; props[1].Value.lpszA = "wab.fixture@example.com";
    props[2].ulPropTag = PR_ADDRTYPE; props[2].Value.lpszA = "SMTP";
    props[3].ulPropTag = PR_GIVEN_NAME; props[3].Value.lpszA = "Wab";
    props[4].ulPropTag = PR_COMPANY_NAME; props[4].Value.lpszA = "CiukiOS";
    props[5].ulPropTag = PR_HOME_TELEPHONE_NUMBER; props[5].Value.lpszA = "+39 02 555 0100";
    SPropProblemArray *problems = 0;
    if ((hr = ((set_props_fn)SLOT(user, SET_PROPS))(user, 6, props, &problems)) || problems) { wfree(problems); fail("IMailUser::SetProps", hr); goto done; }
    if ((hr = ((save_fn)SLOT(user, SAVE_CHANGES))(user, KEEP_OPEN_READWRITE))) { fail("IMailUser::SaveChanges", hr); goto done; }
    if ((hr = entry_id(user, &eid))) { fail("PR_ENTRYID after SaveChanges", hr); goto done; }
    release(user); user = 0;
    say("contact: ", "saved");
    /* a strict duplicate is refused at SaveChanges */
    if (!((create_fn)SLOT(container, C_CREATE_ENTRY))(container, tpl.cb, tpl.lpb, CREATE_CHECK_DUP_STRICT, &user)) {
        ((set_props_fn)SLOT(user, SET_PROPS))(user, 2, props, 0);
        hr = ((save_fn)SLOT(user, SAVE_CHANGES))(user, 0);
        release(user); user = 0;
        if (hr != MAPI_E_COLLISION) { fail("duplicate contact not refused", hr); goto done; }
        say("duplicate: ", "MAPI_E_COLLISION");
    }
    /* the contents table */
    if ((hr = ((table_fn)SLOT(container, C_CONTENTS))(container, 0, &table))) { fail("GetContentsTable", hr); goto done; }
    struct { ULONG n; ULONG tag[3]; } columns = {3, {PR_DISPLAY_NAME, PR_EMAIL_ADDRESS, PR_OBJECT_TYPE}};
    if ((hr = ((columns_fn)SLOT(table, T_SET_COLUMNS))(table, (const SPropTagArray *)&columns, 0))) { fail("IMAPITable::SetColumns", hr); goto done; }
    struct { ULONG sorts, categories, expanded; SSortOrder order[1]; } sort = {1, 0, 0, {{PR_DISPLAY_NAME, 0}}};
    if ((hr = ((sort_fn)SLOT(table, T_SORT))(table, (const SSortOrderSet *)&sort, 0))) { fail("IMAPITable::SortTable", hr); goto done; }
    if ((hr = ((count_fn)SLOT(table, T_ROW_COUNT))(table, 0, &n)) || n != before + 1) { fail("IMAPITable::GetRowCount", hr); goto done; }
    ((seek_fn)SLOT(table, T_SEEK))(table, BOOKMARK_BEGINNING, 0, 0);
    int seen = 0;
    for (;;) {
        SRowSet *rows = 0;
        if ((hr = ((rows_fn)SLOT(table, T_QUERY_ROWS))(table, 1, 0, &rows))) { fail("IMAPITable::QueryRows", hr); goto done; }
        if (!rows->cRows) { wfree(rows); break; }
        SPropValue *v = rows->aRow[0].lpProps;
        if (rows->aRow[0].cValues == 3 && v[2].Value.l == (int32_t)MAPI_MAILUSER && same(string_of(&v[0]), "Wab Client Fixture")) {
            seen = same(string_of(&v[1]), "wab.fixture@example.com");
            say("row: ", string_of(&v[0]));
        }
        wfree(rows->aRow[0].lpProps); wfree(rows);
    }
    release(table); table = 0;
    if (!seen) { fail("contact missing from the contents table", 0); goto done; }
    if (rows_now(container, "client fix") != 1) { fail("IMAPITable::Restrict", 0); goto done; }
    /* name resolution */
    struct { ULONG n; ADRENTRY entry[1]; } *adr = 0;
    if ((hr = ((alloc_fn)SLOT(wab, W_ALLOCATE))(wab, sizeof(*adr), (void **)&adr))) { fail("AllocateBuffer", hr); goto done; }
    adr->n = 1; adr->entry[0].ulReserved1 = 0; adr->entry[0].cValues = 1;
    if ((hr = ((alloc_fn)SLOT(wab, W_ALLOCATE))(wab, sizeof(SPropValue), (void **)&adr->entry[0].rgPropVals))) { wfree(adr); fail("AllocateBuffer", hr); goto done; }
    adr->entry[0].rgPropVals[0].ulPropTag = PR_DISPLAY_NAME; adr->entry[0].rgPropVals[0].dwAlignPad = 0;
    if ((hr = ((more_fn)SLOT(wab, W_MORE))(wab, 32, adr->entry[0].rgPropVals, (void **)&adr->entry[0].rgPropVals[0].Value.lpszA))) { fail("AllocateMore", hr); goto done; }
    { const char *typed = "wab client fixture"; unsigned k = 0; while ((adr->entry[0].rgPropVals[0].Value.lpszA[k] = typed[k])) k++; }
    hr = ((resolve_fn)SLOT(ab, AB_RESOLVE_NAME))(ab, 0, 0, 0, (ADRLIST *)adr);
    const char *resolved = 0;
    for (ULONG i = 0; !hr && i < adr->entry[0].cValues; i++) if (adr->entry[0].rgPropVals[i].ulPropTag == PR_EMAIL_ADDRESS) resolved = adr->entry[0].rgPropVals[i].Value.lpszA;
    if (hr || !resolved || !same(resolved, "wab.fixture@example.com")) { wfree(adr->entry[0].rgPropVals); wfree(adr); fail("IAddrBook::ResolveName", hr); goto done; }
    say("resolved: ", resolved);
    wfree(adr->entry[0].rgPropVals); wfree(adr);
    /* reopen for writing and change a value */
    if ((hr = ((open_entry_fn)SLOT(ab, AB_OPEN_ENTRY))(ab, eid.cb, eid.lpb, 0, MAPI_MODIFY, &type, &user)) || type != MAPI_MAILUSER) { fail("OpenEntry(contact)", hr); goto done; }
    SPropValue title = {PR_TITLE, 0, {0}}; title.Value.lpszA = "Tester";
    if ((hr = ((set_props_fn)SLOT(user, SET_PROPS))(user, 1, &title, 0)) || (hr = ((save_fn)SLOT(user, SAVE_CHANGES))(user, 0))) { fail("edit and SaveChanges", hr); goto done; }
    release(user); user = 0;
    wfree(eid.lpb); eid.lpb = 0;
    /* the entry id follows the name and address, so it is the same after the edit */
    if ((hr = ((open_entry_fn)SLOT(ab, AB_OPEN_ENTRY))(ab, pab.cb, pab.lpb, 0, 0, &type, &user))) { fail("reopen PAB", hr); goto done; }
    release(user); user = 0;
    /* a distribution list with the contact as member */
    if ((hr = template_of(container, PR_DEF_CREATE_DL, &tpl_dl))) { fail("PR_DEF_CREATE_DL", hr); goto done; }
    if ((hr = ((create_fn)SLOT(container, C_CREATE_ENTRY))(container, tpl_dl.cb, tpl_dl.lpb, 0, &list))) { fail("CreateEntry(distribution list)", hr); goto done; }
    SPropValue dl_name = {PR_DISPLAY_NAME, 0, {0}}; dl_name.Value.lpszA = "Wab Client Group";
    if ((hr = ((set_props_fn)SLOT(list, SET_PROPS))(list, 1, &dl_name, 0)) || (hr = ((save_fn)SLOT(list, SAVE_CHANGES))(list, KEEP_OPEN_READWRITE))) { fail("IDistList SaveChanges", hr); goto done; }
    if ((hr = entry_id(list, &dl_eid))) { fail("distribution list PR_ENTRYID", hr); goto done; }
    {
        void *table2 = 0; SBinary contact = {0, 0};
        ULONG members = 0;
        /* find the contact's entry id again through ResolveName-free lookup: the contents table */
        if ((hr = ((table_fn)SLOT(container, C_CONTENTS))(container, 0, &table2))) { fail("GetContentsTable", hr); goto done; }
        SPropValue value = {PR_DISPLAY_NAME, 0, {0}}; value.Value.lpszA = "Wab Client Fixture";
        SRestriction r = {RES_PROPERTY, {{0}}};
        r.res.resProperty.relop = RELOP_EQ; r.res.resProperty.ulPropTag = PR_DISPLAY_NAME; r.res.resProperty.lpProp = &value;
        struct { ULONG n; ULONG tag[1]; } eidcol = {1, {PR_ENTRYID}};
        SRowSet *rows = 0;
        if (!((restrict_fn)SLOT(table2, T_RESTRICT))(table2, &r, 0) && !((columns_fn)SLOT(table2, T_SET_COLUMNS))(table2, (const SPropTagArray *)&eidcol, 0)
            && !((rows_fn)SLOT(table2, T_QUERY_ROWS))(table2, 1, 0, &rows) && rows->cRows == 1) {
            contact = rows->aRow[0].lpProps[0].Value.bin;
            hr = ((create_fn)SLOT(list, C_CREATE_ENTRY))(list, contact.cb, contact.lpb, 0, &member);
            release(member); member = 0;
            if (!hr) {
                void *mt = 0;
                if (!((table_fn)SLOT(list, C_CONTENTS))(list, 0, &mt)) { ((count_fn)SLOT(mt, T_ROW_COUNT))(mt, 0, &members); release(mt); }
            }
            eid.cb = contact.cb;
            if (!((alloc_fn)SLOT(wab, W_ALLOCATE))(wab, contact.cb, (void **)&eid.lpb)) for (ULONG i = 0; i < contact.cb; i++) eid.lpb[i] = contact.lpb[i];
        } else hr = MAPI_E_NOT_FOUND;
        if (rows) { if (rows->cRows) wfree(rows->aRow[0].lpProps); wfree(rows); }
        release(table2);
        if (hr || members != 1) { fail("IDistList::CreateEntry member", hr); goto done; }
        say("group: ", "1 member");
    }
    release(list); list = 0;
    /* one-off entry identifiers */
    ULONG cb1 = 0, cb2 = 0, equal = 0;
    if ((hr = ((one_off_fn)SLOT(ab, AB_CREATE_ONE_OFF))(ab, "Guest", "SMTP", "guest@example.com", 0, &cb1, &oneoff))
        || (hr = ((one_off_fn)SLOT(ab, AB_CREATE_ONE_OFF))(ab, "Another Name", "SMTP", "GUEST@example.com", 0, &cb2, &oneoff2))
        || (hr = ((compare_fn)SLOT(ab, AB_COMPARE))(ab, cb1, oneoff, cb2, oneoff2, 0, &equal)) || !equal) { fail("CreateOneOff/CompareEntryIDs", hr); goto done; }
    if ((hr = ((open_entry_fn)SLOT(ab, AB_OPEN_ENTRY))(ab, cb1, oneoff, 0, 0, &type, &user)) || type != MAPI_MAILUSER) { fail("OpenEntry(one-off)", hr); goto done; }
    release(user); user = 0;
    say("one-off: ", "ok");
    if (!keep) {
        SBinary both[2] = {eid, dl_eid};
        ENTRYLIST gone = {2, both};
        if ((hr = ((delete_fn)SLOT(container, C_DELETE_ENTRIES))(container, &gone, 0))) { fail("IABContainer::DeleteEntries", hr); goto done; }
        if (rows_now(container, 0) != before) { fail("entries left after DeleteEntries", 0); goto done; }
        say("deleted: ", "contact and group");
    }
    say("PASS ", "wab client");
    result = 0;
done:
    release(member); release(list); release(user); release(table); release(container);
    wfree(pab.lpb); wfree(tpl.lpb); wfree(tpl_dl.lpb); wfree(eid.lpb); wfree(dl_eid.lpb); wfree(oneoff); wfree(oneoff2);
    release(ab); release(wab); wab = 0;
    return result;
}

#ifndef W32_HOST_MODEL
extern char *W32API GetCommandLineA(void);
extern HANDLE W32API GetStdHandle(DWORD);
extern void W32API ExitProcess(uint32_t);
static void console(const char *s)
{
    DWORD done; HANDLE h = GetStdHandle((DWORD)-11);
    unsigned n = 0; while (s[n]) n++;
    WriteFile(h, s, n, &done, 0); WriteFile(h, "\r\n", 2, &done, 0);
}
void W32API entry(void)
{
    const char *c = GetCommandLineA();
    if (*c == '"') { c++; while (*c && *c != '"') c++; if (*c) c++; } else while (*c && *c != ' ') c++;
    while (*c == ' ') c++;
    ExitProcess((uint32_t)wab_client_run(c[0] == 'k', console));
}
#endif
