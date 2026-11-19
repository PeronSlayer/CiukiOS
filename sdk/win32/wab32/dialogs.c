/* wab32.dll: the Address Book dialogs of Windows 98 (NW-9, fx-gap61 round 3)
 * on USER's real modal dialogs and property sheets: the entry Properties
 * sheet (Personal, Home, Business, Other) of IAddrBook::Details/NewEntry and
 * IWABObject::VCardDisplay (with "Add to Address Book"), the group
 * Properties, the Select Recipients / Address Book window of
 * IAddrBook::Address, Find People (IWABObject::Find) and the Open dialog of
 * IWABObject::Import. SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Behaviour: WAB reference (IAddrBook::Address "Displays the common address
 * book dialog box", ADRPARM cDestFields/lppszDestTitles/lpulDestComps;
 * Details "Displays a dialog box that shows details, and allows editing";
 * NewEntry "Displays a blank dialog box that enables the user to create a
 * new entry"; Find "Launches the Windows Address Book (WAB) Find dialog
 * box"; VCardDisplay "Displays properties on a vCard file"), Windows 98
 * Address Book layout (Properties tabs Personal/Home/Business/Other, Find
 * People fields Name/E-mail/Address/Phone/Other). No upstream dialog code
 * exists: Wine has no wab32 (checked in wine-10.0/dlls). Controls follow the
 * template pattern of tapi32/ui.c and mpr/dialog.c. */
#define WAB_FORMAT_FREESTANDING 1
#include "internal.h"
#include "../../../apps/mail/wab_format.h"
#include <w32/controls.h>
#include <w32/propsheet.h>
#include <w32/ui_language.h>

#define BUTTON 0x80
#define EDIT 0x81
#define STATIC 0x82
#define LISTBOX 0x83
#define TPL 8192
#define PAGE_STYLE (WS_CHILD | DS_CONTROL)
#define DIALOG_STYLE (WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER)
static const char prop[] = "CiukiWabUi";
extern HANDLE W32API LoadLibraryA(const char *);
extern void *W32API GetProcAddress(HANDLE, const char *);

/* ---- template builder ---- */
struct tpl { uint8_t *p; unsigned at; };
static uint32_t tlen(const char *s) { uint32_t n = 0; while (s[n]) n++; return n; }
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, DWORD v) { for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (i * 8)); }
static void text(struct tpl *t, const char *s) { do { if (t->at + 2 < TPL) put16(t->p + t->at, (uint8_t)*s); t->at += 2; } while (*s++); }
static void begin(struct tpl *t, DWORD style, int cx, int cy, const char *title)
{
    for (unsigned i = 0; i < TPL; i++) t->p[i] = 0;
    put32(t->p, style); put16(t->p + 14, (unsigned)cx); put16(t->p + 16, (unsigned)cy);
    t->at = 22; text(t, title);
}
static void item(struct tpl *t, unsigned id, unsigned klass, DWORD style, int x, int y, int w, int h, const char *label)
{
    t->at = (t->at + 3) & ~3u;
    if (t->at + 64 + 2 * tlen(label) >= TPL) return;
    uint8_t *p = t->p + t->at;
    put32(p, style | WS_CHILD | WS_VISIBLE); put32(p + 4, 0);
    put16(p + 8, (unsigned)x); put16(p + 10, (unsigned)y); put16(p + 12, (unsigned)w); put16(p + 14, (unsigned)h); put16(p + 16, id);
    put16(p + 18, 0xffff); put16(p + 20, klass);
    t->at += 22; text(t, label); put16(t->p + t->at, 0); t->at += 2;
    put16(t->p + 8, (unsigned)(t->p[8] | t->p[9] << 8) + 1);
}
static void label(struct tpl *t, int x, int y, int w, const char *s) { item(t, 0xffff, STATIC, 0, x, y + 2, w, 10, s); }
static void button(struct tpl *t, unsigned id, int x, int y, int w, const char *s) { item(t, id, BUTTON, WS_TABSTOP, x, y, w, 14, s); }
static void edit(struct tpl *t, unsigned id, int x, int y, int w) { item(t, id, EDIT, WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, x, y, w, 13, ""); }
static void list(struct tpl *t, unsigned id, int x, int y, int w, int h) { item(t, id, LISTBOX, WS_TABSTOP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY, x, y, w, h, ""); }
static void field(struct tpl *t, unsigned id, int x, int y, int lw, int ew, const char *s) { label(t, x, y, lw, s); edit(t, id, x + lw, y, ew); }

static void *state(HWND h) { return GetPropA(h, prop); }
static void get_text(HWND h, unsigned id, char *out, unsigned cap) { out[0] = 0; if (!GetDlgItemTextA(h, (int)id, out, (int)cap)) out[0] = 0; }
static LRESULT lb(HWND h, unsigned id, UINT m, WPARAM w, LPARAM l) { return SendDlgItemMessageA(h, (int)id, m, w, l); }
static unsigned command(WPARAM w) { return (unsigned)(w & 0xffff); }
static unsigned notice(WPARAM w) { return (unsigned)((w >> 16) & 0xffff); }

