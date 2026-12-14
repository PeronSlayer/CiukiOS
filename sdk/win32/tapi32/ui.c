/* tapi32.dll user interface, as in Windows 98 (RK ch. 21):
 *  - Dialing Properties (lineTranslateDialog; Control Panel > Telephony
 *    adds the Telephony Drivers tab): My Locations with area code, country,
 *    outside-line access, call waiting, tone/pulse, calling card, Area Code
 *    Rules and the translated W32_TEXT("Number to dial", "Numero da comporre");
 *  - modem Properties (lineConfigDialog/lineConfigDialogEdit): General and
 *    Connection pages, Advanced Connection Settings and View Log;
 *  - Modems Properties (Control Panel > Modems, lineConfigProvider):
 *    installed modems, Install New Modem wizard (detection, Standard Modem
 *    Types, Have Disk INF), Remove, Properties and Diagnostics > More Info.
 * Every dialog is a real USER dialog/property sheet built from an in-memory
 * template; modem I/O runs on a worker so the dialog keeps painting.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include <w32/ui_language.h>

#define BUTTON 0x80
#define EDIT 0x81
#define STATIC 0x82
#define LISTBOX 0x83
#define COMBO 0x85
#define TPL 8192
#define WM_DONE (WM_USER + 0x200)
static const char prop[] = "CiukiTapiUi";

/* ---- template builder ---- */
struct tpl { uint8_t *p; unsigned at; };
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, DWORD v) { for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (i * 8)); }
static void text(struct tpl *t, const char *s) { do { if (t->at + 2 < TPL) put16(t->p + t->at, (uint8_t)*s); t->at += 2; } while (*s++); }
static void begin(struct tpl *t, DWORD style, int cx, int cy, const char *title)
{
    /* DS_SETFONT 8 pt "MS Sans Serif", as the Windows 98 dialog and property-page templates: without it USER uses
     * the bold System font for the whole dialog (upd13 self-test: bold body text in Install New Modem). */
    w32_fill(t->p, 0, TPL);
    put32(t->p, style | DS_SETFONT); put16(t->p + 14, (unsigned)cx); put16(t->p + 16, (unsigned)cy);
    t->at = 22; text(t, title);
    put16(t->p + t->at, 8); t->at += 2; text(t, "MS Sans Serif");
}
static void item(struct tpl *t, unsigned id, unsigned klass, DWORD style, int x, int y, int w, int h, const char *label)
{
    t->at = (t->at + 3) & ~3u;
    if (t->at + 64 + 2 * tc_len(label) >= TPL) return;
    uint8_t *p = t->p + t->at;
    put32(p, style | WS_CHILD | WS_VISIBLE); put32(p + 4, 0);
    put16(p + 8, (unsigned)x); put16(p + 10, (unsigned)y); put16(p + 12, (unsigned)w); put16(p + 14, (unsigned)h); put16(p + 16, id);
    put16(p + 18, 0xffff); put16(p + 20, klass);
    t->at += 22; text(t, label); put16(t->p + t->at, 0); t->at += 2;
    put16(t->p + 8, w32_u16(t->p + 8) + 1);
}
#define PAGE_STYLE (WS_CHILD | DS_CONTROL)
#define DIALOG_STYLE (WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER)
static void label(struct tpl *t, int x, int y, int w, const char *s) { item(t, 0xffff, STATIC, 0, x, y, w, 10, s); }
static void button(struct tpl *t, unsigned id, int x, int y, int w, const char *s) { item(t, id, BUTTON, WS_TABSTOP, x, y, w, 14, s); }
static void check(struct tpl *t, unsigned id, int x, int y, int w, const char *s) { item(t, id, BUTTON, WS_TABSTOP | BS_AUTOCHECKBOX, x, y, w, 12, s); }
static void edit(struct tpl *t, unsigned id, int x, int y, int w) { item(t, id, EDIT, WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, x, y, w, 13, ""); }
static void combo(struct tpl *t, unsigned id, int x, int y, int w, int editable)
{ item(t, id, COMBO, WS_TABSTOP | WS_VSCROLL | (editable ? CBS_DROPDOWN | CBS_AUTOHSCROLL : CBS_DROPDOWNLIST), x, y, w, 120, ""); }
static void ok_cancel(struct tpl *t, int x, int y)
{ item(t, IDOK, BUTTON, WS_TABSTOP | BS_DEFPUSHBUTTON, x, y, 50, 14, "OK"); button(t, IDCANCEL, x + 56, y, 50, W32_TEXT("Cancel", "Annulla")); }

static void *state(HWND h) { return GetPropA(h, prop); }
static void attach(HWND h, void *s) { SetPropA(h, prop, s); }
static void get_text(HWND h, unsigned id, char *out, unsigned cap) { if (!GetDlgItemTextA(h, (int)id, out, (int)cap)) out[0] = 0; }
static int combo_index(HWND h, unsigned id) { return (int)SendDlgItemMessageA(h, (int)id, CB_GETCURSEL, 0, 0); }
static void combo_add(HWND h, unsigned id, const char *s) { SendDlgItemMessageA(h, (int)id, CB_ADDSTRING, 0, (LPARAM)s); }
static void combo_reset(HWND h, unsigned id) { SendDlgItemMessageA(h, (int)id, CB_RESETCONTENT, 0, 0); }
static void combo_select(HWND h, unsigned id, int i) { SendDlgItemMessageA(h, (int)id, CB_SETCURSEL, (WPARAM)i, 0); }
static void error_box(HWND h, const char *s) { MessageBoxA(h, s, "Telephony", MB_OK | MB_ICONEXCLAMATION); }
static int is_digits(const char *s, const char *extra)
{
    for (; *s; s++) {
        int ok = *s >= '0' && *s <= '9';
        for (const char *x = extra; !ok && *x; x++) ok = *s == *x;
        if (!ok) return 0;
    }
    return 1;
}
static void page_result(HWND h, LONG r) { SetWindowLongA(h, DWL_MSGRESULT, r); }
static void changed(HWND page) { SendMessageA(GetParent(page), PSM_CHANGED, (WPARAM)page, 0); }
static HANDLE instance(void) { return GetModuleHandleA(0); }

/* ---- small prompt ---- */
struct prompt { const char *title, *question; char *value; unsigned cap; };
static intptr_t W32API prompt_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    struct prompt *p = state(h);
    if (m == WM_INITDIALOG) {
        p = (struct prompt *)l; attach(h, p);
        SetDlgItemTextA(h, 11, p->value); SendDlgItemMessageA(h, 11, EM_LIMITTEXT, p->cap - 1, 0);
        return 1;
    }
    if (m == WM_COMMAND && ((w & 0xffff) == IDOK || (w & 0xffff) == IDCANCEL)) {
        if ((w & 0xffff) == IDOK) get_text(h, 11, p->value, p->cap);
        RemovePropA(h, prop); EndDialog(h, (intptr_t)(w & 0xffff)); return 1;
    }
    return 0;
}
static int ask(HWND owner, const char *title, const char *question, char *value, unsigned cap)
{
    uint8_t *buf = tapi_alloc(TPL); if (!buf) return 0;
    struct tpl t = {buf, 0};
    begin(&t, DIALOG_STYLE, 220, 70, title);
    label(&t, 8, 8, 204, question); edit(&t, 11, 8, 22, 204); ok_cancel(&t, 106, 48);
    struct prompt p = {title, question, value, cap};
    intptr_t r = DialogBoxIndirectParamA(instance(), (const DLGTEMPLATE *)buf, owner, prompt_proc, (LPARAM)&p);
    tapi_free(buf);
    return r == IDOK;
}

/* ---- busy dialog: runs a job on a worker while a modal box paints ---- */
struct job { DWORD (W32API *run)(void *); void *arg; HWND window; HANDLE thread; const char *message; };
static DWORD W32API job_thread(void *a)
{
    struct job *j = a;
    j->run(j->arg);
    PostMessageA(j->window, WM_DONE, 0, 0);
    return 0;
}
static intptr_t W32API busy_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    (void)w;
    struct job *j = state(h);
    if (m == WM_INITDIALOG) {
        j = (struct job *)l; attach(h, j); j->window = h;
        SetDlgItemTextA(h, 11, j->message);
        j->thread = CreateThread(0, 0, job_thread, j, 0, 0);
        if (!j->thread) { j->run(j->arg); RemovePropA(h, prop); EndDialog(h, 0); }
        return 1;
    }
    if (m == WM_DONE) {
        if (j->thread) { WaitForSingleObject(j->thread, 0xffffffffu); CloseHandle(j->thread); j->thread = 0; }
        RemovePropA(h, prop); EndDialog(h, 0); return 1;
    }
    if (m == WM_CLOSE) return 1;   /* the modem conversation is bounded; wait for it */
    return 0;
}
static void run_busy(HWND owner, const char *title, const char *message, DWORD (W32API *run)(void *), void *arg)
{
    uint8_t *buf = tapi_alloc(TPL); if (!buf) { run(arg); return; }
    struct tpl t = {buf, 0};
    begin(&t, WS_POPUP | WS_CAPTION | DS_MODALFRAME | DS_CENTER, 220, 40, title);
    item(&t, 11, STATIC, 0, 10, 14, 200, 12, message);
    struct job j = {run, arg, 0, 0, message};
    DialogBoxIndirectParamA(instance(), (const DLGTEMPLATE *)buf, owner, busy_proc, (LPARAM)&j);
    tapi_free(buf);
}

/* ======================================================================
 * Dialing Properties
 * ==================================================================== */
enum { L_LOCATION = 100, L_NEW, L_REMOVE, L_AREA, L_RULES, L_COUNTRY, L_LOCAL, L_LD, L_WAITING, L_WAITCODE, L_TONE, L_PULSE,
       L_CARD, L_CARDNAME, L_CARDBTN, L_NUMBER, L_FORCELD, L_DRIVERS = 150, L_ADDDRV, L_REMOVEDRV, L_DRVPROPS };
