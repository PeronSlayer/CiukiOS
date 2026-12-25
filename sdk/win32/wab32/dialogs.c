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
extern BOOL W32API RemoveDirectoryA(const char *);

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
struct entry_extra;
struct sheet { struct wab_contact *c; int read_only, add_button, added, applied; struct entry_extra *extra; };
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
    field(t, F(WAB_NICKNAME), 124, 40, 34, 88, W32_TEXT("Nickname:", "Alternativo:"));
    field(t, P_DISPLAY, 6, 58, 30, 206, W32_TEXT("Display:", "Visualizzato:"));
    field(t, P_NEWMAIL, 6, 80, 54, 128, W32_TEXT("E-Mail Addresses:", "Posta elettronica:"));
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
static intptr_t W32API netmeeting_proc(HWND, UINT, WPARAM, LPARAM);
static intptr_t W32API ids_proc(HWND, UINT, WPARAM, LPARAM);
static void netmeeting_page(struct tpl *);
static void ids_page(struct tpl *);
int wab_ui_properties(HWND owner, struct wab_contact *c, int read_only, int add_button, struct entry_extra *extra)
{
    uint8_t *raw = wab_heap(6 * TPL);
    if (!raw || !extra) { wab_heap_free(raw); return -1; }
    struct tpl t[6] = {{raw, 0}, {raw + TPL, 0}, {raw + 2 * TPL, 0}, {raw + 3 * TPL, 0}, {raw + 4 * TPL, 0}, {raw + 5 * TPL, 0}};
    personal_page(&t[0], add_button); home_page(&t[1]); business_page(&t[2]); other_page(&t[3]); netmeeting_page(&t[4]); ids_page(&t[5]);
    struct sheet s = {c, read_only, add_button, 0, 0, extra};
    static const DLGPROC procs[6] = {personal_proc, home_proc, business_proc, other_proc, netmeeting_proc, ids_proc};
    PROPSHEETPAGEA pages[6];
    for (unsigned i = 0; i < sizeof(pages); i++) ((uint8_t *)pages)[i] = 0;
    for (unsigned i = 0; i < 6; i++) {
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
    hdr.pszCaption = caption; hdr.nPages = 6; hdr.ppsp = pages;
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
    if (m == WM_INITDIALOG) {
        s = (void *)l; SetPropA(h, prop, s);
        for (unsigned i = 0; i < s->f->found; i++) lb(h, N_RESULTS, LB_ADDSTRING, 0, (LPARAM)s->f->book->label[s->f->result[i]]);   /* LDAPUrl's results */
        if (s->f->found) lb(h, N_RESULTS, LB_SETCURSEL, 0, 0);
        return 1;
    }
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
    begin(&t, DIALOG_STYLE, 300, 230, W32_TEXT("Find People", "Trova contatti"));
    label(&t, 6, 6, 50, W32_TEXT("Look in:", "Cerca in:")); label(&t, 60, 6, 160, f->look_in ? f->look_in : W32_TEXT("Address Book", "Rubrica"));
    field(&t, N_NAME, 6, 22, 70, 150, W32_TEXT("Name:", "Nome:"));
    field(&t, N_MAIL, 6, 40, 70, 150, W32_TEXT("E-mail:", "Posta elettronica:"));
    field(&t, N_ADDRESS, 6, 58, 70, 150, W32_TEXT("Address:", "Indirizzo:"));
    field(&t, N_PHONE, 6, 76, 70, 150, W32_TEXT("Phone:", "Telefono:"));
    field(&t, N_OTHER, 6, 94, 70, 150, W32_TEXT("Other:", "Altro:"));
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

/* ---- NetMeeting and Digital IDs pages (fx-gap61 round 4) ----
 * The Windows 98 Address Book Properties sheet of a contact ends with the
 * NetMeeting tab (conferencing servers and addresses, a default and a
 * backup server, Call Now) and the Digital IDs tab (the certificates used
 * to send this contact encrypted mail: Properties, Remove, Set as Default,
 * Import, Export). The contact record has no room for them (1 KB of
 * details), so they live beside the store under the contact's stable entry
 * id, <book>\entries\<id>\ (conf.tsv; ids.tsv and <n>.cer, DER X.509 as
 * Import reads it, PEM accepted), written when the sheet's OK is pressed
 * and removed with the contact. Call Now needs NetMeeting, which CiukiOS
 * does not have: the button stays disabled. Certificates: X.509 DER
 * (ITU-T X.509, RFC 5280 4.1: tbsCertificate version, serialNumber,
 * signature, issuer, validity, subject; names as RFC 4514 attribute values,
 * commonName 2.5.4.3), PEM armour of RFC 7468. */
#define CONF_MAX 8
#define CERT_MAX 8
#define CERT_BYTES 16384u
struct conf { char server[128], address[128]; };
struct cert { uint8_t *der; uint32_t size; char subject[128], issuer[128], from[16], to[16], serial[64]; };
struct entry_extra {
    char folder[300];                         /* <book>\entries\<id>; "" for an entry without an id yet */
    unsigned confs, certs; int conf_default, conf_backup, changed;
    struct conf conf[CONF_MAX];
    struct cert cert[CERT_MAX];               /* the default first */
};
static void sjoin2(char *out, uint32_t cap, const char *a, const char *b)
{
    uint32_t x = tlen(a), y = tlen(b);
    if (x + y + 2 > cap) { out[0] = 0; return; }
    wab_bytes_copy(out, a, x); out[x] = '\\'; wab_bytes_copy(out + x + 1, b, y + 1);
}
static void decimal_text(char *out, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); int i = 0; while (n) out[i++] = t[--n]; out[i] = 0; }
static int entry_folder(const char *dir, uint32_t id, char out[300])
{
    char number[16], entries[300];
    out[0] = 0;
    if (!dir || !dir[0] || !id) return -1;
    decimal_text(number, id); sjoin2(entries, sizeof(entries), dir, "entries");
    if (!entries[0]) return -1;
    sjoin2(out, 300, entries, number);
    return out[0] ? 0 : -1;
}

/* ---- X.509 (DER) ---- */
static int der(const uint8_t *p, uint32_t n, uint32_t *at, uint8_t *tag, const uint8_t **value, uint32_t *len)
{
    if (*at + 2 > n) return -1;
    *tag = p[(*at)++];
    uint32_t l = p[(*at)++];
    if (l & 0x80) {
        unsigned k = l & 0x7f; if (!k || k > 3 || *at + k > n) return -1;
        l = 0; while (k--) l = l << 8 | p[(*at)++];
    }
    if (l > n - *at) return -1;
    *value = p + *at; *len = l; *at += l;
    return 0;
}
/* A name's commonName, else its organization, else its first value (as UTF-8). */
static void x509_name(const uint8_t *p, uint32_t n, char *out, uint32_t cap)
{
    out[0] = 0; int rank = 3;
    for (uint32_t at = 0; at < n;) {
        uint8_t tag; const uint8_t *set; uint32_t setn;
        if (der(p, n, &at, &tag, &set, &setn) || tag != 0x31) return;
        for (uint32_t i = 0; i < setn;) {
            const uint8_t *atv, *oid, *v; uint32_t atvn, oidn, vn, j = 0;
            if (der(set, setn, &i, &tag, &atv, &atvn) || tag != 0x30 || der(atv, atvn, &j, &tag, &oid, &oidn) || tag != 6 || der(atv, atvn, &j, &tag, &v, &vn)) return;
            int r = oidn == 3 && oid[0] == 0x55 && oid[1] == 4 ? (oid[2] == 3 ? 0 : oid[2] == 10 ? 1 : 2) : 2;
            if (r >= rank) continue;
            rank = r; uint32_t o = 0;
            if (tag == 0x1e) {                                   /* BMPString: UTF-16BE, BMP only */
                for (uint32_t k = 0; k + 1 < vn && o + 4 < cap; k += 2) {
                    unsigned c = (unsigned)v[k] << 8 | v[k + 1];
                    if (c < 0x80) out[o++] = (char)c;
                    else if (c < 0x800) { out[o++] = (char)(0xc0 | c >> 6); out[o++] = (char)(0x80 | (c & 63)); }
                    else { out[o++] = (char)(0xe0 | c >> 12); out[o++] = (char)(0x80 | ((c >> 6) & 63)); out[o++] = (char)(0x80 | (c & 63)); }
                }
            } else for (uint32_t k = 0; k < vn && o + 1 < cap; k++) out[o++] = (char)v[k];
            out[o] = 0;
            for (char *c = out; *c; c++) if ((unsigned char)*c < 32 || *c == 127) *c = ' ';
        }
    }
}
static void x509_time(uint8_t tag, const uint8_t *v, uint32_t n, char out[16])
{
    out[0] = 0;
    if ((tag == 0x17 && n >= 6) || (tag == 0x18 && n >= 8)) {
        char y[5];
        if (tag == 0x17) { y[0] = v[0] < '5' ? '2' : '1'; y[1] = v[0] < '5' ? '0' : '9'; y[2] = (char)v[0]; y[3] = (char)v[1]; v += 2; }
        else { for (int i = 0; i < 4; i++) y[i] = (char)v[i]; v += 4; }
        y[4] = 0;
        wab_bytes_copy(out, y, 4); out[4] = '-'; out[5] = (char)v[0]; out[6] = (char)v[1]; out[7] = '-'; out[8] = (char)v[2]; out[9] = (char)v[3]; out[10] = 0;
        for (int i = 0; i < 10; i++) if (i != 4 && i != 7 && (out[i] < '0' || out[i] > '9')) { out[0] = 0; return; }
    }
}
/* 0 a certificate (its fields filled), -1 not one. */
static int x509_read(struct cert *c)
{
    const uint8_t *cert, *tbs, *v; uint32_t certn, tbsn, vn, at = 0, i = 0; uint8_t tag;
    if (der(c->der, c->size, &at, &tag, &cert, &certn) || tag != 0x30 || at != c->size) return -1;
    if (der(cert, certn, &i, &tag, &tbs, &tbsn) || tag != 0x30) return -1;
    uint32_t j = 0;
    if (der(tbs, tbsn, &j, &tag, &v, &vn)) return -1;
    if (tag == 0xa0 && der(tbs, tbsn, &j, &tag, &v, &vn)) return -1;     /* [0] version */
    if (tag != 2 || !vn) return -1;                                       /* serialNumber */
    static const char HEX[] = "0123456789ABCDEF";
    uint32_t o = 0;
    for (uint32_t k = 0; k < vn && o + 3 < sizeof(c->serial); k++) { c->serial[o++] = HEX[v[k] >> 4]; c->serial[o++] = HEX[v[k] & 15]; }
    c->serial[o] = 0;
    if (der(tbs, tbsn, &j, &tag, &v, &vn) || tag != 0x30) return -1;    /* signature */
    if (der(tbs, tbsn, &j, &tag, &v, &vn) || tag != 0x30) return -1;    /* issuer */
    x509_name(v, vn, c->issuer, sizeof(c->issuer));
    if (der(tbs, tbsn, &j, &tag, &v, &vn) || tag != 0x30) return -1;    /* validity */
    uint32_t k = 0; const uint8_t *t; uint32_t tn;
    if (der(v, vn, &k, &tag, &t, &tn)) return -1;
    x509_time(tag, t, tn, c->from);
    if (der(v, vn, &k, &tag, &t, &tn)) return -1;
    x509_time(tag, t, tn, c->to);
    if (der(tbs, tbsn, &j, &tag, &v, &vn) || tag != 0x30) return -1;    /* subject */
    x509_name(v, vn, c->subject, sizeof(c->subject));
    return c->from[0] && c->to[0] ? 0 : -1;
}
static int b64v(int c) { return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1; }
/* A certificate file: DER, or PEM ("-----BEGIN CERTIFICATE-----"); the DER bytes into c. */
static int cert_load(const char *data, uint32_t n, struct cert *c)
{
    for (uint32_t i = 0; i < sizeof(*c); i++) ((uint8_t *)c)[i] = 0;
    static const char begin_line[] = "-----BEGIN CERTIFICATE-----";
    uint32_t start = 0;
    while (start + sizeof(begin_line) - 1 <= n && !wab_bytes_equal(data + start, begin_line, sizeof(begin_line) - 1)) start++;
    if (start + sizeof(begin_line) - 1 <= n) {
        if (!(c->der = wab_heap(n))) return -1;
        unsigned acc = 0, bits = 0;
        for (uint32_t i = start + sizeof(begin_line) - 1; i < n && data[i] != '-'; i++) {
            int v = b64v((unsigned char)data[i]); if (v < 0) continue;
            acc = acc << 6 | (unsigned)v; bits += 6;
            if (bits >= 8) { bits -= 8; c->der[c->size++] = (uint8_t)(acc >> bits); acc &= (1u << bits) - 1; }
        }
    } else {
        if (!n || n > CERT_BYTES || !(c->der = wab_heap(n))) return -1;
        wab_bytes_copy(c->der, data, n); c->size = n;
    }
    if (x509_read(c)) { wab_heap_free(c->der); c->der = 0; return -1; }
    return 0;
}

/* ---- the entry's side files ---- */
#define CONF_HEADER "CiukiOS Conferencing 1\n"
#define IDS_HEADER "CiukiOS Digital IDs 1\n"
static int text_field(const char *s) { for (; *s; s++) if ((unsigned char)*s < 32 || *s == 127) return 0; return 1; }
struct entry_extra *wab_extra_open(const char *dir, uint32_t id)
{
    struct entry_extra *x = wab_heap(sizeof(*x));
    if (!x) return 0;
    x->conf_default = x->conf_backup = -1;
    if (entry_folder(dir, id, x->folder)) return x;
    char path[320]; char *data; uint32_t n;
    sjoin2(path, sizeof(path), x->folder, "conf.tsv");
    if (path[0] && !wab_read_file(path, &data, &n, 8192) && data) {
        if (n >= tlen(CONF_HEADER) && wab_bytes_equal(data, CONF_HEADER, tlen(CONF_HEADER)))
            for (char *line = data + tlen(CONF_HEADER); *line;) {
                char *end = line; while (*end && *end != '\n') end++;
                char *tab = line; while (tab < end && *tab != '\t') tab++;
                char save = *end; *end = 0;
                if (tab < end) {
                    *tab = 0;
                    if (!wab_bytes_equal(line, "default", 8) && !wab_bytes_equal(line, "backup", 7) && x->confs < CONF_MAX
                        && tlen(line) < 128 && tlen(tab + 1) < 128 && line[0] && tab[1]) {
                        wab_bytes_copy(x->conf[x->confs].server, line, tlen(line) + 1); wab_bytes_copy(x->conf[x->confs].address, tab + 1, tlen(tab + 1) + 1); x->confs++;
                    } else if (tab[1] >= '0' && tab[1] <= '9' && !tab[2]) {
                        if (wab_bytes_equal(line, "default", 8)) x->conf_default = tab[1] - '0'; else if (wab_bytes_equal(line, "backup", 7)) x->conf_backup = tab[1] - '0';
                    }
                }
                *end = save; line = *end ? end + 1 : end;
            }
        wab_heap_free(data);
    }
    if (x->conf_default >= (int)x->confs) x->conf_default = -1;
    if (x->conf_backup >= (int)x->confs) x->conf_backup = -1;
    sjoin2(path, sizeof(path), x->folder, "ids.tsv");
    if (path[0] && !wab_read_file(path, &data, &n, 4096) && data) {
        if (n >= tlen(IDS_HEADER) && wab_bytes_equal(data, IDS_HEADER, tlen(IDS_HEADER)))
            for (char *line = data + tlen(IDS_HEADER); *line && x->certs < CERT_MAX;) {
                char *end = line; while (*end && *end != '\n') end++;
                char save = *end; *end = 0;
                char file[320]; char *bytes; uint32_t size;
                sjoin2(file, sizeof(file), x->folder, line);
                if (file[0] && line[0] && !wab_read_file(file, &bytes, &size, CERT_BYTES) && bytes) {
                    if (!cert_load(bytes, size, &x->cert[x->certs])) x->certs++;
                    wab_heap_free(bytes);
                }
                *end = save; line = *end ? end + 1 : end;
            }
        wab_heap_free(data);
    }
    return x;
}
void wab_extra_close(struct entry_extra *x)
{
    if (!x) return;
    for (unsigned i = 0; i < x->certs; i++) wab_heap_free(x->cert[i].der);
    wab_heap_free(x);
}
static void cert_file(char *out, unsigned i) { char n[12]; decimal_text(n, i + 1); uint32_t k = tlen(n); wab_bytes_copy(out, n, k); wab_bytes_copy(out + k, ".cer", 5); }
void wab_extra_remove(const char *dir, uint32_t id)
{
    char folder[300], path[320], leaf[16];
    if (entry_folder(dir, id, folder)) return;
    sjoin2(path, sizeof(path), folder, "conf.tsv"); DeleteFileA(path);
    sjoin2(path, sizeof(path), folder, "ids.tsv"); DeleteFileA(path);
    for (unsigned i = 0; i < 2 * CERT_MAX; i++) { cert_file(leaf, i); sjoin2(path, sizeof(path), folder, leaf); DeleteFileA(path); }
    RemoveDirectoryA(folder);
}
int wab_extra_save(struct entry_extra *x, const char *dir, uint32_t id)
{
    if (!x->changed) return 0;
    if (!x->folder[0] && entry_folder(dir, id, x->folder)) return -1;
    char path[320], leaf[16];
    wab_make_dirs(x->folder);
    char *text = wab_heap(CONF_MAX * 260 + 128);
    if (!text) return -1;
    uint32_t o = tlen(CONF_HEADER); wab_bytes_copy(text, CONF_HEADER, o);
    if (x->conf_default >= 0) { wab_bytes_copy(text + o, "default\t", 8); o += 8; text[o++] = (char)('0' + x->conf_default); text[o++] = '\n'; }
    if (x->conf_backup >= 0) { wab_bytes_copy(text + o, "backup\t", 7); o += 7; text[o++] = (char)('0' + x->conf_backup); text[o++] = '\n'; }
    for (unsigned i = 0; i < x->confs; i++) {
        uint32_t a = tlen(x->conf[i].server), b = tlen(x->conf[i].address);
        wab_bytes_copy(text + o, x->conf[i].server, a); o += a; text[o++] = '\t';
        wab_bytes_copy(text + o, x->conf[i].address, b); o += b; text[o++] = '\n';
    }
    sjoin2(path, sizeof(path), x->folder, "conf.tsv");
    int bad = !path[0] || wab_write_file(path, text, o);
    o = tlen(IDS_HEADER); wab_bytes_copy(text, IDS_HEADER, o);
    for (unsigned i = 0; !bad && i < x->certs; i++) {
        cert_file(leaf, i); sjoin2(path, sizeof(path), x->folder, leaf);
        bad = !path[0] || wab_write_file(path, x->cert[i].der, x->cert[i].size);
        uint32_t k = tlen(leaf); wab_bytes_copy(text + o, leaf, k); o += k; text[o++] = '\n';
    }
    for (unsigned i = x->certs; !bad && i < 2 * CERT_MAX; i++) { cert_file(leaf, i); sjoin2(path, sizeof(path), x->folder, leaf); DeleteFileA(path); }
    sjoin2(path, sizeof(path), x->folder, "ids.tsv");
    if (!bad) bad = !path[0] || wab_write_file(path, text, o);
    wab_heap_free(text);
    if (!bad) x->changed = 0;
    return bad ? -1 : 0;
}

/* ---- NetMeeting page ---- */
enum { M_SERVER = 1450, M_ADDRESS, M_ADD, M_LIST, M_EDIT, M_REMOVE, M_DEFAULT, M_BACKUP, M_CALL };
static void conf_fill(HWND h, const struct entry_extra *x)
{
    lb(h, M_LIST, LB_RESETCONTENT, 0, 0);
    for (unsigned i = 0; i < x->confs; i++) {
        char line[300]; uint32_t o = 0, k = tlen(x->conf[i].address);
        wab_bytes_copy(line, x->conf[i].address, k); o = k;
        line[o++] = ' '; line[o++] = '(';
        k = tlen(x->conf[i].server); wab_bytes_copy(line + o, x->conf[i].server, k); o += k; line[o++] = ')';
        const char *mark = (int)i == x->conf_default ? W32_TEXT(" (Default Server)", " (Server predefinito)") : (int)i == x->conf_backup ? W32_TEXT(" (Backup Server)", " (Server di riserva)") : "";
        k = tlen(mark); wab_bytes_copy(line + o, mark, k + 1);
        lb(h, M_LIST, LB_ADDSTRING, 0, (LPARAM)line);
    }
}
static void conf_drop(struct entry_extra *x, unsigned at)
{
    for (unsigned i = at; i + 1 < x->confs; i++) x->conf[i] = x->conf[i + 1];
    x->confs--;
    if (x->conf_default == (int)at) x->conf_default = -1; else if (x->conf_default > (int)at) x->conf_default--;
    if (x->conf_backup == (int)at) x->conf_backup = -1; else if (x->conf_backup > (int)at) x->conf_backup--;
}
static intptr_t W32API netmeeting_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    struct sheet *s = state(h);
    if (m == WM_INITDIALOG) {
        s = (struct sheet *)((PROPSHEETPAGEA *)l)->lParam;
        SetPropA(h, prop, s);
        conf_fill(h, s->extra);
        EnableWindow(GetDlgItem(h, M_CALL), 0);                           /* NetMeeting is not installed */
        if (s->read_only) {
            static const unsigned off[] = {M_ADD, M_EDIT, M_REMOVE, M_DEFAULT, M_BACKUP};
            for (unsigned i = 0; i < COUNT(off); i++) EnableWindow(GetDlgItem(h, (int)off[i]), 0);
            SendDlgItemMessageA(h, M_SERVER, EM_SETREADONLY, 1, 0); SendDlgItemMessageA(h, M_ADDRESS, EM_SETREADONLY, 1, 0);
        }
        return 1;
    }
    if (!s) return 0;
    struct entry_extra *x = s->extra;
    if (m == WM_COMMAND && notice(w) == BN_CLICKED && !s->read_only) {
        unsigned id = command(w);
        int sel = (int)lb(h, M_LIST, LB_GETCURSEL, 0, 0);
        if (id == M_ADD) {
            struct conf c; get_text(h, M_SERVER, c.server, sizeof(c.server)); get_text(h, M_ADDRESS, c.address, sizeof(c.address));
            if (!c.server[0] || !c.address[0] || !text_field(c.server) || !text_field(c.address) || x->confs >= CONF_MAX) return 1;
            x->conf[x->confs++] = c; x->changed = 1;
            if (x->conf_default < 0) x->conf_default = (int)x->confs - 1;    /* the first server is the default */
            SetDlgItemTextA(h, M_SERVER, ""); SetDlgItemTextA(h, M_ADDRESS, "");
        } else if (sel < 0 || sel >= (int)x->confs) return 1;
        else if (id == M_EDIT) {                                         /* back into the fields, to change and Add again */
            SetDlgItemTextA(h, M_SERVER, x->conf[sel].server); SetDlgItemTextA(h, M_ADDRESS, x->conf[sel].address);
            conf_drop(x, (unsigned)sel); x->changed = 1;
        } else if (id == M_REMOVE) { conf_drop(x, (unsigned)sel); x->changed = 1; }
        else if (id == M_DEFAULT) { if (x->conf_backup == sel) x->conf_backup = -1; x->conf_default = sel; x->changed = 1; }
        else if (id == M_BACKUP) { if (x->conf_default == sel) x->conf_default = -1; x->conf_backup = sel; x->changed = 1; }
        else return 1;
        conf_fill(h, x);
        return 1;
    }
    if (m == WM_NOTIFY && ((const NMHDR *)l)->code == (UINT)PSN_APPLY) { s->applied = 1; return 1; }
    if (m == WM_DESTROY) { RemovePropA(h, prop); return 0; }
    return 0;
}
static void netmeeting_page(struct tpl *t)
{
    begin(t, PAGE_STYLE, 252, 218, "NetMeeting");
    label(t, 6, 6, 240, W32_TEXT("Enter the conferencing servers and addresses used to call this contact.", "Immettere i server e gli indirizzi di conferenza usati per chiamare il contatto."));
    field(t, M_SERVER, 6, 24, 84, 156, W32_TEXT("Conferencing Server:", "Server di conferenza:"));
    field(t, M_ADDRESS, 6, 42, 84, 100, W32_TEXT("Conferencing Address:", "Indirizzo di conferenza:"));
    button(t, M_ADD, 192, 42, 54, W32_TEXT("&Add", "&Aggiungi"));
    label(t, 6, 62, 180, W32_TEXT("Servers:", "Server:"));
    list(t, M_LIST, 6, 74, 180, 90);
    button(t, M_EDIT, 192, 74, 54, W32_TEXT("&Edit", "&Modifica"));
    button(t, M_REMOVE, 192, 92, 54, W32_TEXT("&Remove", "&Rimuovi"));
    button(t, M_DEFAULT, 192, 110, 54, W32_TEXT("Set as &Default", "&Predefinito"));
    button(t, M_BACKUP, 192, 128, 54, W32_TEXT("Set as &Backup", "Di &riserva"));
    button(t, M_CALL, 192, 150, 54, W32_TEXT("&Call Now", "&Chiama"));
}