/* ---- the Properties sheet of a contact ---- */
#define F(field) (1000u + (unsigned)(field))
enum { P_DISPLAY = 1100, P_NEWMAIL, P_ADDMAIL, P_MAILS, P_REMOVEMAIL, P_DEFAULTMAIL, P_ADDBOOK };
struct sheet { struct wab_contact *c; int read_only, add_button, added, applied; };
/* E-mail addresses: the default first, then the additional ones. */
static void mails_fill(HWND h, const struct wab_contact *c)
{
    lb(h, P_MAILS, LB_RESETCONTENT, 0, 0);
    if (c->email[0]) lb(h, P_MAILS, LB_ADDSTRING, 0, (LPARAM)c->email);
    char item[WAB_VALUE]; unsigned o = 0;
    for (const char *p = c->field[WAB_EMAILS];; p++) {
        if (*p && *p != ';') { if (o + 1 < sizeof(item)) item[o++] = *p; continue; }
        item[o] = 0;
        if (o) lb(h, P_MAILS, LB_ADDSTRING, 0, (LPARAM)item);
        o = 0;
        if (!*p) break;
    }
}
static void mails_read(HWND h, struct wab_contact *c)
{
    int n = (int)lb(h, P_MAILS, LB_GETCOUNT, 0, 0);
    c->email[0] = 0; c->field[WAB_EMAILS][0] = 0;
    unsigned o = 0;
    for (int i = 0; i < n; i++) {
        char item[WAB_VALUE];
        if (lb(h, P_MAILS, LB_GETTEXTLEN, (WPARAM)i, 0) >= (LRESULT)sizeof(item)) continue;
        item[0] = 0; lb(h, P_MAILS, LB_GETTEXT, (WPARAM)i, (LPARAM)item);
        uint32_t k = tlen(item);
        if (!k) continue;
        if (!c->email[0] && k < sizeof(c->email)) { wab_bytes_copy(c->email, item, k + 1); continue; }
        if (o + k + 2 >= WAB_VALUE) break;
        if (o) c->field[WAB_EMAILS][o++] = ';';
        wab_bytes_copy(c->field[WAB_EMAILS] + o, item, k + 1); o += k;
    }
}
static void fields_fill(HWND h, const struct wab_contact *c, const int *ids, unsigned n)
{ for (unsigned i = 0; i < n; i++) SetDlgItemTextA(h, (int)F(ids[i]), c->field[ids[i]]); }
static void fields_read(HWND h, struct wab_contact *c, const int *ids, unsigned n)
{ for (unsigned i = 0; i < n; i++) get_text(h, F(ids[i]), c->field[ids[i]], WAB_VALUE); }
static void read_only(HWND h, const int *ids, unsigned n)
{ for (unsigned i = 0; i < n; i++) SendDlgItemMessageA(h, (int)F(ids[i]), EM_SETREADONLY, 1, 0); }
static const int personal_ids[] = {WAB_FIRST, WAB_MIDDLE, WAB_LAST, WAB_NICKNAME};
static const int home_ids[] = {WAB_HOME_STREET, WAB_HOME_CITY, WAB_HOME_REGION, WAB_HOME_POSTAL, WAB_HOME_COUNTRY, WAB_HOME_PHONE, WAB_MOBILE, WAB_HOME_PAGE};
static const int business_ids[] = {WAB_COMPANY, WAB_TITLE, WAB_DEPARTMENT, WAB_WORK_STREET, WAB_WORK_CITY, WAB_WORK_REGION, WAB_WORK_POSTAL,
                                   WAB_WORK_COUNTRY, WAB_BUSINESS_PHONE, WAB_FAX, WAB_PAGER, WAB_WORK_PAGE};
static const int other_ids[] = {WAB_NOTES};
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
struct page_kind { const int *ids; unsigned n; int personal; };
static const struct page_kind kinds[4] = {{personal_ids, COUNT(personal_ids), 1}, {home_ids, COUNT(home_ids), 0},
                                          {business_ids, COUNT(business_ids), 0}, {other_ids, COUNT(other_ids), 0}};