struct dialing { struct tc_settings *s; char address[TC_ADDRESS]; int filling, saved; };
static struct tc_location *current(struct dialing *d) { return (struct tc_location *)tc_current(d->s); }
static void preview(HWND h, struct dialing *d)
{
    if (!d->address[0]) return;
    struct tc_translation t;
    char line[TC_ADDRESS + 32];
    DWORD options = IsDlgButtonChecked(h, L_FORCELD) == BST_CHECKED ? TC_OPT_FORCELD : 0;
    if (tc_translate(d->s, d->address, 0, options, &t)) tc_copy(line, sizeof(line), W32_TEXT("Number to dial: (the number cannot be dialed from here)", "Numero da comporre: (il numero non pu\xf2" " essere composto da qui)"));
    else { tc_copy(line, sizeof(line), W32_TEXT("Number to dial: ", "Numero da comporre: ")); tc_append(line, sizeof(line), t.displayable); }
    SetDlgItemTextA(h, L_NUMBER, line);
}
static void fill(HWND h, struct dialing *d)
{
    d->filling = 1;
    combo_reset(h, L_LOCATION);
    int at = 0;
    for (unsigned i = 0; i < d->s->locations; i++) {
        combo_add(h, L_LOCATION, d->s->location[i].name);
        if (d->s->location[i].id == d->s->current_id) at = (int)i;
    }
    combo_select(h, L_LOCATION, at);
    struct tc_location *l = current(d);
    SetDlgItemTextA(h, L_AREA, l->area);
    combo_reset(h, L_COUNTRY);
    for (unsigned i = 0; i < tc_country_count(); i++) {
        combo_add(h, L_COUNTRY, tc_country_at(i)->name);
        if (tc_country_at(i)->id == l->country_id) combo_select(h, L_COUNTRY, (int)i);
    }
    SetDlgItemTextA(h, L_LOCAL, l->local_access); SetDlgItemTextA(h, L_LD, l->ld_access);
    CheckDlgButton(h, L_WAITING, (l->flags & TC_LOC_CANCEL_WAITING) ? BST_CHECKED : BST_UNCHECKED);
    SetDlgItemTextA(h, L_WAITCODE, l->cancel_waiting[0] ? l->cancel_waiting : "*70,");
    EnableWindow(GetDlgItem(h, L_WAITCODE), !!(l->flags & TC_LOC_CANCEL_WAITING));
    CheckDlgButton(h, L_TONE, (l->flags & TC_LOC_PULSE) ? BST_UNCHECKED : BST_CHECKED);
    CheckDlgButton(h, L_PULSE, (l->flags & TC_LOC_PULSE) ? BST_CHECKED : BST_UNCHECKED);
    const struct tc_card *c = tc_card_by_id(d->s, l->card_id);
    CheckDlgButton(h, L_CARD, (l->flags & TC_LOC_USE_CARD) && c ? BST_CHECKED : BST_UNCHECKED);
    SetDlgItemTextA(h, L_CARDNAME, c ? c->name : W32_TEXT("None (Direct Dial)", "Nessuna (composizione diretta)"));
    EnableWindow(GetDlgItem(h, L_REMOVE), d->s->locations > 1);
    d->filling = 0;
    preview(h, d);
}
/* Read the page into the current location. Returns an error text or 0. */
static const char *store(HWND h, struct dialing *d)
{
    struct tc_location *l = current(d);
    char area[TC_SHORT], local[TC_SHORT], ld[TC_SHORT], wait[TC_SHORT];
    get_text(h, L_AREA, area, sizeof(area)); get_text(h, L_LOCAL, local, sizeof(local));
    get_text(h, L_LD, ld, sizeof(ld)); get_text(h, L_WAITCODE, wait, sizeof(wait));
    if (!is_digits(area, "")) return W32_TEXT("The area code can contain only the digits 0 through 9.", "Il prefisso pu\xf2" " contenere solo le cifre da 0 a 9.");
    if (!is_digits(local, "*#,") || !is_digits(ld, "*#,")) return W32_TEXT("The outside line access codes can contain only digits, *, # and commas.", "I codici di accesso alla linea esterna possono contenere solo cifre, *, # e virgole.");
    if (!is_digits(wait, "*#,")) return W32_TEXT("The code that disables call waiting can contain only digits, *, # and commas.", "Il codice che disattiva l'avviso di chiamata pu\xf2" " contenere solo cifre, *, # e virgole.");
    int k = combo_index(h, L_COUNTRY);
    if (k >= 0 && tc_country_at((unsigned)k)) l->country_id = tc_country_at((unsigned)k)->id;
    tc_copy(l->area, sizeof(l->area), area); tc_copy(l->local_access, sizeof(l->local_access), local);
    tc_copy(l->ld_access, sizeof(l->ld_access), ld); tc_copy(l->cancel_waiting, sizeof(l->cancel_waiting), wait);
    l->flags &= ~(TC_LOC_CANCEL_WAITING | TC_LOC_PULSE | TC_LOC_USE_CARD);
    if (IsDlgButtonChecked(h, L_WAITING) == BST_CHECKED) l->flags |= TC_LOC_CANCEL_WAITING;
    if (IsDlgButtonChecked(h, L_PULSE) == BST_CHECKED) l->flags |= TC_LOC_PULSE;
    if (IsDlgButtonChecked(h, L_CARD) == BST_CHECKED && tc_card_by_id(d->s, l->card_id)) l->flags |= TC_LOC_USE_CARD;
    if (l->country_id == 1 || l->country_id == 2) {
        if (!area[0]) return W32_TEXT("Enter the area code you are dialing from.", "Immettere il prefisso della localit\xe0" " da cui si compone.");
    }
    return 0;
}

/* Area Code Rules */
enum { R_ALWAYS = 200, R_TOLL, R_NOLD };
static intptr_t W32API rules_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    struct tc_location *loc = state(h);
    if (m == WM_INITDIALOG) {
        loc = (struct tc_location *)l; attach(h, loc);
        CheckDlgButton(h, R_ALWAYS, (loc->flags & TC_LOC_ALWAYS_AREA) ? BST_CHECKED : BST_UNCHECKED);
        SetDlgItemTextA(h, R_TOLL, loc->toll_prefixes); SetDlgItemTextA(h, R_NOLD, loc->no_ld_areas);
        return 1;
    }
    if (m == WM_COMMAND && (w & 0xffff) == IDOK) {
        char toll[TC_LIST], nold[TC_LIST];
        get_text(h, R_TOLL, toll, sizeof(toll)); get_text(h, R_NOLD, nold, sizeof(nold));
        unsigned n = 0; for (unsigned i = 0; toll[i]; i++) if (toll[i] != ' ') toll[n++] = toll[i]; toll[n] = 0;
        n = 0; for (unsigned i = 0; nold[i]; i++) if (nold[i] != ' ') nold[n++] = nold[i]; nold[n] = 0;
        if (!is_digits(toll, ",") || !is_digits(nold, ",")) { error_box(h, W32_TEXT("Separate the prefixes and area codes with commas, for example 555,556.", "Separare prefissi e indicativi con virgole, ad esempio 555,556.")); return 1; }
        tc_copy(loc->toll_prefixes, sizeof(loc->toll_prefixes), toll); tc_copy(loc->no_ld_areas, sizeof(loc->no_ld_areas), nold);
        if (IsDlgButtonChecked(h, R_ALWAYS) == BST_CHECKED) loc->flags |= TC_LOC_ALWAYS_AREA; else loc->flags &= ~TC_LOC_ALWAYS_AREA;
        RemovePropA(h, prop); EndDialog(h, IDOK); return 1;
    }
    if (m == WM_COMMAND && (w & 0xffff) == IDCANCEL) { RemovePropA(h, prop); EndDialog(h, IDCANCEL); return 1; }
    return 0;
}
static void area_rules(HWND owner, struct tc_location *l)
{
    uint8_t *buf = tapi_alloc(TPL); if (!buf) return;
    struct tpl t = {buf, 0};
    begin(&t, DIALOG_STYLE, 260, 150, W32_TEXT("Area Code Rules", "Regole per i prefissi"));
    check(&t, R_ALWAYS, 8, 8, 244, W32_TEXT("&Always dial the area code (10-digit dialing)", "Componi &sempre il prefisso (composizione a 10 cifre)"));
    item(&t, 0xffff, BUTTON, BS_GROUPBOX, 6, 24, 248, 44, W32_TEXT("When calling within my area code", "Per le chiamate con lo stesso prefisso"));
    label(&t, 12, 36, 236, W32_TEXT("Dial 1 for numbers with these prefixes (comma separated):", "Componi 1 per i numeri con questi prefissi (separati da virgole):"));
    edit(&t, R_TOLL, 12, 48, 236);
    item(&t, 0xffff, BUTTON, BS_GROUPBOX, 6, 72, 248, 44, W32_TEXT("When calling other area codes", "Per le chiamate verso altri prefissi"));
    label(&t, 12, 84, 236, W32_TEXT("Do not dial 1 for numbers with these area codes:", "Non comporre 1 per i numeri con questi prefissi:"));
    edit(&t, R_NOLD, 12, 96, 236);
    ok_cancel(&t, 146, 128);
    DialogBoxIndirectParamA(instance(), (const DLGTEMPLATE *)buf, owner, rules_proc, (LPARAM)l);
    tapi_free(buf);
}

/* Calling Card */
enum { C_CARD = 220, C_NEW, C_REMOVE, C_PIN, C_LOCAL, C_LD, C_INTL };
struct card_ui { struct dialing *d; uint32_t selected; };
static void card_fill(HWND h, struct card_ui *c)
{
    combo_reset(h, C_CARD);
    combo_add(h, C_CARD, W32_TEXT("None (Direct Dial)", "Nessuna (composizione diretta)"));
    int at = 0;
    for (unsigned i = 0; i < c->d->s->cards; i++) {
        combo_add(h, C_CARD, c->d->s->card[i].name);
        if (c->d->s->card[i].id == c->selected) at = (int)i + 1;
    }
    combo_select(h, C_CARD, at);
    struct tc_card *k = tc_card_by_id(c->d->s, c->selected);
    SetDlgItemTextA(h, C_PIN, k ? k->number : ""); SetDlgItemTextA(h, C_LOCAL, k ? k->local : "");
    SetDlgItemTextA(h, C_LD, k ? k->ld : ""); SetDlgItemTextA(h, C_INTL, k ? k->intl : "");
    for (unsigned id = C_REMOVE; id <= C_INTL; id++) if (id != C_NEW) EnableWindow(GetDlgItem(h, (int)id), k != 0);
}
static const char *card_store(HWND h, struct card_ui *c)
{
    struct tc_card *k = tc_card_by_id(c->d->s, c->selected);
    if (!k) return 0;
    char pin[TC_SHORT * 2], a[TC_RULE], b[TC_RULE], x[TC_RULE];
    get_text(h, C_PIN, pin, sizeof(pin)); get_text(h, C_LOCAL, a, sizeof(a)); get_text(h, C_LD, b, sizeof(b)); get_text(h, C_INTL, x, sizeof(x));
    if (!is_digits(pin, "*#")) return W32_TEXT("The calling card number can contain only digits, * and #.", "Il numero della carta telefonica pu\xf2" " contenere solo cifre, * e #.");
    if (!tc_rule_valid(a) || !tc_rule_valid(b) || !tc_rule_valid(x))
        return W32_TEXT("Dialing rules can contain digits, *, #, commas and the letters E, F, G, H, W, @, $, ?, T and P.", "Le regole di composizione possono contenere cifre, *, #, virgole e le lettere E, F, G, H, W, @, $, ?, T e P.");
    tc_copy(k->number, sizeof(k->number), pin); tc_copy(k->local, sizeof(k->local), a);
    tc_copy(k->ld, sizeof(k->ld), b); tc_copy(k->intl, sizeof(k->intl), x);
    return 0;
}
static intptr_t W32API card_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    struct card_ui *c = state(h);
    if (m == WM_INITDIALOG) { c = (struct card_ui *)l; attach(h, c); card_fill(h, c); return 1; }
    if (m != WM_COMMAND || !c) return 0;
    unsigned id = w & 0xffff, code = (unsigned)(w >> 16);
    const char *e;
    if (id == C_CARD && code == CBN_SELCHANGE) {
        if ((e = card_store(h, c))) { error_box(h, e); card_fill(h, c); return 1; }
        int i = combo_index(h, C_CARD);
        c->selected = i > 0 ? c->d->s->card[i - 1].id : 0;
        card_fill(h, c);
    } else if (id == C_NEW) {
        char name[TC_NAME] = "";
        if ((e = card_store(h, c))) { error_box(h, e); return 1; }
        if (ask(h, W32_TEXT("New Calling Card", "Nuova carta telefonica"), W32_TEXT("Type a name for this calling card:", "Digitare un nome per la carta telefonica:"), name, sizeof(name))) {
            uint32_t nid;
            int r = tc_card_add(c->d->s, name, &nid);
            if (r) error_box(h, r == TC_ENOSPC ? W32_TEXT("No more calling cards can be added.", "Impossibile aggiungere altre carte telefoniche.") : W32_TEXT("Type a different, non-empty name for the card.", "Digitare un nome diverso e non vuoto per la carta."));
            else { c->selected = nid; card_fill(h, c); }
        }
    } else if (id == C_REMOVE && c->selected) {
        if (MessageBoxA(h, W32_TEXT("Remove this calling card?", "Rimuovere questa carta telefonica?"), W32_TEXT("Calling Card", "Carta telefonica"), MB_YESNO | MB_ICONQUESTION) == IDYES) {
            tc_card_remove(c->d->s, c->selected); c->selected = 0; card_fill(h, c);
        }
    } else if (id == IDOK) {
        if ((e = card_store(h, c))) { error_box(h, e); return 1; }
        RemovePropA(h, prop); EndDialog(h, IDOK);
    } else if (id == IDCANCEL) { RemovePropA(h, prop); EndDialog(h, IDCANCEL); }
    return 1;
}
static void calling_card(HWND owner, struct dialing *d)
{
    uint8_t *buf = tapi_alloc(TPL); if (!buf) return;
    struct tpl t = {buf, 0};
    begin(&t, DIALOG_STYLE, 270, 172, W32_TEXT("Calling Card", "Carta telefonica"));
    label(&t, 8, 8, 254, W32_TEXT("Select the calling card you use:", "Selezionare la carta telefonica utilizzata:"));
    combo(&t, C_CARD, 8, 20, 150, 0); button(&t, C_NEW, 164, 19, 46, W32_TEXT("&New...", "&Nuova...")); button(&t, C_REMOVE, 216, 19, 46, W32_TEXT("&Remove", "&Rimuovi"));
    label(&t, 8, 42, 120, W32_TEXT("Calling card &number (PIN):", "&Numero della carta (PIN):"));
    /* the number is never shown in clear (Windows 98 masks the PIN) */
    item(&t, C_PIN, EDIT, WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL | ES_PASSWORD, 130, 40, 132, 13, "");
    item(&t, 0xffff, BUTTON, BS_GROUPBOX, 6, 58, 258, 84, W32_TEXT("Dialing rules (E country, F area code, G number, H card number)", "Regole di composizione (E paese, F prefisso, G numero, H numero della carta)"));
    label(&t, 12, 72, 112, W32_TEXT("Calls within the same area:", "Chiamate nello stesso distretto:")); edit(&t, C_LOCAL, 128, 70, 130);
    label(&t, 12, 92, 112, W32_TEXT("Long distance calls:", "Chiamate interurbane:")); edit(&t, C_LD, 128, 90, 130);
    label(&t, 12, 112, 112, W32_TEXT("International calls:", "Chiamate internazionali:")); edit(&t, C_INTL, 128, 110, 130);
    ok_cancel(&t, 156, 150);
    struct card_ui c = {d, current(d)->card_id};
    if (DialogBoxIndirectParamA(instance(), (const DLGTEMPLATE *)buf, owner, card_proc, (LPARAM)&c) == IDOK) {
        struct tc_location *l = current(d);
        l->card_id = c.selected;
        if (c.selected) l->flags |= TC_LOC_USE_CARD; else l->flags &= ~TC_LOC_USE_CARD;
    }
    tapi_free(buf);
}