/* ---- Digital IDs page ---- */
enum { I_EMAIL = 1500, I_LIST, I_PROPS, I_REMOVE, I_DEFAULT, I_IMPORT, I_EXPORT, I_STATUS, D_SUBJECT = 1520, D_ISSUER, D_FROM, D_TO, D_SERIAL };
static void ids_fill(HWND h, const struct entry_extra *x)
{
    lb(h, I_LIST, LB_RESETCONTENT, 0, 0);
    for (unsigned i = 0; i < x->certs; i++) {
        char line[200]; uint32_t o = 0, k = tlen(x->cert[i].subject);
        if (k > 120) k = 120;
        wab_bytes_copy(line, x->cert[i].subject, k); o = k;
        const char *mark = i ? "" : W32_TEXT(" (Default)", " (Predefinito)");
        k = tlen(mark); wab_bytes_copy(line + o, mark, k + 1);
        lb(h, I_LIST, LB_ADDSTRING, 0, (LPARAM)line);
    }
}
static intptr_t W32API cert_details_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_INITDIALOG) {
        const struct cert *c = (const struct cert *)l;
        SetDlgItemTextA(h, D_SUBJECT, c->subject); SetDlgItemTextA(h, D_ISSUER, c->issuer); SetDlgItemTextA(h, D_FROM, c->from);
        SetDlgItemTextA(h, D_TO, c->to); SetDlgItemTextA(h, D_SERIAL, c->serial);
        return 1;
    }
    if ((m == WM_COMMAND && command(w) == IDOK && notice(w) == BN_CLICKED) || m == WM_CLOSE) { EndDialog(h, 1); return 1; }
    (void)l;
    return 0;
}
static void cert_details(HWND owner, const struct cert *c)
{
    struct tpl t = {wab_heap(TPL), 0};
    if (!t.p) return;
    begin(&t, DIALOG_STYLE, 240, 110, W32_TEXT("Digital ID Properties", "Propriet\xe0 dell'ID digitale"));
    static const char *const en[5] = {"Issued to:", "Issued by:", "Valid from:", "Valid to:", "Serial number:"};
    static const char *const it[5] = {"Rilasciato a:", "Rilasciato da:", "Valido dal:", "Valido fino al:", "Numero di serie:"};
    for (unsigned i = 0; i < 5; i++) { label(&t, 6, 6 + 16 * (int)i, 60, W32_TEXT(en[i], it[i])); item(&t, D_SUBJECT + i, STATIC, 0, 68, 8 + 16 * (int)i, 166, 10, ""); }
    button(&t, IDOK, 184, 90, 50, "OK");
    DialogBoxIndirectParamA(0, (DLGTEMPLATE *)t.p, owner, cert_details_proc, (LPARAM)c);
    wab_heap_free(t.p);
}
/* comdlg32's Open and Save As for certificate files (loaded on use, as the .wab Open dialog). */
static int cert_dialog(HWND owner, int save, char *out, uint32_t cap)
{
    void *module = LoadLibraryA("comdlg32.dll");
    OPEN_FILE run = module ? (OPEN_FILE)GetProcAddress(module, save ? "GetSaveFileNameA" : "GetOpenFileNameA") : 0;
    if (!run || cap < 260) return -1;
    struct openfile o;
    for (unsigned i = 0; i < sizeof(o); i++) ((uint8_t *)&o)[i] = 0;
    out[0] = 0;
    o.size = sizeof(o); o.owner = owner; o.file = out; o.max_file = cap; o.index = 1;
    o.filter = W32_TEXT("Digital ID Files (*.cer;*.crt;*.der)\0*.cer;*.crt;*.der\0All Files (*.*)\0*.*\0\0",
                        "File di ID digitale (*.cer;*.crt;*.der)\0*.cer;*.crt;*.der\0Tutti i file (*.*)\0*.*\0\0");
    o.caption = save ? W32_TEXT("Export Digital ID", "Esporta ID digitale") : W32_TEXT("Import Digital ID", "Importa ID digitale");
    o.default_extension = "cer";
    o.flags = save ? 0x80806u : 0x81804u;              /* Explorer, path must exist; Open: file must exist; Save: overwrite prompt */
    return run(&o) && out[0] ? 0 : -1;
}
static intptr_t W32API ids_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    struct sheet *s = state(h);
    if (m == WM_INITDIALOG) {
        s = (struct sheet *)((PROPSHEETPAGEA *)l)->lParam;
        SetPropA(h, prop, s);
        SetDlgItemTextA(h, I_EMAIL, s->c->email[0] ? s->c->email : W32_TEXT("(none)", "(nessuno)"));
        ids_fill(h, s->extra);
        if (s->read_only) {
            static const unsigned off[] = {I_REMOVE, I_DEFAULT, I_IMPORT};
            for (unsigned i = 0; i < COUNT(off); i++) EnableWindow(GetDlgItem(h, (int)off[i]), 0);
        }
        return 1;
    }
    if (!s) return 0;
    struct entry_extra *x = s->extra;
    if (m == WM_COMMAND && notice(w) == BN_CLICKED) {
        unsigned id = command(w);
        int sel = (int)lb(h, I_LIST, LB_GETCURSEL, 0, 0);
        if (id == I_IMPORT && !s->read_only) {
            char path[260]; char *data; uint32_t n;
            if (cert_dialog(h, 0, path, sizeof(path))) return 1;
            if (x->certs >= CERT_MAX) { SetDlgItemTextA(h, I_STATUS, W32_TEXT("No more Digital IDs can be added.", "Non \xe8 possibile aggiungere altri ID digitali.")); return 1; }
            if (wab_read_file(path, &data, &n, 4 * CERT_BYTES) || !data || cert_load(data, n, &x->cert[x->certs])) {
                SetDlgItemTextA(h, I_STATUS, W32_TEXT("The file is not a Digital ID (X.509 certificate).", "Il file non \xe8 un ID digitale (certificato X.509)."));
                wab_heap_free(data); return 1;
            }
            wab_heap_free(data);
            for (unsigned i = 0; i < x->certs; i++)
                if (x->cert[i].size == x->cert[x->certs].size && wab_bytes_equal(x->cert[i].der, x->cert[x->certs].der, x->cert[i].size)) {
                    wab_heap_free(x->cert[x->certs].der); x->cert[x->certs].der = 0; SetDlgItemTextA(h, I_STATUS, W32_TEXT("This Digital ID is already listed.", "Questo ID digitale \xe8 gi\xe0 nell'elenco.")); return 1;
                }
            x->certs++; x->changed = 1; SetDlgItemTextA(h, I_STATUS, "");
        } else if (sel < 0 || sel >= (int)x->certs) return 1;
        else if (id == I_PROPS) { cert_details(h, &x->cert[sel]); return 1; }
        else if (id == I_EXPORT) {
            char path[260];
            if (!cert_dialog(h, 1, path, sizeof(path)) && wab_write_file(path, x->cert[sel].der, x->cert[sel].size))
                SetDlgItemTextA(h, I_STATUS, W32_TEXT("The Digital ID could not be exported.", "Impossibile esportare l'ID digitale."));
            return 1;
        } else if (id == I_REMOVE && !s->read_only) {
            wab_heap_free(x->cert[sel].der);
            for (unsigned i = (unsigned)sel; i + 1 < x->certs; i++) x->cert[i] = x->cert[i + 1];
            x->certs--; x->changed = 1;
        } else if (id == I_DEFAULT && !s->read_only && sel > 0) {
            struct cert c = x->cert[sel];
            for (unsigned i = (unsigned)sel; i > 0; i--) x->cert[i] = x->cert[i - 1];
            x->cert[0] = c; x->changed = 1;
        } else return 1;
        ids_fill(h, x);
        return 1;
    }
    if (m == WM_NOTIFY && ((const NMHDR *)l)->code == (UINT)PSN_APPLY) { s->applied = 1; return 1; }
    if (m == WM_DESTROY) { RemovePropA(h, prop); return 0; }
    return 0;
}
static void ids_page(struct tpl *t)
{
    begin(t, PAGE_STYLE, 252, 218, W32_TEXT("Digital IDs", "ID digitali"));
    label(t, 6, 6, 240, W32_TEXT("Digital IDs let you send encrypted e-mail to this contact.", "Gli ID digitali consentono di inviare posta crittografata al contatto."));
    label(t, 6, 22, 78, W32_TEXT("E-mail address:", "Posta elettronica:"));
    item(t, I_EMAIL, STATIC, 0, 86, 24, 160, 10, "");
    label(t, 6, 38, 180, W32_TEXT("Digital IDs associated with this contact:", "ID digitali associati al contatto:"));
    list(t, I_LIST, 6, 50, 180, 100);
    button(t, I_PROPS, 192, 50, 54, W32_TEXT("&Properties", "&Propriet\xe0"));
    button(t, I_REMOVE, 192, 68, 54, W32_TEXT("&Remove", "&Rimuovi"));
    button(t, I_DEFAULT, 192, 86, 54, W32_TEXT("Set as &Default", "&Predefinito"));
    button(t, I_IMPORT, 192, 110, 54, W32_TEXT("&Import...", "&Importa..."));
    button(t, I_EXPORT, 192, 128, 54, W32_TEXT("&Export...", "&Esporta..."));
    item(t, I_STATUS, STATIC, 0, 6, 156, 240, 20, "");
}