static intptr_t page_proc(HWND h, UINT m, WPARAM w, LPARAM l, unsigned kind)
{
    const struct page_kind *k = &kinds[kind];
    struct sheet *s = state(h);
    if (m == WM_INITDIALOG) {
        s = (struct sheet *)((PROPSHEETPAGEA *)l)->lParam;
        SetPropA(h, prop, s);
        fields_fill(h, s->c, k->ids, k->n);
        if (k->personal) {
            SetDlgItemTextA(h, P_DISPLAY, s->c->display); mails_fill(h, s->c);
            if (s->read_only) { SendDlgItemMessageA(h, P_DISPLAY, EM_SETREADONLY, 1, 0); EnableWindow(GetDlgItem(h, P_NEWMAIL), 0);
                EnableWindow(GetDlgItem(h, P_ADDMAIL), 0); EnableWindow(GetDlgItem(h, P_REMOVEMAIL), 0); EnableWindow(GetDlgItem(h, P_DEFAULTMAIL), 0); }
        }
        if (s->read_only) read_only(h, k->ids, k->n);
        return 1;
    }
    if (!s) return 0;
    if (m == WM_COMMAND && k->personal && notice(w) == BN_CLICKED) {
        unsigned id = command(w);
        if (id == P_ADDMAIL) {
            char mail[160]; get_text(h, P_NEWMAIL, mail, sizeof(mail));
            int at = 0; while (mail[at] == ' ') at++;
            if (mail[at]) { lb(h, P_MAILS, LB_ADDSTRING, 0, (LPARAM)(mail + at)); SetDlgItemTextA(h, P_NEWMAIL, ""); }
            return 1;
        }
        int sel = (int)lb(h, P_MAILS, LB_GETCURSEL, 0, 0);
        if (id == P_REMOVEMAIL && sel >= 0) { lb(h, P_MAILS, LB_DELETESTRING, (WPARAM)sel, 0); return 1; }
        if (id == P_DEFAULTMAIL && sel > 0) {
            char item[WAB_VALUE];
            if (lb(h, P_MAILS, LB_GETTEXTLEN, (WPARAM)sel, 0) < (LRESULT)sizeof(item)) {
                item[0] = 0; lb(h, P_MAILS, LB_GETTEXT, (WPARAM)sel, (LPARAM)item);
                lb(h, P_MAILS, LB_DELETESTRING, (WPARAM)sel, 0); lb(h, P_MAILS, LB_INSERTSTRING, 0, (LPARAM)item); lb(h, P_MAILS, LB_SETCURSEL, 0, 0);
            }
            return 1;
        }
        if (id == P_ADDBOOK) { s->added = 1; EnableWindow(GetDlgItem(h, P_ADDBOOK), 0); return 1; }
    }
    if (m == WM_NOTIFY && ((const NMHDR *)l)->code == (UINT)PSN_APPLY) {
        if (!s->read_only) {
            fields_read(h, s->c, k->ids, k->n);
            if (k->personal) { get_text(h, P_DISPLAY, s->c->display, sizeof(s->c->display)); mails_read(h, s->c); }
        }
        s->applied = 1;
        return 1;
    }
    if (m == WM_DESTROY) { RemovePropA(h, prop); return 0; }
    return 0;
}
static intptr_t W32API personal_proc(HWND h, UINT m, WPARAM w, LPARAM l) { return page_proc(h, m, w, l, 0); }
static intptr_t W32API home_proc(HWND h, UINT m, WPARAM w, LPARAM l) { return page_proc(h, m, w, l, 1); }
static intptr_t W32API business_proc(HWND h, UINT m, WPARAM w, LPARAM l) { return page_proc(h, m, w, l, 2); }
static intptr_t W32API other_proc(HWND h, UINT m, WPARAM w, LPARAM l) { return page_proc(h, m, w, l, 3); }
static void personal_page(struct tpl *t, int add_button)
{
    begin(t, PAGE_STYLE, 252, 218, W32_TEXT("Personal", "Personali"));
    label(t, 6, 6, 240, W32_TEXT("Enter name and e-mail information about this contact here.", "Immettere qui il nome e l'indirizzo di posta elettronica del contatto."));
    field(t, F(WAB_FIRST), 6, 22, 30, 80, W32_TEXT("First:", "Nome:"));
    field(t, F(WAB_MIDDLE), 124, 22, 34, 88, W32_TEXT("Middle:", "Secondo:"));
    field(t, F(WAB_LAST), 6, 40, 30, 80, W32_TEXT("Last:", "Cognome:"));
    field(t, F(WAB_NICKNAME), 124, 40, 34, 88, W32_TEXT("Nickname:", "Soprannome:"));
    field(t, P_DISPLAY, 6, 58, 30, 206, W32_TEXT("Display:", "Visualizza:"));
    field(t, P_NEWMAIL, 6, 80, 54, 128, W32_TEXT("E-Mail Addresses:", "Indirizzi e-mail:"));
    button(t, P_ADDMAIL, 192, 80, 54, W32_TEXT("&Add", "&Aggiungi"));
    list(t, P_MAILS, 6, 98, 180, 60);
    button(t, P_REMOVEMAIL, 192, 98, 54, W32_TEXT("&Remove", "&Rimuovi"));
    button(t, P_DEFAULTMAIL, 192, 116, 54, W32_TEXT("&Set as Default", "&Predefinito"));
    if (add_button) button(t, P_ADDBOOK, 6, 196, 120, W32_TEXT("Add to Address &Book", "Aggiungi alla &Rubrica"));
}
static void home_page(struct tpl *t)
{
    begin(t, PAGE_STYLE, 252, 218, W32_TEXT("Home", "Abitazione"));
    label(t, 6, 6, 240, W32_TEXT("Enter home-related information about this contact here.", "Immettere qui le informazioni domestiche del contatto."));
    field(t, F(WAB_HOME_STREET), 6, 22, 70, 170, W32_TEXT("Street Address:", "Indirizzo:"));
    field(t, F(WAB_HOME_CITY), 6, 40, 70, 170, W32_TEXT("City:", "Citt\xe0:"));
    field(t, F(WAB_HOME_REGION), 6, 58, 70, 170, W32_TEXT("State/Province:", "Provincia:"));
    field(t, F(WAB_HOME_POSTAL), 6, 76, 70, 170, W32_TEXT("Zip Code:", "CAP:"));
    field(t, F(WAB_HOME_COUNTRY), 6, 94, 70, 170, W32_TEXT("Country:", "Paese:"));
    field(t, F(WAB_HOME_PHONE), 6, 118, 70, 170, W32_TEXT("Phone:", "Telefono:"));
    field(t, F(WAB_MOBILE), 6, 136, 70, 170, W32_TEXT("Cellular:", "Cellulare:"));
    field(t, F(WAB_HOME_PAGE), 6, 160, 70, 170, W32_TEXT("Personal Web Page:", "Pagina Web personale:"));
}
static void business_page(struct tpl *t)
{
    begin(t, PAGE_STYLE, 252, 218, W32_TEXT("Business", "Ufficio"));
    label(t, 6, 6, 240, W32_TEXT("Enter business-related information about this contact here.", "Immettere qui le informazioni di lavoro del contatto."));
    field(t, F(WAB_COMPANY), 6, 20, 70, 170, W32_TEXT("Company:", "Societ\xe0:"));
    field(t, F(WAB_TITLE), 6, 36, 70, 170, W32_TEXT("Job Title:", "Posizione:"));
    field(t, F(WAB_DEPARTMENT), 6, 52, 70, 170, W32_TEXT("Department:", "Reparto:"));
    field(t, F(WAB_WORK_STREET), 6, 68, 70, 170, W32_TEXT("Street Address:", "Indirizzo:"));
    field(t, F(WAB_WORK_CITY), 6, 84, 70, 170, W32_TEXT("City:", "Citt\xe0:"));
    field(t, F(WAB_WORK_REGION), 6, 100, 70, 170, W32_TEXT("State/Province:", "Provincia:"));
    field(t, F(WAB_WORK_POSTAL), 6, 116, 70, 170, W32_TEXT("Zip Code:", "CAP:"));
    field(t, F(WAB_WORK_COUNTRY), 6, 132, 70, 170, W32_TEXT("Country:", "Paese:"));
    field(t, F(WAB_BUSINESS_PHONE), 6, 148, 70, 170, W32_TEXT("Phone:", "Telefono:"));
    field(t, F(WAB_FAX), 6, 164, 70, 170, W32_TEXT("Fax:", "Fax:"));
    field(t, F(WAB_PAGER), 6, 180, 70, 170, W32_TEXT("Pager:", "Cercapersone:"));
    field(t, F(WAB_WORK_PAGE), 6, 196, 70, 170, W32_TEXT("Business Web Page:", "Pagina Web ufficio:"));
}
static void other_page(struct tpl *t)
{
    begin(t, PAGE_STYLE, 252, 218, W32_TEXT("Other", "Altro"));
    label(t, 6, 6, 240, W32_TEXT("Notes:", "Note:"));
    item(t, F(WAB_NOTES), EDIT, WS_TABSTOP | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_WANTRETURN, 6, 20, 240, 150, "");
}
int wab_ui_properties(HWND owner, struct wab_contact *c, int read_only, int add_button)
{
    uint8_t *raw = wab_heap(4 * TPL);
    if (!raw) return -1;
    struct tpl t[4] = {{raw, 0}, {raw + TPL, 0}, {raw + 2 * TPL, 0}, {raw + 3 * TPL, 0}};
    personal_page(&t[0], add_button); home_page(&t[1]); business_page(&t[2]); other_page(&t[3]);
    struct sheet s = {c, read_only, add_button, 0, 0};
    static const DLGPROC procs[4] = {personal_proc, home_proc, business_proc, other_proc};
    PROPSHEETPAGEA pages[4];
    for (unsigned i = 0; i < sizeof(pages); i++) ((uint8_t *)pages)[i] = 0;
    for (unsigned i = 0; i < 4; i++) {
        pages[i].dwSize = sizeof(pages[i]); pages[i].dwFlags = PSP_DLGINDIRECT; pages[i].pResource = t[i].p;
        pages[i].pfnDlgProc = procs[i]; pages[i].lParam = (LPARAM)&s;
    }
    PROPSHEETHEADERA hdr;
    for (unsigned i = 0; i < sizeof(hdr); i++) ((uint8_t *)&hdr)[i] = 0;
    char caption[140];
    const char *name = c->display[0] ? c->display : W32_TEXT("New Contact", "Nuovo contatto");
    uint32_t n = tlen(name); if (n > 96) n = 96;
    wab_bytes_copy(caption, name, n);
    const char *tail = W32_TEXT(" Properties", " - Propriet\xe0");
    wab_bytes_copy(caption + n, tail, tlen(tail) + 1);
    hdr.dwSize = sizeof(hdr); hdr.dwFlags = PSH_PROPSHEETPAGE | PSH_NOAPPLYNOW; hdr.hwndParent = owner;
    hdr.pszCaption = caption; hdr.nPages = 4; hdr.ppsp = pages;
    intptr_t r = PropertySheetA(&hdr);
    wab_heap_free(raw);
    if (r < 0) return -1;
    if (add_button) return s.added ? 2 : 0;
    return r > 0 && s.applied ? 1 : 0;
}