static intptr_t W32API locations_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    struct dialing *d = state(h);
    if (m == WM_INITDIALOG) {
        d = (struct dialing *)((PROPSHEETPAGEA *)l)->lParam; attach(h, d);
        static const char *const waits[] = {"*70,", "70#,", "1170,"};
        for (unsigned i = 0; i < 3; i++) combo_add(h, L_WAITCODE, waits[i]);
        SendDlgItemMessageA(h, L_AREA, EM_LIMITTEXT, TC_SHORT - 1, 0);
        SendDlgItemMessageA(h, L_LOCAL, EM_LIMITTEXT, TC_SHORT - 1, 0);
        SendDlgItemMessageA(h, L_LD, EM_LIMITTEXT, TC_SHORT - 1, 0);
        fill(h, d);
        return 1;
    }
    if (!d) return 0;
    if (m == WM_NOTIFY) {
        const NMHDR *n = (const NMHDR *)l;
        if (n->code == (UINT)PSN_APPLY) {
            const char *e = store(h, d);
            if (!e && tapi_settings_save(d->s)) e = W32_TEXT("The dialing properties could not be saved.", "Impossibile salvare le propriet\xe0" " di composizione.");
            if (e) { error_box(h, e); page_result(h, PSNRET_INVALID); return 1; }
            d->saved = 1;
            page_result(h, PSNRET_NOERROR);
            return 1;
        }
        if (n->code == (UINT)PSN_KILLACTIVE) {
            const char *e = store(h, d);
            if (e) { error_box(h, e); page_result(h, 1); return 1; }
            page_result(h, 0); return 1;
        }
        return 0;
    }
    if (m != WM_COMMAND || d->filling) return 0;
    unsigned id = w & 0xffff, code = (unsigned)(w >> 16);
    const char *e;
    switch (id) {
    case L_LOCATION:
        if (code != CBN_SELCHANGE) break;
        if ((e = store(h, d))) { error_box(h, e); fill(h, d); break; }
        { int i = combo_index(h, L_LOCATION); if (i >= 0 && (unsigned)i < d->s->locations) d->s->current_id = d->s->location[i].id; }
        fill(h, d); changed(h);
        break;
    case L_NEW: {
        if ((e = store(h, d))) { error_box(h, e); break; }
        char name[TC_NAME]; tc_copy(name, sizeof(name), W32_TEXT("New Location", "Nuova localit\xe0" ""));
        if (!ask(h, W32_TEXT("New Location", "Nuova localit\xe0" ""), W32_TEXT("Type a name for the new location:", "Digitare un nome per la nuova localit\xe0" ":"), name, sizeof(name))) break;
        uint32_t id2; int r = tc_location_add(d->s, name, &id2);
        if (r) { error_box(h, r == TC_ENOSPC ? W32_TEXT("No more locations can be added.", "Impossibile aggiungere altre localit\xe0" ".") : W32_TEXT("Type a different, non-empty name for the location.", "Digitare un nome diverso e non vuoto per la localit\xe0" ".")); break; }
        d->s->current_id = id2; fill(h, d); changed(h);
        break;
    }
    case L_REMOVE:
        if (d->s->locations > 1 && MessageBoxA(h, W32_TEXT("Remove this location?", "Rimuovere questa localit\xe0" "?"), W32_TEXT("Dialing Properties", "Propriet\xe0" " - Composizione"), MB_YESNO | MB_ICONQUESTION) == IDYES) {
            tc_location_remove(d->s, d->s->current_id); fill(h, d); changed(h);
        }
        break;
    case L_RULES:
        if ((e = store(h, d))) { error_box(h, e); break; }
        area_rules(h, current(d)); fill(h, d); changed(h);
        break;
    case L_CARD:
        if (code != BN_CLICKED) break;
        if (IsDlgButtonChecked(h, L_CARD) == BST_CHECKED && !tc_card_by_id(d->s, current(d)->card_id)) {
            store(h, d); calling_card(h, d); fill(h, d);
        } else { store(h, d); preview(h, d); }
        changed(h);
        break;
    case L_CARDBTN:
        if ((e = store(h, d))) { error_box(h, e); break; }
        calling_card(h, d); fill(h, d); changed(h);
        break;
    case L_WAITING:
        EnableWindow(GetDlgItem(h, L_WAITCODE), IsDlgButtonChecked(h, L_WAITING) == BST_CHECKED);
        /* fall through */
    case L_TONE: case L_PULSE: case L_FORCELD:
        store(h, d); preview(h, d); changed(h);
        break;
    case L_AREA: case L_LOCAL: case L_LD: case L_WAITCODE: case L_COUNTRY:
        if (code == EN_CHANGE || code == CBN_SELCHANGE || code == CBN_EDITCHANGE) { store(h, d); preview(h, d); changed(h); }
        break;
    default: break;
    }
    return 1;
}
static intptr_t W32API drivers_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    if (m == WM_INITDIALOG) {
        SendDlgItemMessageA(h, L_DRIVERS, LB_ADDSTRING, 0, (LPARAM)W32_TEXT("Unimodem Service Provider", "Unimodem Service Provider"));
        SendDlgItemMessageA(h, L_DRIVERS, LB_SETCURSEL, 0, 0);
        return 1;
    }
    if (m != WM_COMMAND) return 0;
    switch (w & 0xffff) {
    case L_ADDDRV: MessageBoxA(h, W32_TEXT("No other telephony drivers are available to install.", "Non sono disponibili altri driver di telefonia da installare."), W32_TEXT("Add Driver", "Aggiungi driver"), MB_OK | MB_ICONASTERISK); break;
    case L_REMOVEDRV: MessageBoxA(h, W32_TEXT("The Unimodem Service Provider is used by your modems and cannot be removed.", "Unimodem Service Provider \xe8" " usato dai modem e non pu\xf2" " essere rimosso."), W32_TEXT("Remove Driver", "Rimuovi driver"), MB_OK | MB_ICONASTERISK); break;
    case L_DRVPROPS: tapi_modems_dialog(h); break;
    default: break;
    }
    return 1;
}
static void locations_page(struct tpl *t, int with_number)
{
    begin(t, PAGE_STYLE, 252, 218, W32_TEXT("My Locations", "Localit\xe0" ""));
    label(t, 6, 8, 70, W32_TEXT("I am &dialing from:", "&Localit\xe0" " di chiamata:"));
    combo(t, L_LOCATION, 80, 6, 104, 0); button(t, L_NEW, 188, 5, 30, "Ne&w"); button(t, L_REMOVE, 220, 5, 30, W32_TEXT("&Remove", "&Rimuovi"));
    label(t, 6, 28, 70, W32_TEXT("The area &code is:", "&Prefisso:")); edit(t, L_AREA, 80, 26, 40); button(t, L_RULES, 140, 25, 110, W32_TEXT("Area Code R&ules...", "Re&gole prefisso..."));
    label(t, 6, 46, 70, W32_TEXT("I am &in:", "Pa&ese:")); combo(t, L_COUNTRY, 80, 44, 170, 0);
    item(t, 0xffff, BUTTON, BS_GROUPBOX, 4, 62, 246, 116, W32_TEXT("How I dial from this location:", "Modalit\xe0" " di composizione da questa localit\xe0" ":"));
    label(t, 10, 76, 150, W32_TEXT("To access an outside line, for &local calls, dial:", "Per accedere alla linea esterna, per le chiamate &urbane comporre:")); edit(t, L_LOCAL, 200, 74, 44);
    label(t, 10, 92, 150, W32_TEXT("for long &distance calls, dial:", "per le chiamate &interurbane comporre:")); edit(t, L_LD, 200, 90, 44);
    check(t, L_CARD, 10, 108, 110, W32_TEXT("Dial using Calling Card:", "Componi con carta telefonica:")); item(t, L_CARDNAME, STATIC, 0, 122, 110, 70, 10, "");
    button(t, L_CARDBTN, 194, 106, 50, W32_TEXT("C&hange...", "&Cambia..."));
    check(t, L_WAITING, 10, 126, 130, W32_TEXT("This location has call &waiting. To disable it, dial:", "La linea ha l'&avviso di chiamata. Per disattivarlo comporre:"));
    combo(t, L_WAITCODE, 194, 124, 50, 1);
    label(t, 10, 146, 60, W32_TEXT("The phone system at this location uses:", "Il sistema telefonico di questa localit\xe0" " usa:"));
    item(t, L_TONE, BUTTON, WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 150, 144, 46, 12, W32_TEXT("&Tone dialing", "Composizione a &toni"));
    item(t, L_PULSE, BUTTON, BS_AUTORADIOBUTTON, 198, 144, 46, 12, W32_TEXT("&Pulse dialing", "Composizione a &impulsi"));
    if (with_number) {
        item(t, L_NUMBER, STATIC, 0, 6, 184, 244, 10, W32_TEXT("Number to dial:", "Numero da comporre:"));
        check(t, L_FORCELD, 6, 198, 200, W32_TEXT("Dial as a long distance call", "Componi come chiamata interurbana"));
    }
}
LONG tapi_dialing_dialog(HWND owner, const char *address, int control_panel)
{
    static volatile LONG open;
    if (__atomic_exchange_n(&open, 1, __ATOMIC_ACQ_REL)) return LINEERR_INUSE;
    LONG e = 0;
    struct dialing *d = tapi_alloc(sizeof(*d));
    uint8_t *loc = tapi_alloc(TPL), *drv = tapi_alloc(TPL);
    if (d) { w32_fill(d, 0, sizeof(*d)); d->s = tapi_alloc(sizeof(*d->s)); }
    if (!d || !d->s || !loc || !drv) e = LINEERR_NOMEM;
    else if (tapi_settings_load(d->s)) e = LINEERR_INIFILECORRUPT;
    if (!e) {
        tc_copy(d->address, sizeof(d->address), address ? address : "");
        struct tpl t = {loc, 0}; locations_page(&t, address && address[0]);
        struct tpl u = {drv, 0};
        begin(&u, PAGE_STYLE, 252, 218, W32_TEXT("Telephony Drivers", "Driver di telefonia"));
        label(&u, 6, 8, 240, W32_TEXT("The following telephony drivers are installed on this computer:", "Nel computer sono installati i seguenti driver di telefonia:"));
        item(&u, L_DRIVERS, LISTBOX, WS_TABSTOP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY, 6, 22, 240, 150, "");
        button(&u, L_ADDDRV, 6, 178, 60, "A&dd..."); button(&u, L_REMOVEDRV, 70, 178, 60, W32_TEXT("Re&move", "R&imuovi")); button(&u, L_DRVPROPS, 186, 178, 60, W32_TEXT("&Properties", "&Propriet\xe0" ""));
        PROPSHEETPAGEA pages[2];
        w32_fill(pages, 0, sizeof(pages));
        pages[0].dwSize = pages[1].dwSize = sizeof(pages[0]);
        pages[0].dwFlags = pages[1].dwFlags = PSP_DLGINDIRECT;
        pages[0].hInstance = pages[1].hInstance = instance();
        pages[0].pResource = loc; pages[0].pfnDlgProc = locations_proc; pages[0].lParam = (LPARAM)d;
        pages[1].pResource = drv; pages[1].pfnDlgProc = drivers_proc;
        PROPSHEETHEADERA hdr;
        w32_fill(&hdr, 0, sizeof(hdr));
        hdr.dwSize = sizeof(hdr); hdr.dwFlags = PSH_PROPSHEETPAGE | PSH_NOAPPLYNOW; hdr.hwndParent = owner; hdr.hInstance = instance();
        hdr.pszCaption = W32_TEXT("Dialing Properties", "Propriet\xe0" " - Composizione"); hdr.nPages = control_panel ? 2 : 1; hdr.ppsp = pages;
        intptr_t r = PropertySheetA(&hdr);
        if (r < 0) e = LINEERR_OPERATIONFAILED;
        if (d->saved) tapi_translate_changed();
    }
    if (d) { if (d->s) { tapi_fill_secret(d->s, sizeof(*d->s)); tapi_free(d->s); } tapi_free(d); }
    tapi_free(loc); tapi_free(drv);
    __atomic_store_n(&open, 0, __ATOMIC_RELEASE);
    return e;
}