/* ---- Import's progress window (fx-gap61 round 4) ----
 * IWABObject::Import with MAPI_DIALOG: "the WAB shows a dialog box with a
 * progress bar indicating the progress of the import process" (WAB
 * reference, IWABObject::Import). A modeless dialog with a comctl32
 * progress bar (msctls_progress32, PBM_SETRANGE32/PBM_SETPOS as in Wine
 * 10.0 dlls/comctl32/progress.c); pending messages are dispatched after each
 * step so the window paints during the import, which runs on the caller's
 * thread as in Windows. */
#define PBM_SETPOS_MESSAGE 0x0402u
#define PBM_SETRANGE32_MESSAGE 0x0406u
enum { R_TEXT = 1300, R_BAR };
static intptr_t W32API progress_proc(HWND h, UINT m, WPARAM w, LPARAM l) { (void)h; (void)w; (void)l; return m == WM_INITDIALOG; }
/* A control of a class given by name (the progress bar is not one of the predefined atoms). */
static void named_item(struct tpl *t, unsigned id, const char *klass, DWORD style, int x, int y, int w, int h)
{
    t->at = (t->at + 3) & ~3u;
    if (t->at + 64 + 2 * tlen(klass) >= TPL) return;
    uint8_t *p = t->p + t->at;
    put32(p, style | WS_CHILD | WS_VISIBLE); put32(p + 4, 0);
    put16(p + 8, (unsigned)x); put16(p + 10, (unsigned)y); put16(p + 12, (unsigned)w); put16(p + 14, (unsigned)h); put16(p + 16, id);
    t->at += 18; text(t, klass); text(t, ""); put16(t->p + t->at, 0); t->at += 2;
    put16(t->p + 8, (unsigned)(t->p[8] | t->p[9] << 8) + 1);
}
static void progress_pump(HWND window)
{
    MSG msg;
    for (unsigned i = 0; i < 64 && PeekMessageA(&msg, 0, 0, 0, PM_REMOVE); i++)
        if (!IsDialogMessageA(window, &msg)) { TranslateMessage(&msg); DispatchMessageA(&msg); }
}
static void progress_step(struct wab_import_progress *p, unsigned done, unsigned total)
{
    if (!p->window) return;
    SendDlgItemMessageA(p->window, R_BAR, PBM_SETRANGE32_MESSAGE, 0, (LPARAM)(total ? total : 1));
    SendDlgItemMessageA(p->window, R_BAR, PBM_SETPOS_MESSAGE, (WPARAM)done, 0);
    progress_pump(p->window);
}
void wab_ui_progress_begin(HWND owner, struct wab_import_progress *p)
{
    p->step = progress_step; p->window = 0;
    struct tpl t = {wab_heap(TPL), 0};
    if (!t.p) return;
    begin(&t, WS_POPUP | WS_CAPTION | WS_VISIBLE | DS_MODALFRAME | DS_CENTER, 220, 52, W32_TEXT("Import", "Importa"));
    label(&t, 8, 6, 204, W32_TEXT("Importing the address book file...", "Importazione del file della Rubrica in corso..."));
    named_item(&t, R_BAR, "msctls_progress32", WS_BORDER, 8, 24, 204, 12);
    p->window = CreateDialogIndirectParamA(0, (DLGTEMPLATE *)t.p, owner, progress_proc, 0);
    wab_heap_free(t.p);
    if (p->window) progress_step(p, 0, 1);
}
void wab_ui_progress_end(struct wab_import_progress *p)
{
    if (p->window) { progress_pump(p->window); DestroyWindow(p->window); }
    p->window = 0;
}