/* ---- group (distribution list) properties ---- */
enum { G_NAME = 1200, G_MEMBERS, G_REMOVE, G_SELECT };
struct group { char *name; char (*member)[256]; unsigned *count; const struct wab_ui_book *book; };
static void group_fill(HWND h, const struct group *g)
{
    lb(h, G_MEMBERS, LB_RESETCONTENT, 0, 0);
    for (unsigned i = 0; i < *g->count; i++) lb(h, G_MEMBERS, LB_ADDSTRING, 0, (LPARAM)g->member[i]);
}
static intptr_t W32API group_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    struct group *g = state(h);
    if (m == WM_INITDIALOG) { g = (void *)l; SetPropA(h, prop, g); SetDlgItemTextA(h, G_NAME, g->name); group_fill(h, g); return 1; }
    if (!g) return 0;
    if (m == WM_COMMAND && notice(w) == BN_CLICKED) {
        unsigned id = command(w);
        if (id == G_REMOVE) {
            int sel = (int)lb(h, G_MEMBERS, LB_GETCURSEL, 0, 0);
            if (sel >= 0 && (unsigned)sel < *g->count) {
                for (unsigned i = (unsigned)sel; i + 1 < *g->count; i++) wab_bytes_copy(g->member[i], g->member[i + 1], 256);
                --*g->count; group_fill(h, g);
            }
            return 1;
        }
        if (id == G_SELECT && g->book) {
            struct wab_ui_pick p = {0};
            const char *titles[1] = {W32_TEXT("Members", "Membri")};
            p.book = g->book; p.wells = 1; p.titles = titles; p.caption = W32_TEXT("Select Group Members", "Seleziona membri del gruppo");
            if (wab_ui_pick(h, &p) == 1)
                for (unsigned i = 0; i < p.chosen_count[0] && *g->count < WAB_MEMBERS; i++) {
                    const char *member = g->book->member[p.chosen[0][i]];
                    int dup = 0;
                    for (unsigned j = 0; j < *g->count && !dup; j++) dup = wab_bytes_equal(g->member[j], member, tlen(member) + 1);
                    if (!dup) { wab_bytes_copy(g->member[*g->count], member, tlen(member) + 1); ++*g->count; }
                }
            wab_ui_pick_free(&p);
            group_fill(h, g);
            return 1;
        }
        if (id == IDOK) {
            char name[96]; get_text(h, G_NAME, name, sizeof(name));
            unsigned at = 0; while (name[at] == ' ') at++;
            if (!name[at]) { SetFocus(GetDlgItem(h, G_NAME)); return 1; }   /* a group needs a name */
            wab_bytes_copy(g->name, name + at, tlen(name + at) + 1);
            EndDialog(h, 1); return 1;
        }
        if (id == IDCANCEL) { EndDialog(h, 0); return 1; }
    }
    if (m == WM_CLOSE) { EndDialog(h, 0); return 1; }
    if (m == WM_DESTROY) { RemovePropA(h, prop); return 0; }
    return 0;
}
int wab_ui_group(HWND owner, char name[96], char (*member)[256], unsigned *count, const struct wab_ui_book *book)
{
    struct tpl t = {wab_heap(TPL), 0};
    if (!t.p) return -1;
    begin(&t, DIALOG_STYLE, 252, 200, W32_TEXT("Group Properties", "Propriet\xe0 gruppo"));
    field(&t, G_NAME, 6, 8, 50, 190, W32_TEXT("Group Name:", "Nome gruppo:"));
    label(&t, 6, 28, 240, W32_TEXT("Group Members:", "Membri del gruppo:"));
    list(&t, G_MEMBERS, 6, 42, 180, 120);
    button(&t, G_SELECT, 192, 42, 54, W32_TEXT("Select &Members", "Seleziona &membri"));
    button(&t, G_REMOVE, 192, 60, 54, W32_TEXT("&Remove", "&Rimuovi"));
    item(&t, IDOK, BUTTON, WS_TABSTOP | BS_DEFPUSHBUTTON, 136, 178, 54, 14, "OK");
    button(&t, IDCANCEL, 192, 178, 54, W32_TEXT("Cancel", "Annulla"));
    struct group g = {name, member, count, book};
    intptr_t r = DialogBoxIndirectParamA(0, (DLGTEMPLATE *)t.p, owner, group_proc, (LPARAM)&g);
    wab_heap_free(t.p);
    return r < 0 ? -1 : (int)r;
}