/* ======================================================================
 * Modem properties
 * ==================================================================== */
enum { M_NAME = 300, M_PORT, M_VOLUME, M_SPEED, M_BITS = 310, M_PARITY, M_STOP, M_WAIT, M_CANCEL, M_CANCELSEC, M_IDLE, M_IDLEMIN, M_ADVANCED,
       A_EC = 320, A_REQUIRED, A_COMPRESS, A_CELL, A_FLOW, A_HARD, A_SOFT, A_MOD, A_EXTRA, A_APPEND, A_VIEWLOG, V_TEXT = 340 };
struct modem_ui { struct tc_modem *m; int persistent, saved; };
static const uint32_t speeds[] = {300, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200};
/* PSN_APPLY reaches only the pages that were opened: each page applies,
 * the first one saves. */
static intptr_t modem_apply(HWND h, struct modem_ui *u)
{
    if (!u->saved) {
        if (!tc_modem_valid(u->m)) { error_box(h, W32_TEXT("These modem settings are not valid.", "Le impostazioni del modem non sono valide.")); page_result(h, PSNRET_INVALID); return 1; }
        if (u->persistent) {
            struct tc_registry r; tapi_registry(&r);
            if (tc_modem_save(&r, u->m)) {
                error_box(h, W32_TEXT("The modem settings could not be saved. Changing modem settings requires an administrator account.", "Impossibile salvare le impostazioni del modem. Per modificarle \xe8" " necessario un account amministratore."));
                page_result(h, PSNRET_INVALID); return 1;
            }
        }
        u->saved = 1;
    }
    page_result(h, PSNRET_NOERROR);
    return 1;
}
static intptr_t W32API general_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    struct modem_ui *u = state(h);
    if (m == WM_INITDIALOG) {
        u = (struct modem_ui *)((PROPSHEETPAGEA *)l)->lParam; attach(h, u);
        SetDlgItemTextA(h, M_NAME, u->m->name);
        static const char *const ports[] = {"COM1", "COM2", "COM3", "COM4"};
        for (unsigned i = 0; i < 4; i++) { combo_add(h, M_PORT, ports[i]); if (tc_equal_nocase(u->m->port, ports[i])) combo_select(h, M_PORT, (int)i); }
        static const char *const volumes[] = {"Off", "Low", "Medium", "High"};
        for (unsigned i = 0; i < 4; i++) combo_add(h, M_VOLUME, volumes[i]);
        combo_select(h, M_VOLUME, u->m->speaker_mode == 0 ? 0 : (int)u->m->volume + 1);
        int at = 0;
        for (unsigned i = 0; i < sizeof(speeds) / sizeof(speeds[0]); i++) {
            if (u->m->max_dte && speeds[i] > u->m->max_dte) break;
            char s[12]; tc_utoa(s, sizeof(s), speeds[i]); combo_add(h, M_SPEED, s);
            if (speeds[i] <= u->m->baud) at = (int)i;
        }
        combo_select(h, M_SPEED, at);
        return 1;
    }
    if (!u) return 0;
    if (m == WM_COMMAND && ((w >> 16) == CBN_SELCHANGE)) { changed(h); return 1; }
    if (m == WM_NOTIFY && (((const NMHDR *)l)->code == (UINT)PSN_KILLACTIVE || ((const NMHDR *)l)->code == (UINT)PSN_APPLY)) {
        int apply = ((const NMHDR *)l)->code == (UINT)PSN_APPLY;
        int p = combo_index(h, M_PORT);
        if (p >= 0) { char port[8] = "COM1"; port[3] = (char)('1' + p); tc_copy(u->m->port, sizeof(u->m->port), port); }
        int v = combo_index(h, M_VOLUME);
        if (v == 0) u->m->speaker_mode = 0;
        else if (v > 0) { if (!u->m->speaker_mode) u->m->speaker_mode = 1; u->m->volume = (uint32_t)v - 1; }
        int s = combo_index(h, M_SPEED);
        if (s >= 0 && (unsigned)s < sizeof(speeds) / sizeof(speeds[0])) u->m->baud = speeds[s];
        if (apply) return modem_apply(h, u);
        page_result(h, 0);
        return 1;
    }
    return 0;
}
static void view_log(HWND owner, const struct tc_modem *m);
static intptr_t W32API advanced_proc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    struct tc_modem *m = state(h);
    if (msg == WM_INITDIALOG) {
        m = (struct tc_modem *)l; attach(h, m);
        int ec = m->settings[TC_SET_EC_ON][0] != 0, comp = m->settings[TC_SET_COMP_ON][0] != 0, cell = m->settings[TC_SET_CELL_ON][0] != 0;
        CheckDlgButton(h, A_EC, ec && (m->options & TC_MDM_ERROR_CONTROL) ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(h, A_REQUIRED, ec && (m->options & TC_MDM_FORCED_EC) ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(h, A_COMPRESS, comp && (m->options & TC_MDM_COMPRESSION) ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(h, A_CELL, cell && (m->options & TC_MDM_CELLULAR) ? BST_CHECKED : BST_UNCHECKED);
        EnableWindow(GetDlgItem(h, A_EC), ec); EnableWindow(GetDlgItem(h, A_REQUIRED), ec && (m->options & TC_MDM_ERROR_CONTROL));
        EnableWindow(GetDlgItem(h, A_COMPRESS), comp); EnableWindow(GetDlgItem(h, A_CELL), cell);
        int flow = (m->options & (TC_MDM_FLOWCONTROL_HARD | TC_MDM_FLOWCONTROL_SOFT)) != 0;
        CheckDlgButton(h, A_FLOW, flow ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(h, A_HARD, !(m->options & TC_MDM_FLOWCONTROL_SOFT) ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(h, A_SOFT, (m->options & TC_MDM_FLOWCONTROL_SOFT) ? BST_CHECKED : BST_UNCHECKED);
        EnableWindow(GetDlgItem(h, A_HARD), flow); EnableWindow(GetDlgItem(h, A_SOFT), flow);
        combo_add(h, A_MOD, "Standard"); combo_add(h, A_MOD, W32_TEXT("Non-standard (Bell, HST)", "Non standard (Bell, HST)"));
        combo_select(h, A_MOD, (m->options & TC_MDM_CCITT_OVERRIDE) ? 0 : 1);
        EnableWindow(GetDlgItem(h, A_MOD), m->settings[TC_SET_MOD_CCITT][0] && m->settings[TC_SET_MOD_BELL][0]);
        SetDlgItemTextA(h, A_EXTRA, m->extra); SendDlgItemMessageA(h, A_EXTRA, EM_LIMITTEXT, TC_COMMAND - 1, 0);
        CheckDlgButton(h, A_APPEND, m->append_log ? BST_CHECKED : BST_UNCHECKED);
        return 1;
    }
    if (msg != WM_COMMAND || !m) return 0;
    unsigned id = w & 0xffff;
    if (id == A_EC) EnableWindow(GetDlgItem(h, A_REQUIRED), IsDlgButtonChecked(h, A_EC) == BST_CHECKED);
    else if (id == A_FLOW) { int f = IsDlgButtonChecked(h, A_FLOW) == BST_CHECKED; EnableWindow(GetDlgItem(h, A_HARD), f); EnableWindow(GetDlgItem(h, A_SOFT), f); }
    else if (id == A_VIEWLOG) view_log(h, m);
    else if (id == IDOK) {
        char extra[TC_COMMAND]; get_text(h, A_EXTRA, extra, sizeof(extra));
        for (const char *p = extra; *p; p++) if (*p == ';' || (unsigned char)*p < 32) { error_box(h, W32_TEXT("Extra settings cannot contain ';' or control characters. Do not type the AT prefix.", "Le impostazioni aggiuntive non possono contenere ';' o caratteri di controllo. Non digitare il prefisso AT.")); return 1; }
        const char *x = extra; if ((x[0] | 32) == 'a' && (x[1] | 32) == 't') x += 2;
        tc_copy(m->extra, sizeof(m->extra), x);
        DWORD o = m->options & ~(TC_MDM_ERROR_CONTROL | TC_MDM_FORCED_EC | TC_MDM_COMPRESSION | TC_MDM_CELLULAR |
                                 TC_MDM_FLOWCONTROL_HARD | TC_MDM_FLOWCONTROL_SOFT | TC_MDM_CCITT_OVERRIDE);
        if (IsDlgButtonChecked(h, A_EC) == BST_CHECKED) o |= TC_MDM_ERROR_CONTROL;
        if ((o & TC_MDM_ERROR_CONTROL) && IsDlgButtonChecked(h, A_REQUIRED) == BST_CHECKED) o |= TC_MDM_FORCED_EC;
        if (IsDlgButtonChecked(h, A_COMPRESS) == BST_CHECKED) o |= TC_MDM_COMPRESSION;
        if (IsDlgButtonChecked(h, A_CELL) == BST_CHECKED) o |= TC_MDM_CELLULAR;
        if (IsDlgButtonChecked(h, A_FLOW) == BST_CHECKED) o |= IsDlgButtonChecked(h, A_SOFT) == BST_CHECKED ? TC_MDM_FLOWCONTROL_SOFT : TC_MDM_FLOWCONTROL_HARD;
        if (combo_index(h, A_MOD) == 0) o |= TC_MDM_CCITT_OVERRIDE;
        m->options = o; m->append_log = IsDlgButtonChecked(h, A_APPEND) == BST_CHECKED;
        RemovePropA(h, prop); EndDialog(h, IDOK);
    } else if (id == IDCANCEL) { RemovePropA(h, prop); EndDialog(h, IDCANCEL); }
    return 1;
}
static void advanced(HWND owner, struct tc_modem *m)
{
    uint8_t *buf = tapi_alloc(TPL); if (!buf) return;
    struct tpl t = {buf, 0};
    begin(&t, DIALOG_STYLE, 260, 176, W32_TEXT("Advanced Connection Settings", "Impostazioni avanzate di connessione"));
    item(&t, 0xffff, BUTTON, BS_GROUPBOX, 6, 4, 120, 72, "");
    check(&t, A_EC, 12, 4, 100, W32_TEXT("&Use error control", "&Usa controllo errori"));
    check(&t, A_REQUIRED, 18, 20, 104, W32_TEXT("&Required to connect", "&Necessario per connettersi"));
    check(&t, A_COMPRESS, 18, 36, 104, W32_TEXT("&Compress data", "&Comprimi dati"));
    check(&t, A_CELL, 18, 52, 104, W32_TEXT("Use cellu&lar protocol", "Usa protocollo ce&llulare"));
    item(&t, 0xffff, BUTTON, BS_GROUPBOX, 132, 4, 122, 56, "");
    check(&t, A_FLOW, 138, 4, 100, W32_TEXT("Use &flow control", "Usa controllo di &flusso"));
    item(&t, A_HARD, BUTTON, WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 144, 20, 106, 12, W32_TEXT("&Hardware (RTS/CTS)", "&Hardware (RTS/CTS)"));
    item(&t, A_SOFT, BUTTON, BS_AUTORADIOBUTTON, 144, 36, 106, 12, W32_TEXT("&Software (XON/XOFF)", "&Software (XON/XOFF)"));
    label(&t, 132, 66, 90, W32_TEXT("&Modulation type", "Tipo di &modulazione")); combo(&t, A_MOD, 132, 78, 122, 0);
    label(&t, 6, 100, 120, W32_TEXT("E&xtra settings", "Impostazioni a&ggiuntive")); edit(&t, A_EXTRA, 6, 112, 248);
    check(&t, A_APPEND, 6, 134, 100, W32_TEXT("&Append to log", "&Aggiungi al registro"));
    button(&t, A_VIEWLOG, 110, 132, 50, W32_TEXT("&View Log", "&Visualizza registro"));
    ok_cancel(&t, 146, 156);
    struct tc_modem copy = *m;
    if (DialogBoxIndirectParamA(instance(), (const DLGTEMPLATE *)buf, owner, advanced_proc, (LPARAM)&copy) == IDOK) *m = copy;
    tapi_free(buf);
}
static intptr_t W32API view_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_INITDIALOG) { SetDlgItemTextA(h, V_TEXT, (const char *)l); return 1; }
    if (m == WM_COMMAND && ((w & 0xffff) == IDOK || (w & 0xffff) == IDCANCEL)) { EndDialog(h, IDOK); return 1; }
    return 0;
}
static void view_log(HWND owner, const struct tc_modem *m)
{
    char path[300];
    if (!tapi_log_path(m->name, path, sizeof(path))) return;
    HANDLE f = CreateFileA(path, 0x80000000u, 3, 0, 3, 0x80, 0);
    if (!f || f == (HANDLE)(intptr_t)-1) { MessageBoxA(owner, W32_TEXT("There is no log for this modem yet. It is written at each call.", "Per questo modem non esiste ancora un registro. Viene scritto a ogni chiamata."), m->name, MB_OK | MB_ICONASTERISK); return; }
    DWORD size = GetFileSize(f, 0), want = size > 32768 ? 32768 : size, got = 0;
    char *text = tapi_alloc(want + 1);
    if (text) {
        if (size > want) SetFilePointer(f, (LONG)(size - want), 0, 0);
        if (!ReadFile(f, text, want, &got, 0)) got = 0;
        text[got] = 0;
        for (DWORD i = 0; i < got; i++) if (!text[i]) text[i] = ' ';
    }
    CloseHandle(f);
    if (!text) return;
    uint8_t *buf = tapi_alloc(TPL);
    if (buf) {
        struct tpl t = {buf, 0};
        char title[TC_NAME + 8]; tc_copy(title, sizeof(title), m->name); tc_append(title, sizeof(title), W32_TEXT(" log", " - registro"));
        begin(&t, DIALOG_STYLE, 300, 200, title);
        item(&t, V_TEXT, EDIT, WS_TABSTOP | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, 6, 6, 288, 168, "");
        item(&t, IDOK, BUTTON, WS_TABSTOP | BS_DEFPUSHBUTTON, 244, 180, 50, 14, W32_TEXT("Close", "Chiudi"));
        DialogBoxIndirectParamA(instance(), (const DLGTEMPLATE *)buf, owner, view_proc, (LPARAM)text);
        tapi_free(buf);
    }
    tapi_free(text);
}
static intptr_t W32API connection_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    struct modem_ui *u = state(h);
    if (m == WM_INITDIALOG) {
        u = (struct modem_ui *)((PROPSHEETPAGEA *)l)->lParam; attach(h, u);
        static const char *const bits[] = {"5", "6", "7", "8"}, *const parity[] = {"None", "Odd", "Even", "Mark", "Space"}, *const stops[] = {"1", "1.5", "2"};
        for (unsigned i = 0; i < 4; i++) combo_add(h, M_BITS, bits[i]);
        for (unsigned i = 0; i < 5; i++) combo_add(h, M_PARITY, parity[i]);
        for (unsigned i = 0; i < 3; i++) combo_add(h, M_STOP, stops[i]);
        combo_select(h, M_BITS, u->m->data_bits >= 5 && u->m->data_bits <= 8 ? u->m->data_bits - 5 : 3);
        combo_select(h, M_PARITY, u->m->parity <= 4 ? u->m->parity : 0);
        combo_select(h, M_STOP, u->m->stop_bits <= 2 ? u->m->stop_bits : 0);
        CheckDlgButton(h, M_WAIT, (u->m->options & TC_MDM_BLIND_DIAL) ? BST_UNCHECKED : BST_CHECKED);
        char n[12];
        CheckDlgButton(h, M_CANCEL, u->m->call_setup_fail ? BST_CHECKED : BST_UNCHECKED);
        tc_utoa(n, sizeof(n), u->m->call_setup_fail ? u->m->call_setup_fail : 60); SetDlgItemTextA(h, M_CANCELSEC, n);
        CheckDlgButton(h, M_IDLE, u->m->inactivity ? BST_CHECKED : BST_UNCHECKED);
        tc_utoa(n, sizeof(n), u->m->inactivity ? (u->m->inactivity + 59) / 60 : 30); SetDlgItemTextA(h, M_IDLEMIN, n);
        EnableWindow(GetDlgItem(h, M_CANCELSEC), u->m->call_setup_fail != 0);
        EnableWindow(GetDlgItem(h, M_IDLEMIN), u->m->inactivity != 0 && u->m->settings[TC_SET_INACTIVITY][0]);
        EnableWindow(GetDlgItem(h, M_IDLE), u->m->settings[TC_SET_INACTIVITY][0] != 0);
        return 1;
    }
    if (!u) return 0;
    if (m == WM_COMMAND) {
        unsigned id = w & 0xffff;
        if (id == M_CANCEL) EnableWindow(GetDlgItem(h, M_CANCELSEC), IsDlgButtonChecked(h, M_CANCEL) == BST_CHECKED);
        if (id == M_IDLE) EnableWindow(GetDlgItem(h, M_IDLEMIN), IsDlgButtonChecked(h, M_IDLE) == BST_CHECKED);
        if (id == M_ADVANCED) advanced(h, u->m);
        changed(h);
        return 1;
    }
    if (m == WM_NOTIFY && ((const NMHDR *)l)->code == (UINT)PSN_KILLACTIVE) {
        char n[12]; uint32_t v;
        u->m->data_bits = (uint8_t)(combo_index(h, M_BITS) + 5);
        u->m->parity = (uint8_t)combo_index(h, M_PARITY); u->m->stop_bits = (uint8_t)combo_index(h, M_STOP);
        if (IsDlgButtonChecked(h, M_WAIT) == BST_CHECKED) u->m->options &= ~TC_MDM_BLIND_DIAL; else u->m->options |= TC_MDM_BLIND_DIAL;
        u->m->call_setup_fail = 0;
        if (IsDlgButtonChecked(h, M_CANCEL) == BST_CHECKED) {
            get_text(h, M_CANCELSEC, n, sizeof(n));
            if (tc_atou(n, &v) || !v || v > 255) { error_box(h, W32_TEXT("Type a number of seconds from 1 to 255.", "Digitare un numero di secondi da 1 a 255.")); page_result(h, 1); return 1; }
            u->m->call_setup_fail = v;
        }
        u->m->inactivity = 0;
        if (IsDlgButtonChecked(h, M_IDLE) == BST_CHECKED) {
            get_text(h, M_IDLEMIN, n, sizeof(n));
            if (tc_atou(n, &v) || !v || v > 255) { error_box(h, W32_TEXT("Type a number of minutes from 1 to 255.", "Digitare un numero di minuti da 1 a 255.")); page_result(h, 1); return 1; }
            u->m->inactivity = v * 60;
        }
        page_result(h, 0);
        return 1;
    }
    if (m == WM_NOTIFY && ((const NMHDR *)l)->code == (UINT)PSN_APPLY) return modem_apply(h, u);
    return 0;
}
LONG tapi_modem_dialog(HWND owner, struct tc_modem *m, int persistent)
{
    uint8_t *g = tapi_alloc(TPL), *c = tapi_alloc(TPL);
    if (!g || !c) { tapi_free(g); tapi_free(c); return LINEERR_NOMEM; }
    struct tpl t = {g, 0};
    begin(&t, PAGE_STYLE, 252, 200, "General");
    item(&t, M_NAME, STATIC, 0, 8, 10, 236, 10, "");
    label(&t, 8, 32, 60, W32_TEXT("&Port:", "&Porta:")); combo(&t, M_PORT, 80, 30, 100, 0);
    label(&t, 8, 56, 70, W32_TEXT("&Speaker volume:", "&Volume altoparlante:")); combo(&t, M_VOLUME, 80, 54, 100, 0);
    label(&t, 8, 80, 70, W32_TEXT("&Maximum speed:", "Velocit\xe0" " &massima:")); combo(&t, M_SPEED, 80, 78, 100, 0);
    struct tpl u = {c, 0};
    begin(&u, PAGE_STYLE, 252, 200, "Connection");
    item(&u, 0xffff, BUTTON, BS_GROUPBOX, 6, 4, 240, 66, W32_TEXT("Connection preferences", "Preferenze di connessione"));
    label(&u, 14, 20, 60, W32_TEXT("&Data bits:", "Bit di &dati:")); combo(&u, M_BITS, 90, 18, 60, 0);
    label(&u, 14, 36, 60, W32_TEXT("P&arity:", "P&arit\xe0" ":")); combo(&u, M_PARITY, 90, 34, 60, 0);
    label(&u, 14, 52, 60, W32_TEXT("S&top bits:", "Bit di s&top:")); combo(&u, M_STOP, 90, 50, 60, 0);
    item(&u, 0xffff, BUTTON, BS_GROUPBOX, 6, 74, 240, 74, W32_TEXT("Call preferences", "Preferenze di chiamata"));
    check(&u, M_WAIT, 14, 88, 200, W32_TEXT("&Wait for dial tone before dialing", "&Attendi il segnale di linea prima di comporre"));
    check(&u, M_CANCEL, 14, 106, 150, W32_TEXT("&Cancel the call if not connected within", "A&nnulla la chiamata se non connessa entro"));
    edit(&u, M_CANCELSEC, 168, 104, 28); label(&u, 200, 106, 40, W32_TEXT("secs", "sec"));
    check(&u, M_IDLE, 14, 124, 150, W32_TEXT("Disconnect a call if idle for more &than", "Disconnetti se inattiva per pi\xf9" " &di"));
    edit(&u, M_IDLEMIN, 168, 122, 28); label(&u, 200, 124, 40, W32_TEXT("mins", "min"));
    button(&u, M_ADVANCED, 176, 160, 70, W32_TEXT("Ad&vanced...", "A&vanzate..."));
    /* the pages edit a copy: Cancel leaves the caller's modem unchanged */
    struct tc_modem *copy = tapi_alloc(sizeof(*copy));
    if (!copy) { tapi_free(g); tapi_free(c); return LINEERR_NOMEM; }
    *copy = *m;
    struct modem_ui ui = {copy, persistent, 0};
    PROPSHEETPAGEA pages[2];
    w32_fill(pages, 0, sizeof(pages));
    for (unsigned i = 0; i < 2; i++) { pages[i].dwSize = sizeof(pages[i]); pages[i].dwFlags = PSP_DLGINDIRECT; pages[i].hInstance = instance(); pages[i].lParam = (LPARAM)&ui; }
    pages[0].pResource = g; pages[0].pfnDlgProc = general_proc;
    pages[1].pResource = c; pages[1].pfnDlgProc = connection_proc;
    PROPSHEETHEADERA hdr; w32_fill(&hdr, 0, sizeof(hdr));
    char caption[TC_NAME + 16]; tc_copy(caption, sizeof(caption), m->name); tc_append(caption, sizeof(caption), W32_TEXT(" Properties", " - Propriet\xe0" ""));
    hdr.dwSize = sizeof(hdr); hdr.dwFlags = PSH_PROPSHEETPAGE | PSH_NOAPPLYNOW; hdr.hwndParent = owner; hdr.hInstance = instance();
    hdr.pszCaption = caption; hdr.nPages = 2; hdr.ppsp = pages;
    intptr_t r = PropertySheetA(&hdr);
    tapi_free(g); tapi_free(c);
    if (ui.saved) *m = *copy;
    tapi_free(copy);
    if (r < 0) return LINEERR_OPERATIONFAILED;
    return ui.saved ? 0 : 1;   /* 1: cancelled, the configuration is unchanged */
}

/* ======================================================================
 * Modems Properties and the Install New Modem wizard
 * ==================================================================== */
enum { G_LIST = 400, G_ADD, G_REMOVE, G_PROPS, G_FROM, G_DIALPROPS, D_LIST = 410, D_INFO, D_DRIVER,
       W_SKIP = 430, W_MAKERS, W_MODELS, W_HAVEDISK, W_PORTS, W_TEXT, W_CHANGE, I_COUNTRY = 450, I_AREA, I_ACCESS, I_TONE, I_PULSE };
struct modems { struct tc_modem list[TC_MODEMS]; int count; HWND general, diagnostics; };
static void modems_load(struct modems *s)
{
    struct tc_registry r; tapi_registry(&r);
    s->count = tc_modem_list(&r, s->list, TC_MODEMS);
    if (s->count < 0) s->count = 0;
}
static void modems_fill(struct modems *s)
{
    if (s->general) {
        SendDlgItemMessageA(s->general, G_LIST, LB_RESETCONTENT, 0, 0);
        for (int i = 0; i < s->count; i++) SendDlgItemMessageA(s->general, G_LIST, LB_ADDSTRING, 0, (LPARAM)s->list[i].name);
        if (s->count) SendDlgItemMessageA(s->general, G_LIST, LB_SETCURSEL, 0, 0);
        EnableWindow(GetDlgItem(s->general, G_REMOVE), s->count > 0);
        EnableWindow(GetDlgItem(s->general, G_PROPS), s->count > 0);
        struct tc_settings *t = tapi_alloc(sizeof(*t));
        char line[TC_NAME + 32]; tc_copy(line, sizeof(line), W32_TEXT("Dialing from: ", "Localit\xe0" " di chiamata: "));
        if (t && !tapi_settings_load(t)) tc_append(line, sizeof(line), tc_current(t)->name);
        if (t) { tapi_fill_secret(t, sizeof(*t)); tapi_free(t); }
        SetDlgItemTextA(s->general, G_FROM, line);
    }
    if (s->diagnostics) {
        SendDlgItemMessageA(s->diagnostics, D_LIST, LB_RESETCONTENT, 0, 0);
        for (unsigned p = 1; p <= 4; p++) {
            char row[TC_NAME + 16]; tc_copy(row, sizeof(row), W32_TEXT("COM1    Communications Port", "COM1    Porta di comunicazione")); row[3] = (char)('0' + p);
            for (int i = 0; i < s->count; i++) if (s->list[i].port[3] == row[3]) { row[8] = 0; tc_append(row, sizeof(row), s->list[i].name); }
            SendDlgItemMessageA(s->diagnostics, D_LIST, LB_ADDSTRING, 0, (LPARAM)row);
        }
        SendDlgItemMessageA(s->diagnostics, D_LIST, LB_SETCURSEL, 0, 0);
    }
}
/* first modem: Windows asks where you are dialing from */
struct info_ui { struct tc_settings *s; };
static intptr_t W32API info_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    struct info_ui *u = state(h);
    if (m == WM_INITDIALOG) {
        u = (struct info_ui *)l; attach(h, u);
        const struct tc_location *loc = tc_current(u->s);
        for (unsigned i = 0; i < tc_country_count(); i++) {
            combo_add(h, I_COUNTRY, tc_country_at(i)->name);
            if (tc_country_at(i)->id == loc->country_id) combo_select(h, I_COUNTRY, (int)i);
        }
        SetDlgItemTextA(h, I_AREA, loc->area); SetDlgItemTextA(h, I_ACCESS, loc->local_access);
        CheckDlgButton(h, I_TONE, BST_CHECKED);
        return 1;
    }
    if (m == WM_COMMAND && (w & 0xffff) == IDOK) {
        struct tc_location *loc = (struct tc_location *)tc_current(u->s);
        char area[TC_SHORT], access[TC_SHORT];
        get_text(h, I_AREA, area, sizeof(area)); get_text(h, I_ACCESS, access, sizeof(access));
        int k = combo_index(h, I_COUNTRY);
        if (!is_digits(area, "") || !is_digits(access, "*#,")) { error_box(h, W32_TEXT("Use only digits for the area code and the outside line number.", "Usare solo cifre per il prefisso e per il numero di accesso alla linea esterna.")); return 1; }
        if (k >= 0) loc->country_id = tc_country_at((unsigned)k)->id;
        if ((loc->country_id == 1 || loc->country_id == 2) && !area[0]) { error_box(h, W32_TEXT("Enter your area code.", "Immettere il prefisso.")); return 1; }
        tc_copy(loc->area, sizeof(loc->area), area);
        tc_copy(loc->local_access, sizeof(loc->local_access), access); tc_copy(loc->ld_access, sizeof(loc->ld_access), access);
        if (IsDlgButtonChecked(h, I_PULSE) == BST_CHECKED) loc->flags |= TC_LOC_PULSE; else loc->flags &= ~TC_LOC_PULSE;
        if (tapi_settings_save(u->s)) { error_box(h, W32_TEXT("The location could not be saved.", "Impossibile salvare la localit\xe0" ".")); return 1; }
        RemovePropA(h, prop); EndDialog(h, IDOK); return 1;
    }
    if (m == WM_COMMAND && (w & 0xffff) == IDCANCEL) { RemovePropA(h, prop); EndDialog(h, IDCANCEL); return 1; }
    return 0;
}
static void location_information(HWND owner)
{
    struct tc_registry r; tapi_registry(&r);
    char name[32];
    if (!r.enum_keys(r.ctx, TC_HKCU, TC_KEY_LOCATIONS, 0, name, sizeof(name))) return;   /* already set up */
    struct info_ui u = {tapi_alloc(sizeof(struct tc_settings))};
    uint8_t *buf = tapi_alloc(TPL);
    if (u.s && buf && !tapi_settings_load(u.s)) {
        struct tpl t = {buf, 0};
        begin(&t, DIALOG_STYLE, 250, 136, W32_TEXT("Location Information", "Informazioni sulla localit\xe0" ""));
        label(&t, 8, 8, 234, W32_TEXT("Before you can make any phone or modem connections, CiukiOS needs the following information about your current location.", "Prima di effettuare connessioni telefoniche o tramite modem, \xe8" " necessario fornire le seguenti informazioni sulla localit\xe0" " corrente."));
        label(&t, 8, 34, 160, W32_TEXT("What country are you in now?", "In quale paese ci si trova?")); combo(&t, I_COUNTRY, 8, 46, 160, 0);
        label(&t, 8, 64, 160, W32_TEXT("What area (or city) code are you in now?", "Qual \xe8" " il prefisso della localit\xe0" "?")); edit(&t, I_AREA, 176, 62, 60);
        label(&t, 8, 82, 160, W32_TEXT("If you dial a number to access an outside line, what is it?", "Se si compone un numero per accedere alla linea esterna, indicarlo:")); edit(&t, I_ACCESS, 176, 80, 60);
        item(&t, I_TONE, BUTTON, WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 8, 100, 80, 12, W32_TEXT("&Tone dialing", "Composizione a &toni"));
        item(&t, I_PULSE, BUTTON, BS_AUTORADIOBUTTON, 92, 100, 80, 12, W32_TEXT("&Pulse dialing", "Composizione a &impulsi"));
        ok_cancel(&t, 136, 118);
        DialogBoxIndirectParamA(instance(), (const DLGTEMPLATE *)buf, owner, info_proc, (LPARAM)&u);
    }
    if (u.s) { tapi_fill_secret(u.s, sizeof(*u.s)); tapi_free(u.s); }
    tapi_free(buf);
}
struct wizard {
    struct tc_modem modem; int detect, found, page; char ident[256];
    char inf_path[260]; char *inf; DWORD inf_size; char models[16][TC_NAME]; int model_count, from_inf, choice;
    char found_port[8];
};
static DWORD W32API detect_job(void *a)
{
    struct wizard *z = a;
    z->found = 0;
    for (unsigned p = 1; p <= 4 && !z->found; p++) {
        char port[8] = "COM1"; port[3] = (char)('0' + p);
        if (!tapi_port_identify(port, z->ident, sizeof(z->ident))) { z->found = 1; tc_copy(z->found_port, sizeof(z->found_port), port); }
    }
    return 0;
}
static int load_inf(HWND owner, struct wizard *z)
{
    HANDLE f = CreateFileA(z->inf_path, 0x80000000u, 1, 0, 3, 0x80, 0);
    if (!f || f == (HANDLE)(intptr_t)-1) { error_box(owner, W32_TEXT("The file could not be opened. Type the full path of the modem INF file.", "Impossibile aprire il file. Digitare il percorso completo del file INF del modem.")); return 0; }
    DWORD size = GetFileSize(f, 0), got = 0;
    if (size == 0xffffffffu || size > 1024 * 1024) { CloseHandle(f); error_box(owner, W32_TEXT("This file is too large to be a modem INF file.", "Il file \xe8" " troppo grande per essere il file INF di un modem.")); return 0; }
    tapi_free(z->inf); z->inf = tapi_alloc(size + 1);
    int ok = z->inf && ReadFile(f, z->inf, size, &got, 0) && got == size;
    CloseHandle(f);
    if (!ok) { error_box(owner, W32_TEXT("The INF file could not be read.", "Impossibile leggere il file INF.")); return 0; }
    z->inf[size] = 0; z->inf_size = size;
    int n = tc_inf_models(z->inf, size, z->models, 16);
    if (n <= 0) { error_box(owner, W32_TEXT("The specified location does not contain information about your modem (no Hayes-compatible modem in this INF).", "Il percorso specificato non contiene informazioni sul modem (nessun modem compatibile Hayes in questo file INF).")); return 0; }
    z->model_count = n; z->from_inf = 1;
    return 1;
}
static void wizard_models(HWND h, struct wizard *z)
{
    SendDlgItemMessageA(h, W_MAKERS, LB_RESETCONTENT, 0, 0);
    SendDlgItemMessageA(h, W_MODELS, LB_RESETCONTENT, 0, 0);
    SendDlgItemMessageA(h, W_MAKERS, LB_ADDSTRING, 0, (LPARAM)(z->from_inf ? W32_TEXT("(Have Disk)", "(Disco driver)") : W32_TEXT("(Standard Modem Types)", "(Tipi di modem standard)")));
    SendDlgItemMessageA(h, W_MAKERS, LB_SETCURSEL, 0, 0);
    if (z->from_inf) for (int i = 0; i < z->model_count; i++) SendDlgItemMessageA(h, W_MODELS, LB_ADDSTRING, 0, (LPARAM)z->models[i]);
    else for (unsigned i = 0; i < tc_standard_count(); i++) SendDlgItemMessageA(h, W_MODELS, LB_ADDSTRING, 0, (LPARAM)tc_standard_name(i));
    SendDlgItemMessageA(h, W_MODELS, LB_SETCURSEL, z->from_inf ? 0 : (WPARAM)(tc_standard_count() - 1), 0);
}
static intptr_t W32API wizard_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    struct wizard *z = state(h);
    if (m == WM_INITDIALOG) {
        z = (struct wizard *)l; attach(h, z);
        if (z->page == 1) wizard_models(h, z);
        if (z->page == 2) {
            for (unsigned p = 1; p <= 4; p++) { char port[16] = "COM1"; port[3] = (char)('0' + p); SendDlgItemMessageA(h, W_PORTS, LB_ADDSTRING, 0, (LPARAM)port); }
            int at = z->found_port[0] ? z->found_port[3] - '1' : 1;
            SendDlgItemMessageA(h, W_PORTS, LB_SETCURSEL, (WPARAM)at, 0);
        }
        if (z->page == 3) {
            char msg[400]; tc_copy(msg, sizeof(msg), W32_TEXT("Your modem has been found as:\r\n\r\n", "Il modem \xe8" " stato rilevato come:\r\n\r\n"));
            tc_append(msg, sizeof(msg), z->modem.name); tc_append(msg, sizeof(msg), W32_TEXT(" on ", " su ")); tc_append(msg, sizeof(msg), z->found_port);
            if (z->ident[0]) { tc_append(msg, sizeof(msg), W32_TEXT("\r\n\r\nModem responses: ", "\r\n\r\nRisposte del modem: ")); tc_append(msg, sizeof(msg), z->ident); }
            SetDlgItemTextA(h, W_TEXT, msg);
        }
        return 1;
    }
    if (m != WM_COMMAND || !z) return 0;
    unsigned id = w & 0xffff;
    if (id == W_HAVEDISK) {
        char path[260] = "A:\\";
        if (ask(h, W32_TEXT("Install From Disk", "Installazione da disco"), W32_TEXT("Copy manufacturer's files from (path of the modem .INF file):", "Copia i file del produttore da (percorso del file .INF del modem):"), path, sizeof(path))) {
            tc_copy(z->inf_path, sizeof(z->inf_path), path);
            if (load_inf(h, z)) wizard_models(h, z);
        }
        return 1;
    }
    if (id == W_CHANGE) { RemovePropA(h, prop); EndDialog(h, W_CHANGE); return 1; }
    if (id == IDOK) {
        if (z->page == 0) z->detect = IsDlgButtonChecked(h, W_SKIP) != BST_CHECKED;
        if (z->page == 1) z->choice = (int)SendDlgItemMessageA(h, W_MODELS, LB_GETCURSEL, 0, 0);
        if (z->page == 2) { int p = (int)SendDlgItemMessageA(h, W_PORTS, LB_GETCURSEL, 0, 0); char port[8] = "COM1"; port[3] = (char)('1' + (p < 0 ? 0 : p)); tc_copy(z->found_port, sizeof(z->found_port), port); }
        if (z->page == 1 && z->choice < 0) { error_box(h, W32_TEXT("Select a modem model.", "Selezionare un modello di modem.")); return 1; }
        RemovePropA(h, prop); EndDialog(h, IDOK); return 1;
    }
    if (id == IDCANCEL) { RemovePropA(h, prop); EndDialog(h, IDCANCEL); return 1; }
    return 0;
}
static intptr_t wizard_page(HWND owner, struct wizard *z, int page)
{
    uint8_t *buf = tapi_alloc(TPL); if (!buf) return IDCANCEL;
    struct tpl t = {buf, 0};
    begin(&t, DIALOG_STYLE, 280, 180, W32_TEXT("Install New Modem", "Installazione nuovo modem"));
    if (page == 0) {
        label(&t, 10, 10, 260, W32_TEXT("CiukiOS will now try to detect your modem. Before continuing, you should:", "Verr\xe0" " ora eseguito il rilevamento del modem. Prima di continuare:"));
        label(&t, 20, 30, 250, W32_TEXT("1. If the modem is attached to your computer, make sure it is turned on.", "1. Se il modem \xe8" " collegato al computer, verificare che sia acceso."));
        label(&t, 20, 46, 250, W32_TEXT("2. Quit any programs that may be using the modem.", "2. Chiudere tutti i programmi che potrebbero usare il modem."));
        label(&t, 10, 70, 260, W32_TEXT("Click Next when you are ready to continue.", "Fare clic su Avanti quando si \xe8" " pronti per continuare."));
        check(&t, W_SKIP, 10, 120, 260, W32_TEXT("&Don't detect my modem; I will select it from a list.", "&Non rilevare il modem. Verr\xe0" " selezionato da un elenco."));
    } else if (page == 1) {
        label(&t, 10, 6, 260, W32_TEXT("Click the manufacturer and model of your modem. If your modem is not listed, or if you have an installation disk, click Have Disk.", "Fare clic sul produttore e sul modello del modem. Se il modem non \xe8" " elencato o si dispone di un disco di installazione, fare clic su Disco driver."));
        label(&t, 10, 32, 80, W32_TEXT("Manufacturers:", "Produttori:"));
        item(&t, W_MAKERS, LISTBOX, WS_TABSTOP | WS_BORDER | WS_VSCROLL, 10, 44, 100, 104, "");
        label(&t, 116, 32, 80, W32_TEXT("Models:", "Modelli:"));
        item(&t, W_MODELS, LISTBOX, WS_TABSTOP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY, 116, 44, 154, 104, "");
        button(&t, W_HAVEDISK, 10, 160, 60, W32_TEXT("&Have Disk...", "&Disco driver..."));
    } else if (page == 2) {
        label(&t, 10, 10, 260, W32_TEXT("You have selected the following modem:", "\xc8" " stato selezionato il seguente modem:"));
        item(&t, W_TEXT, STATIC, 0, 20, 26, 250, 10, z->modem.name);
        label(&t, 10, 46, 260, W32_TEXT("Select the port to use with this modem:", "Selezionare la porta da usare con questo modem:"));
        item(&t, W_PORTS, LISTBOX, WS_TABSTOP | WS_BORDER | WS_VSCROLL, 20, 60, 120, 60, "");
    } else if (page == 3) {
        item(&t, W_TEXT, STATIC, 0, 10, 10, 260, 110, "");
        button(&t, W_CHANGE, 10, 160, 60, W32_TEXT("&Change...", "&Cambia..."));
    } else {
        label(&t, 10, 10, 260, W32_TEXT("Your modem has been set up successfully.", "Il modem \xe8" " stato configurato correttamente."));
        label(&t, 10, 30, 260, W32_TEXT("If you want to change these settings, double-click the Modems icon in Control Panel, select this modem, and then click Properties.", "Per modificare queste impostazioni, fare doppio clic sull'icona Modem del Pannello di controllo, selezionare il modem e fare clic su Propriet\xe0" "."));
    }
    item(&t, IDOK, BUTTON, WS_TABSTOP | BS_DEFPUSHBUTTON, 160, 160, 54, 14, page == 4 ? W32_TEXT("Finish", "Fine") : W32_TEXT("&Next >", "&Avanti >"));
    if (page != 4) button(&t, IDCANCEL, 220, 160, 54, W32_TEXT("Cancel", "Annulla"));
    z->page = page;
    intptr_t r = DialogBoxIndirectParamA(instance(), (const DLGTEMPLATE *)buf, owner, wizard_proc, (LPARAM)z);
    tapi_free(buf);
    return r;
}
static int install_wizard(HWND owner)
{
    struct wizard *z = tapi_alloc(sizeof(*z));
    if (!z) return 0;
    w32_fill(z, 0, sizeof(*z));
    struct tc_registry r; tapi_registry(&r);
    int installed = 0;
    if (tc_modem_new_key(&r, z->modem.key)) { error_box(owner, W32_TEXT("No more modems can be installed.", "Impossibile installare altri modem.")); tapi_free(z); return 0; }
    char key[8]; tc_copy(key, sizeof(key), z->modem.key);
    if (wizard_page(owner, z, 0) != IDOK) goto done;
    int chosen = 0;
    if (z->detect) {
        run_busy(owner, W32_TEXT("Install New Modem", "Installazione nuovo modem"), W32_TEXT("Looking for a modem on COM1 to COM4...", "Ricerca di un modem da COM1 a COM4 in corso..."), detect_job, z);
        if (z->found) {
            /* identified as a Standard Modem, as Windows does when the
             * response matches no INF model */
            uint32_t speed = 28800;
            for (const char *p = z->ident; *p; p++) {
                if (tc_starts_nocase(p, "56") || tc_starts_nocase(p, "V.90") || tc_starts_nocase(p, "V90") || tc_starts_nocase(p, "V.92")) speed = 56000;
                else if ((tc_starts_nocase(p, "336") || tc_starts_nocase(p, "V.34")) && speed < 33600) speed = 33600;
            }
            tc_copy(z->modem.port, sizeof(z->modem.port), z->found_port);
            tc_modem_standard(&z->modem, speed);
            tc_copy(z->modem.key, sizeof(z->modem.key), key); tc_copy(z->modem.port, sizeof(z->modem.port), z->found_port);
            intptr_t a = wizard_page(owner, z, 3);
            if (a == IDCANCEL) goto done;
            chosen = a == IDOK;
        } else MessageBoxA(owner, W32_TEXT("CiukiOS did not find a modem attached to your computer. Select your modem from the list.", "Non \xe8" " stato trovato alcun modem collegato al computer. Selezionare il modem dall'elenco."), W32_TEXT("Install New Modem", "Installazione nuovo modem"), MB_OK | MB_ICONASTERISK);
    }
    if (!chosen) {
        if (wizard_page(owner, z, 1) != IDOK) goto done;
        tc_copy(z->modem.port, sizeof(z->modem.port), "COM2");
        if (z->from_inf) {
            if (tc_inf_install(z->inf, z->inf_size, (unsigned)z->choice, &z->modem)) { error_box(owner, W32_TEXT("This modem cannot be installed from the INF file.", "Impossibile installare il modem dal file INF.")); goto done; }
            const char *leafname = z->inf_path;
            for (const char *p = z->inf_path; *p; p++) if (*p == '\\' || *p == '/') leafname = p + 1;
            tc_copy(z->modem.inf, sizeof(z->modem.inf), leafname);
        } else tc_modem_standard(&z->modem, tc_standard_speed((unsigned)z->choice));
        tc_copy(z->modem.key, sizeof(z->modem.key), key);
        if (wizard_page(owner, z, 2) != IDOK) goto done;
        tc_copy(z->modem.port, sizeof(z->modem.port), z->found_port);
    }
    location_information(owner);
    /* make the friendly name unique, as Windows appends " #2" */
    struct tc_modem *existing = tapi_alloc(sizeof(struct tc_modem) * TC_MODEMS);
    if (existing) {
        int n = tc_modem_list(&r, existing, TC_MODEMS);
        char base[TC_NAME]; tc_copy(base, sizeof(base), z->modem.name);
        for (unsigned k = 2; k < 10; k++) {
            int clash = 0;
            for (int i = 0; i < n; i++) clash |= tc_equal_nocase(existing[i].name, z->modem.name);
            if (!clash) break;
            char num[4]; tc_utoa(num, sizeof(num), k);
            tc_copy(z->modem.name, sizeof(z->modem.name), base); tc_append(z->modem.name, sizeof(z->modem.name), " #"); tc_append(z->modem.name, sizeof(z->modem.name), num);
        }
        tapi_free(existing);
    }
    if (tc_modem_save(&r, &z->modem)) { error_box(owner, W32_TEXT("The modem could not be installed. Installing a modem requires an administrator account.", "Impossibile installare il modem. Per installare un modem \xe8" " necessario un account amministratore.")); goto done; }
    installed = 1;
    wizard_page(owner, z, 4);
done:
    tapi_free(z->inf); tapi_free(z);
    return installed;
}
struct info_job { char port[8]; char ident[256]; int result; };
static DWORD W32API info_job(void *a) { struct info_job *j = a; j->result = tapi_port_identify(j->port, j->ident, sizeof(j->ident)); return 0; }
static intptr_t W32API modems_general(HWND h, UINT m, WPARAM w, LPARAM l)
{
    struct modems *s = state(h);
    if (m == WM_INITDIALOG) { s = (struct modems *)((PROPSHEETPAGEA *)l)->lParam; attach(h, s); s->general = h; modems_fill(s); return 1; }
    if (m != WM_COMMAND || !s) return 0;
    unsigned id = w & 0xffff, code = (unsigned)(w >> 16);
    int sel = (int)SendDlgItemMessageA(h, G_LIST, LB_GETCURSEL, 0, 0);
    if (id == G_ADD) { if (install_wizard(h)) { modems_load(s); modems_fill(s); } }
    else if (id == G_REMOVE && sel >= 0 && sel < s->count) {
        if (MessageBoxA(h, W32_TEXT("Remove this modem from your computer?", "Rimuovere il modem dal computer?"), W32_TEXT("Modems Properties", "Propriet\xe0" " - Modem"), MB_YESNO | MB_ICONQUESTION) == IDYES) {
            struct tc_registry r; tapi_registry(&r);
            if (tc_modem_remove(&r, s->list[sel].key)) error_box(h, W32_TEXT("The modem could not be removed. Removing a modem requires an administrator account.", "Impossibile rimuovere il modem. Per rimuovere un modem \xe8" " necessario un account amministratore."));
            modems_load(s); modems_fill(s);
        }
    } else if ((id == G_PROPS || (id == G_LIST && code == LBN_DBLCLK)) && sel >= 0 && sel < s->count) {
        struct tc_modem *copy = tapi_alloc(sizeof(*copy));
        if (copy) { *copy = s->list[sel]; if (!tapi_modem_dialog(h, copy, 1)) { modems_load(s); modems_fill(s); } tapi_free(copy); }
    } else if (id == G_DIALPROPS) { tapi_dialing_dialog(h, 0, 0); modems_fill(s); }
    return 1;
}
static intptr_t W32API modems_diagnostics(HWND h, UINT m, WPARAM w, LPARAM l)
{
    struct modems *s = state(h);
    if (m == WM_INITDIALOG) { s = (struct modems *)((PROPSHEETPAGEA *)l)->lParam; attach(h, s); s->diagnostics = h; modems_fill(s); return 1; }
    if (m != WM_COMMAND || !s) return 0;
    unsigned id = w & 0xffff;
    int sel = (int)SendDlgItemMessageA(h, D_LIST, LB_GETCURSEL, 0, 0);
    if (sel < 0) sel = 0;
    if (id == D_INFO) {
        struct info_job j; w32_fill(&j, 0, sizeof(j));
        tc_copy(j.port, sizeof(j.port), "COM1"); j.port[3] = (char)('1' + sel);
        run_busy(h, W32_TEXT("More Info", "Ulteriori informazioni"), W32_TEXT("Communicating with the modem...", "Comunicazione con il modem in corso..."), info_job, &j);
        char msg[600]; tc_copy(msg, sizeof(msg), W32_TEXT("Port Information\r\nPort: ", "Informazioni sulla porta\r\nPorta: ")); tc_append(msg, sizeof(msg), j.port);
        if (j.result == TC_CALL_IO) tc_append(msg, sizeof(msg), W32_TEXT("\r\n\r\nThe port is already open, or it is not present on this computer.", "\r\n\r\nLa porta \xe8" " gi\xe0" " aperta oppure non \xe8" " presente nel computer."));
        else if (j.result) tc_append(msg, sizeof(msg), W32_TEXT("\r\n\r\nThe modem did not respond. Check that it is turned on and connected to this port.", "\r\n\r\nIl modem non ha risposto. Verificare che sia acceso e collegato a questa porta."));
        else { tc_append(msg, sizeof(msg), W32_TEXT("\r\n\r\nModem responses (ATI0 to ATI4):\r\n", "\r\n\r\nRisposte del modem (da ATI0 ad ATI4):\r\n")); tc_append(msg, sizeof(msg), j.ident); }
        MessageBoxA(h, msg, W32_TEXT("More Info", "Ulteriori informazioni"), MB_OK | MB_ICONASTERISK);
    } else if (id == D_DRIVER) {
        MessageBoxA(h, W32_TEXT("Telephony driver: Unimodem Service Provider (UNIMDM.TSP)\r\nPort driver: CiukiOS COM port (16550 UART)", "Driver di telefonia: Unimodem Service Provider (UNIMDM.TSP)\r\nDriver di porta: porta COM di CiukiOS (UART 16550)"), "Driver", MB_OK | MB_ICONASTERISK);
    }
    return 1;
}
/* Control Panel > Modems with no modem set up: the Install New Modem wizard
 * starts at once (Windows 98 Resource Kit, chapter 21 "Installing a modem":
 * "If no modem is currently installed on your computer, the Install New
 * Modem Wizard starts automatically"). fx-areafix2 item 5: cancelling it
 * ends the applet; Modems Properties opens only once a modem exists. The
 * sheet used to open after the cancelled wizard, a new window after the
 * program's last one had closed, so the process stayed (upd12j cp.modems
 * process_lingers exit_ms=11090). */