/* ---- Select Recipients / Address Book ---- */
enum { A_TYPED = 1300, A_LIST, A_WELL_BUTTON = 1310, A_WELL = 1320, A_NEW = 1330, A_PROPERTIES };
struct pick_state { struct wab_ui_pick *p; int focus; };
static int matches_prefix(const char *label, const char *typed)
{
    for (const char *word = label; *word;) {                   /* any word of the entry starts with the typed text */
        unsigned i = 0;
        while (typed[i] && word[i] && (word[i] | 32) == (typed[i] | 32)) i++;
        if (!typed[i]) return 1;
        while (*word && *word != ' ' && *word != '<') word++;
        while (*word == ' ' || *word == '<') word++;
    }
    return !typed[0];
}
static void pick_fill(HWND h, struct pick_state *s)
{
    char typed[96]; get_text(h, A_TYPED, typed, sizeof(typed));
    lb(h, A_LIST, LB_RESETCONTENT, 0, 0);
    for (unsigned i = 0; i < s->p->book->count; i++) {
        if (!matches_prefix(s->p->book->label[i], typed)) continue;
        LRESULT at = lb(h, A_LIST, LB_ADDSTRING, 0, (LPARAM)s->p->book->label[i]);
        if (at >= 0) lb(h, A_LIST, LB_SETITEMDATA, (WPARAM)at, (LPARAM)i);
    }
    if (typed[0]) lb(h, A_LIST, LB_SETCURSEL, 0, 0);
}
static void wells_fill(HWND h, struct pick_state *s)
{
    for (unsigned k = 0; k < s->p->wells; k++) {
        lb(h, A_WELL + k, LB_RESETCONTENT, 0, 0);
        for (unsigned i = 0; i < s->p->chosen_count[k]; i++) lb(h, A_WELL + k, LB_ADDSTRING, 0, (LPARAM)s->p->book->label[s->p->chosen[k][i]]);
    }
}
static int selected(HWND h, struct pick_state *s)
{
    LRESULT sel = lb(h, A_LIST, LB_GETCURSEL, 0, 0);
    if (sel < 0) return -1;
    LRESULT index = lb(h, A_LIST, LB_GETITEMDATA, (WPARAM)sel, 0);
    return index >= 0 && (unsigned)index < s->p->book->count ? (int)index : -1;
}
static void choose(HWND h, struct pick_state *s, unsigned well)
{
    int i = selected(h, s);
    if (i < 0 || well >= s->p->wells || s->p->chosen_count[well] >= s->p->book->count) return;
    for (unsigned j = 0; j < s->p->chosen_count[well]; j++) if (s->p->chosen[well][j] == (unsigned)i) return;
    s->p->chosen[well][s->p->chosen_count[well]++] = (unsigned)i;
    wells_fill(h, s);
}
static intptr_t W32API pick_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    struct pick_state *s = state(h);
    if (m == WM_INITDIALOG) { s = (void *)l; SetPropA(h, prop, s); pick_fill(h, s); wells_fill(h, s); return 1; }
    if (!s) return 0;
    if (m != WM_COMMAND) {
        if (m == WM_CLOSE) { EndDialog(h, 0); return 1; }
        if (m == WM_DESTROY) RemovePropA(h, prop);
        return 0;
    }
    unsigned id = command(w), code = notice(w);
    if (id == A_TYPED && code == EN_CHANGE) { pick_fill(h, s); return 1; }
    if (id == A_LIST && code == LBN_DBLCLK) {
        if (s->p->wells) choose(h, s, (unsigned)s->focus);
        else if (s->p->properties) { int i = selected(h, s); if (i >= 0) s->p->properties(s->p->ctx, h, (unsigned)i); }
        return 1;
    }
    if (id >= A_WELL && id < A_WELL + s->p->wells && code == LBN_DBLCLK) {   /* a double-click removes a recipient */
        unsigned k = id - A_WELL; LRESULT sel = lb(h, id, LB_GETCURSEL, 0, 0);
        if (sel >= 0 && (unsigned)sel < s->p->chosen_count[k]) {
            for (unsigned i = (unsigned)sel; i + 1 < s->p->chosen_count[k]; i++) s->p->chosen[k][i] = s->p->chosen[k][i + 1];
            s->p->chosen_count[k]--; wells_fill(h, s);
        }
        return 1;
    }
    if (code != BN_CLICKED) return 0;
    if (id >= A_WELL_BUTTON && id < A_WELL_BUTTON + s->p->wells) { s->focus = (int)(id - A_WELL_BUTTON); choose(h, s, id - A_WELL_BUTTON); return 1; }
    if (id == A_NEW && s->p->new_contact) {
        if (s->p->new_contact(s->p->ctx, h) == 1) pick_fill(h, s);
        return 1;
    }
    if (id == A_PROPERTIES && s->p->properties) {
        int i = selected(h, s);
        if (i >= 0 && s->p->properties(s->p->ctx, h, (unsigned)i) == 1) { pick_fill(h, s); wells_fill(h, s); }
        return 1;
    }
    if (id == IDOK) { EndDialog(h, 1); return 1; }
    if (id == IDCANCEL) { EndDialog(h, 0); return 1; }
    return 0;
}
int wab_ui_pick(HWND owner, struct wab_ui_pick *p)
{
    if (p->wells > 3) p->wells = 3;
    for (unsigned k = 0; k < p->wells; k++)
        if (!p->chosen[k] && !(p->chosen[k] = wab_heap((p->book->count + 1) * (uint32_t)sizeof(unsigned)))) return -1;
    struct tpl t = {wab_heap(TPL), 0};
    if (!t.p) return -1;
    int wide = p->wells ? 1 : 0;
    begin(&t, DIALOG_STYLE, wide ? 390 : 250, 230, p->caption ? p->caption : wide ? W32_TEXT("Select Recipients", "Seleziona destinatari")
                                                                                : W32_TEXT("Address Book", "Rubrica"));
    label(&t, 6, 6, 170, W32_TEXT("Type name or select from list:", "Digitare il nome o selezionarlo dall'elenco:"));
    edit(&t, A_TYPED, 6, 20, 170);
    list(&t, A_LIST, 6, 38, wide ? 170 : 238, 150);
    button(&t, A_NEW, 6, 192, 70, W32_TEXT("&New Contact", "&Nuovo contatto"));
    button(&t, A_PROPERTIES, 82, 192, 70, W32_TEXT("P&roperties", "P&ropriet\xe0"));
    for (unsigned k = 0; k < p->wells; k++) {
        char title[64]; const char *src = p->titles && p->titles[k] ? p->titles[k] : "To";
        uint32_t n = tlen(src); if (n > 56) n = 56;
        wab_bytes_copy(title, src, n); wab_bytes_copy(title + n, ": ->", 5);
        button(&t, A_WELL_BUTTON + k, 182, 38 + (int)k * 52, 50, title);
        list(&t, A_WELL + k, 238, 38 + (int)k * 52, 146, 46);
    }
    if (wide) {
        item(&t, IDOK, BUTTON, WS_TABSTOP | BS_DEFPUSHBUTTON, 270, 210, 54, 14, "OK");
        button(&t, IDCANCEL, 330, 210, 54, W32_TEXT("Cancel", "Annulla"));
    } else button(&t, IDCANCEL, 190, 210, 54, W32_TEXT("Close", "Chiudi"));
    struct pick_state s = {p, (int)(p->focus < p->wells ? p->focus : 0)};
    intptr_t r = DialogBoxIndirectParamA(0, (DLGTEMPLATE *)t.p, owner, pick_proc, (LPARAM)&s);
    wab_heap_free(t.p);
    return r < 0 ? -1 : (int)r;
}
void wab_ui_pick_free(struct wab_ui_pick *p)
{ for (unsigned k = 0; k < 3; k++) { wab_heap_free(p->chosen[k]); p->chosen[k] = 0; p->chosen_count[k] = 0; } }