static int modems_ready(HWND owner, struct modems *s)
{
    w32_fill(s, 0, sizeof(*s));
    modems_load(s);
    if (s->count) return 1;
    if (!install_wizard(owner)) return 0;
    modems_load(s);
    return 1;
}
LONG tapi_modems_dialog(HWND owner)
{
    static volatile LONG open;
    if (__atomic_exchange_n(&open, 1, __ATOMIC_ACQ_REL)) return LINEERR_INUSE;
    struct modems *s = tapi_alloc(sizeof(*s));
    uint8_t *g = tapi_alloc(TPL), *d = tapi_alloc(TPL);
    LONG e = 0;
    if (!s || !g || !d) e = LINEERR_NOMEM;
    else if (!modems_ready(owner, s)) { /* the wizard was cancelled: no Modems Properties */ }
    else {
        struct tpl t = {g, 0};
        begin(&t, PAGE_STYLE, 252, 218, "General");
        label(&t, 6, 8, 240, W32_TEXT("The following &modems are set up on this computer:", "Nel computer sono configurati i seguenti &modem:"));
        item(&t, G_LIST, LISTBOX, WS_TABSTOP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY, 6, 20, 240, 90, "");
        button(&t, G_ADD, 6, 116, 60, W32_TEXT("A&dd...", "&Aggiungi...")); button(&t, G_REMOVE, 70, 116, 60, W32_TEXT("Remo&ve", "Rimuo&vi")); button(&t, G_PROPS, 186, 116, 60, W32_TEXT("P&roperties", "P&ropriet\xe0" ""));
        item(&t, 0xffff, BUTTON, BS_GROUPBOX, 6, 140, 240, 56, W32_TEXT("Dialing preferences", "Preferenze di composizione"));
        item(&t, G_FROM, STATIC, 0, 14, 156, 226, 10, "");
        label(&t, 14, 168, 226, W32_TEXT("Use Dialing Properties to change how your calls are dialed.", "Usare Propriet\xe0" " - Composizione per cambiare il modo in cui vengono composte le chiamate."));
        button(&t, G_DIALPROPS, 156, 178, 84, W32_TEXT("Dialing &Properties", "Propriet\xe0" " - &Composizione"));
        struct tpl u = {d, 0};
        begin(&u, PAGE_STYLE, 252, 218, "Diagnostics");
        label(&u, 6, 8, 240, W32_TEXT("CiukiOS detected that the following ports are installed:", "Sono state rilevate le seguenti porte installate:"));
        item(&u, D_LIST, LISTBOX, WS_TABSTOP | WS_BORDER | WS_VSCROLL, 6, 20, 240, 120, "");
        button(&u, D_DRIVER, 6, 146, 60, W32_TEXT("Dri&ver", "Dri&ver")); button(&u, D_INFO, 70, 146, 60, W32_TEXT("&More Info...", "&Ulteriori informazioni..."));
        PROPSHEETPAGEA pages[2];
        w32_fill(pages, 0, sizeof(pages));
        for (unsigned i = 0; i < 2; i++) { pages[i].dwSize = sizeof(pages[i]); pages[i].dwFlags = PSP_DLGINDIRECT; pages[i].hInstance = instance(); pages[i].lParam = (LPARAM)s; }
        pages[0].pResource = g; pages[0].pfnDlgProc = modems_general;
        pages[1].pResource = d; pages[1].pfnDlgProc = modems_diagnostics;
        PROPSHEETHEADERA hdr; w32_fill(&hdr, 0, sizeof(hdr));
        hdr.dwSize = sizeof(hdr); hdr.dwFlags = PSH_PROPSHEETPAGE | PSH_NOAPPLYNOW; hdr.hwndParent = owner; hdr.hInstance = instance();
        hdr.pszCaption = W32_TEXT("Modems Properties", "Propriet\xe0" " - Modem"); hdr.nPages = 2; hdr.ppsp = pages;
        if (PropertySheetA(&hdr) < 0) e = LINEERR_OPERATIONFAILED;
    }
    tapi_free(s); tapi_free(g); tapi_free(d);
    __atomic_store_n(&open, 0, __ATOMIC_RELEASE);
    return e;
}

/* Control Panel entry (telephon.cpl/modem.cpl call tapi32's internal
 * configuration in Windows 98): "telephony" opens Dialing Properties with
 * the Telephony Drivers tab, "modems" opens Modems Properties. */
LONG W32API internalConfig(HWND owner, const char *applet, LONG page, DWORD version)
{
    (void)page; (void)version;
    tapi_init_once();
    if (applet && tc_equal_nocase(applet, "modems")) return tapi_modems_dialog(owner);
    return tapi_dialing_dialog(owner, 0, 1);
}