/* ---- Find People ---- */
enum { N_NAME = 1400, N_MAIL, N_ADDRESS, N_PHONE, N_OTHER, N_FIND = 1410, N_CLEAR, N_RESULTS, N_PROPERTIES };
struct find_state { struct wab_ui_find *f; };
static intptr_t W32API find_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    struct find_state *s = state(h);
    if (m == WM_INITDIALOG) { s = (void *)l; SetPropA(h, prop, s); return 1; }
    if (!s) return 0;
    if (m == WM_CLOSE) { EndDialog(h, 0); return 1; }
    if (m == WM_DESTROY) { RemovePropA(h, prop); return 0; }
    if (m != WM_COMMAND) return 0;
    unsigned id = command(w), code = notice(w);
    struct wab_ui_find *f = s->f;
    if ((id == N_PROPERTIES && code == BN_CLICKED) || (id == N_RESULTS && code == LBN_DBLCLK)) {
        LRESULT sel = lb(h, N_RESULTS, LB_GETCURSEL, 0, 0);
        if (sel >= 0 && (unsigned)sel < f->found && f->properties) f->properties(f->ctx, h, f->result[sel]);
        return 1;
    }
    if (code != BN_CLICKED) return 0;
    if (id == N_CLEAR) {
        for (unsigned i = 0; i < 5; i++) SetDlgItemTextA(h, (int)(N_NAME + i), "");
        lb(h, N_RESULTS, LB_RESETCONTENT, 0, 0); f->found = 0; return 1;
    }
    if (id == N_FIND) {
        for (unsigned i = 0; i < 5; i++) get_text(h, N_NAME + i, f->criteria[i], sizeof(f->criteria[i]));
        f->found = f->search ? f->search(f->ctx, f) : 0;
        lb(h, N_RESULTS, LB_RESETCONTENT, 0, 0);
        for (unsigned i = 0; i < f->found; i++) lb(h, N_RESULTS, LB_ADDSTRING, 0, (LPARAM)f->book->label[f->result[i]]);
        if (f->found) lb(h, N_RESULTS, LB_SETCURSEL, 0, 0);
        return 1;
    }
    if (id == IDCANCEL) { EndDialog(h, 0); return 1; }
    return 0;
}
int wab_ui_find(HWND owner, struct wab_ui_find *f)
{
    struct tpl t = {wab_heap(TPL), 0};
    if (!t.p) return -1;
    begin(&t, DIALOG_STYLE, 300, 230, W32_TEXT("Find People", "Trova persone"));
    label(&t, 6, 6, 50, W32_TEXT("Look in:", "Cerca in:")); label(&t, 60, 6, 160, W32_TEXT("Address Book", "Rubrica"));
    field(&t, N_NAME, 6, 22, 50, 170, W32_TEXT("Name:", "Nome:"));
    field(&t, N_MAIL, 6, 40, 50, 170, W32_TEXT("E-mail:", "E-mail:"));
    field(&t, N_ADDRESS, 6, 58, 50, 170, W32_TEXT("Address:", "Indirizzo:"));
    field(&t, N_PHONE, 6, 76, 50, 170, W32_TEXT("Phone:", "Telefono:"));
    field(&t, N_OTHER, 6, 94, 50, 170, W32_TEXT("Other:", "Altro:"));
    item(&t, N_FIND, BUTTON, WS_TABSTOP | BS_DEFPUSHBUTTON, 236, 22, 58, 14, W32_TEXT("&Find Now", "&Trova"));
    button(&t, N_CLEAR, 236, 40, 58, W32_TEXT("C&lear All", "&Cancella"));
    button(&t, IDCANCEL, 236, 58, 58, W32_TEXT("Close", "Chiudi"));
    list(&t, N_RESULTS, 6, 116, 224, 104);
    button(&t, N_PROPERTIES, 236, 116, 58, W32_TEXT("&Properties", "&Propriet\xe0"));
    struct find_state s = {f};
    intptr_t r = DialogBoxIndirectParamA(0, (DLGTEMPLATE *)t.p, owner, find_proc, (LPARAM)&s);
    wab_heap_free(t.p);
    return r < 0 ? -1 : (int)r;
}

/* ---- Import's Open dialog (comdlg32, loaded on use as gdi32's Print to File) ---- */
struct openfile {
    DWORD size; HWND owner; HANDLE instance; const char *filter; char *custom; DWORD max_custom, index; char *file; DWORD max_file;
    char *title; DWORD max_title; const char *directory, *caption; DWORD flags; uint16_t offset, extension;
    const char *default_extension; intptr_t user; void *hook; const char *template_name;
};
#ifndef W32_HOST_MODEL
_Static_assert(sizeof(struct openfile) == 76, "Windows 98 OPENFILENAME v4");
#endif
typedef BOOL (W32API *OPEN_FILE)(struct openfile *);
HRESULT wab_open_dialog(HWND owner, char *out, uint32_t cap)
{
    void *module = LoadLibraryA("comdlg32.dll");
    OPEN_FILE open = module ? (OPEN_FILE)GetProcAddress(module, "GetOpenFileNameA") : 0;
    if (!open || cap < 260) return MAPI_E_NO_SUPPORT;
    struct openfile o;
    for (unsigned i = 0; i < sizeof(o); i++) ((uint8_t *)&o)[i] = 0;
    out[0] = 0;
    o.size = sizeof(o); o.owner = owner; o.file = out; o.max_file = cap; o.index = 1;
    o.filter = W32_TEXT("Address Book Files (*.wab)\0*.wab\0All Files (*.*)\0*.*\0\0", "File della Rubrica (*.wab)\0*.wab\0Tutti i file (*.*)\0*.*\0\0");
    o.caption = W32_TEXT("Select Address Book File to Import from", "Seleziona il file della Rubrica da importare");
    o.default_extension = "wab";
    o.flags = 0x81804;                                  /* Explorer, file must exist, path must exist, hide read-only */
    if (!open(&o) || !out[0]) return MAPI_E_USER_CANCEL;
    return S_OK;
}
