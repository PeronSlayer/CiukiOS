/* Phone Dialer (Accessories > Communications), the Windows 98 accessory on
 * top of tapi32.dll: number box with recently dialed numbers, keypad, eight
 * speed-dial buttons, Tools > Connect Using / Dialing Properties / Show Log,
 * and the assisted-telephony request recipient (tapiRequestMakeCall from
 * other programs). A call is an interactive-voice lineMakeCall: the modem
 * dials, the user lifts the receiver and clicks Talk, and the modem leaves
 * the line (RK ch. 21 "Using Phone Dialer").
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/tapi.h>
#include <w32/controls.h>
#include "dialer_model.h"
#include "../../sdk/win32/tapi32/core.h"

/* fx-l10n: DIALER.EXE is a freestanding Win32 program (no libc, no intl runtime).
 * N_()/NC_() only mark the msgids for scripts/l10n.py; dtr() translates them from
 * the table at the end of this file (generated from apps/accessories/po/it.po and
 * checked by tests/host/l10n/test_apps.py, Windows-1252 strings). */
#define N_(s) s
#define NC_(c, s) s
struct dialer_tr { const char *en, *it; };
static const char *dtr(const char *s);
extern uint16_t W32API GetUserDefaultUILanguage(void);
extern int W32API ShellAboutA(HWND, const char *, const char *, HICON);   /* shell32 */

extern char *W32API GetCommandLineA(void);
extern void W32API ExitProcess(uint32_t);
extern void W32API GetLocalTime(SYSTEMTIME *);
extern HANDLE W32API GetModuleHandleA(const char *);
typedef void *HKEY;
extern LONG W32API RegCreateKeyExA(HKEY, const char *, DWORD, char *, DWORD, DWORD, SECURITY_ATTRIBUTES *, HKEY *, DWORD *);
extern LONG W32API RegQueryValueExA(HKEY, const char *, DWORD *, DWORD *, uint8_t *, DWORD *);
extern LONG W32API RegSetValueExA(HKEY, const char *, DWORD, DWORD, const uint8_t *, DWORD);
extern LONG W32API RegDeleteValueA(HKEY, const char *);
extern LONG W32API RegCloseKey(HKEY);
#define HKCU ((HKEY)(uintptr_t)0x80000001u)

enum { ID_NUMBER = 100, ID_DIAL, ID_KEYS = 110, ID_SPEED = 130, ID_STATUS = 140,
       M_EXIT = 200, M_SPEED = 210, M_CONNECT = 220, M_DIALPROPS, M_LOG, M_ABOUT = 230,
       D_NUMBER = 300, D_NAME, D_STATUS, S_LIST = 500, S_NAME, S_NUMBER, S_CLEAR, S_DIAL,
       L_LIST = 600, L_DIAL, L_CLEAR, C_LINE = 700, C_REQUESTS, C_PROPS };
#define BUTTON 0x80
#define EDIT 0x81
#define STATIC 0x82
#define LISTBOX 0x83
#define COMBO 0x85
#define TPL 4096

static HWND window, number_box, speed_buttons[DIALER_SPEED], status_dialog;
static HANDLE instance;
static HLINEAPP app;
static DWORD lines, versions[16];
static HLINE line; static DWORD line_device = 0xffffffffu;
static HCALL call;
static LONG make_request, drop_request;
static int calling, connected, talked, request_pending, closing;
#define WM_REQUEST_DIAL (WM_USER + 10)
static struct dialer_book book;
static struct dialer_call current;
static DWORD started;
static char status_text[160];

/* ---- per-user storage ---- */
/* fx-areafix1 (LIFE), trial run d040c98b: Phone Dialer took 6.3 s to open and
 * 5.7 s to exit after End Task, most of it in registry round trips (peer
 * registry): every value opened, read or wrote and closed the key on its
 * own (three requests each, about 47 values at start and again at exit).
 * The key is opened once around a whole load or save (batch), and the exit
 * writes only what changed since the last load or save. */
static HKEY batch;
static void batch_open(void) { DWORD disp; if (RegCreateKeyExA(HKCU, DIALER_KEY, 0, 0, 0, 0x2001fu, 0, &batch, &disp)) batch = 0; }
static void batch_close(void) { if (batch) RegCloseKey(batch); batch = 0; }
static int st_get(void *ctx, const char *name, char *out, unsigned cap)
{
    (void)ctx; HKEY k = batch; DWORD disp, type = 0, size = cap;
    if (!k && RegCreateKeyExA(HKCU, DIALER_KEY, 0, 0, 0, 0x20019u, 0, &k, &disp)) return -1;
    LONG e = RegQueryValueExA(k, name, 0, &type, (uint8_t *)out, &size);
    if (k != batch) RegCloseKey(k);
    if (e || type != 1 || !size || out[size - 1]) { if (cap) out[0] = 0; return -1; }
    return 0;
}
static int st_set(void *ctx, const char *name, const char *value)
{
    (void)ctx; HKEY k = batch; DWORD disp;
    if (!k && RegCreateKeyExA(HKCU, DIALER_KEY, 0, 0, 0, 0x2001fu, 0, &k, &disp)) return -1;
    LONG e = RegSetValueExA(k, name, 0, 1, (const uint8_t *)value, tc_len(value) + 1);
    if (k != batch) RegCloseKey(k);
    return e ? -1 : 0;
}
static int st_remove(void *ctx, const char *name)
{
    (void)ctx; HKEY k = batch; DWORD disp;
    if (!k && RegCreateKeyExA(HKCU, DIALER_KEY, 0, 0, 0, 0x2001fu, 0, &k, &disp)) return -1;
    RegDeleteValueA(k, name); if (k != batch) RegCloseKey(k);
    return 0;
}
static const struct dialer_store store = {0, st_get, st_set, st_remove};
static struct dialer_book stored;   /* the book as last loaded or saved */
static int book_changed(void)
{
    const unsigned char *a = (const unsigned char *)&book, *b = (const unsigned char *)&stored;
    for (unsigned i = 0; i < sizeof(book); i++) if (a[i] != b[i]) return 1;
    return 0;
}
static void save(void)
{
    if (!book_changed()) return;
    batch_open(); int e = dialer_save(&store, &book); batch_close();
    if (e) MessageBoxA(window, dtr(N_("Phone Dialer could not save its settings.")), dtr(N_("Phone Dialer")), MB_OK | MB_ICONEXCLAMATION);
    else stored = book;
}

/* ---- dialog templates ---- */
struct tpl { uint8_t *p; unsigned at; };
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, DWORD v) { for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (i * 8)); }
static void text(struct tpl *t, const char *s) { do { if (t->at + 2 < TPL) put16(t->p + t->at, (uint8_t)*s); t->at += 2; } while (*s++); }
static void begin(struct tpl *t, int cx, int cy, const char *title)
{
    for (unsigned i = 0; i < TPL; i++) t->p[i] = 0;
    put32(t->p, WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER);
    put16(t->p + 14, (unsigned)cx); put16(t->p + 16, (unsigned)cy); t->at = 22; text(t, title);
}
static void item(struct tpl *t, unsigned id, unsigned klass, DWORD style, int x, int y, int w, int h, const char *s)
{
    t->at = (t->at + 3) & ~3u;
    if (t->at + 64 + 2 * tc_len(s) >= TPL) return;
    uint8_t *p = t->p + t->at;
    put32(p, style | WS_CHILD | WS_VISIBLE); put32(p + 4, 0);
    put16(p + 8, (unsigned)x); put16(p + 10, (unsigned)y); put16(p + 12, (unsigned)w); put16(p + 14, (unsigned)h); put16(p + 16, id);
    put16(p + 18, 0xffff); put16(p + 20, klass); t->at += 22; text(t, s); put16(t->p + t->at, 0); t->at += 2;
    put16(t->p + 8, (unsigned)(t->p[8] | t->p[9] << 8) + 1);
}
static uint8_t template_buffer[TPL];
static intptr_t run_dialog(struct tpl *t, DLGPROC proc, LPARAM l) { return DialogBoxIndirectParamA(instance, (const DLGTEMPLATE *)t->p, window, proc, l); }
static void get(HWND h, unsigned id, char *out, unsigned cap) { if (!GetDlgItemTextA(h, (int)id, out, (int)cap)) out[0] = 0; }

/* ---- line handling ---- */
static void status(const char *s) { tc_copy(status_text, sizeof(status_text), s); if (status_dialog) SetDlgItemTextA(status_dialog, D_STATUS, s); }
static void finish_log(void)
{
    if (!current.number[0]) return;
    if (talked) current.completed = 1;
    dialer_log(&book, &current);
    current.number[0] = 0;
    save();
}
static void W32API tapi_event(DWORD device, DWORD message, DWORD_PTR instance_data, DWORD_PTR p1, DWORD_PTR p2, DWORD_PTR p3);
static int open_line(void)
{
    if (line && line_device == book.line) return 1;
    if (line) { lineClose(line); line = 0; }
    if (book.line >= lines) book.line = 0;
    if (!lines) return 0;
    if (lineOpenA(app, book.line, &line, versions[book.line], 0, 0, LINECALLPRIVILEGE_NONE, LINEMEDIAMODE_INTERACTIVEVOICE, 0)) { line = 0; return 0; }
    line_device = book.line;
    return 1;
}
static intptr_t W32API status_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    if (m == WM_INITDIALOG) {
        status_dialog = h;
        SetDlgItemTextA(h, D_NUMBER, current.number);
        SetDlgItemTextA(h, D_NAME, current.name[0] ? current.name : dtr(N_("(no name)")));
        SetDlgItemTextA(h, D_STATUS, status_text);
        EnableWindow(GetDlgItem(h, IDOK), 0);
        return 1;
    }
    if (m == WM_USER + 1) {
        EnableWindow(GetDlgItem(h, IDOK), connected);
        if (!calling) {
            if (closing) { status_dialog = 0; EndDialog(h, 0); }
            else { SetDlgItemTextA(h, IDCANCEL, dtr(N_("Close"))); EnableWindow(GetDlgItem(h, IDCANCEL), 1); }
        }
        return 1;
    }
    if (m == WM_COMMAND && ((w & 0xffff) == IDOK || (w & 0xffff) == IDCANCEL)) {
        if ((w & 0xffff) == IDOK && connected) {
            /* Talk: the handset keeps the call, the modem hangs up */
            talked = 1; current.seconds = (GetTickCount() - started) / 1000;
        }
        closing = 1;
        if (call && !drop_request) { drop_request = lineDrop(call, 0, 0); if (drop_request < 0) drop_request = 0; }
        if (!call || !calling) { status_dialog = 0; EndDialog(h, 0); }
        else { status(talked ? dtr(N_("You can talk now. The modem is leaving the line...")) : dtr(N_("Hanging up..."))); EnableWindow(GetDlgItem(h, IDOK), 0); EnableWindow(GetDlgItem(h, IDCANCEL), 0); }
        return 1;
    }
    if (m == WM_CLOSE) { SendMessageA(h, WM_COMMAND, IDCANCEL, 0); return 1; }
    return 0;
}
static void check_requests(void);
static void call_ended(void)
{
    calling = connected = 0;
    if (call) { lineDeallocateCall(call); call = 0; }
    drop_request = make_request = 0;
    finish_log();
    if (status_dialog) SendMessageA(status_dialog, WM_USER + 1, 0, 0);
    talked = 0;
    if (request_pending) check_requests();
}
static void W32API tapi_event(DWORD device, DWORD message, DWORD_PTR instance_data, DWORD_PTR p1, DWORD_PTR p2, DWORD_PTR p3)
{
    (void)instance_data; (void)p3;
    if (message == LINE_REQUEST) { request_pending = 1; if (!calling) check_requests(); return; }
    if (message == LINE_REPLY) {
        if ((LONG)p1 == make_request && p2) { status(dtr(N_("The call could not be placed. Check the modem and its connection."))); calling = 0; call = 0; finish_log(); if (status_dialog) SendMessageA(status_dialog, WM_USER + 1, 0, 0); }
        return;
    }
    if (message != LINE_CALLSTATE || (HCALL)(uintptr_t)device != call) return;
    switch (p1) {
    case LINECALLSTATE_DIALTONE: status(dtr(N_("Waiting for a dial tone..."))); break;
    case LINECALLSTATE_DIALING: status(dtr(N_("Dialing..."))); break;
    case LINECALLSTATE_PROCEEDING: status(dtr(N_("Dialing..."))); break;
    case LINECALLSTATE_CONNECTED:
        connected = 1; started = GetTickCount();
        status(dtr(N_("Lift the receiver, and then click Talk. To disconnect, click Hang Up.")));
        if (status_dialog) SendMessageA(status_dialog, WM_USER + 1, 0, 0);
        break;
    case LINECALLSTATE_DISCONNECTED:
        status(p2 == LINEDISCONNECTMODE_BUSY ? dtr(N_("The line is busy.")) : p2 == LINEDISCONNECTMODE_NODIALTONE ? dtr(N_("There is no dial tone. Check that the phone line is connected.")) :
               p2 == LINEDISCONNECTMODE_NOANSWER ? dtr(N_("There was no answer.")) : dtr(N_("The call could not be completed.")));
        connected = 0;
        if (!drop_request) { drop_request = lineDrop(call, 0, 0); if (drop_request < 0) drop_request = 0; }
        break;
    case LINECALLSTATE_IDLE:
        if (!talked && status_text[0] && connected) status(dtr(N_("Disconnected.")));
        call_ended();
        break;
    default: break;
    }
}
static void dial(const char *typed, const char *name)
{
    if (calling) return;
    if (!dialer_valid_number(typed)) { MessageBoxA(window, dtr(N_("Type a telephone number of up to 40 digits. Use + and parentheses for international numbers, for example +1 (425) 555-0100.")), dtr(N_("Phone Dialer")), MB_OK | MB_ICONEXCLAMATION); return; }
    if (!lines) { MessageBoxA(window, dtr(N_("No modem is installed. Install a modem in Control Panel > Modems.")), dtr(N_("Phone Dialer")), MB_OK | MB_ICONEXCLAMATION); return; }
    char country[8], area[8], canonical[TC_ADDRESS];
    uint32_t code = 1;
    if (tapiGetLocationInfoA(country, area)) { country[0] = '1'; country[1] = 0; area[0] = 0; }
    tc_atou(country, &code);
    if (dialer_canonical(code, area, typed, canonical, sizeof(canonical))) tc_copy(canonical, sizeof(canonical), typed);
    static uint8_t out[1024];
    LINETRANSLATEOUTPUT *t = (LINETRANSLATEOUTPUT *)out;
    t->dwTotalSize = sizeof(out);
    if (lineTranslateAddressA(app, book.line < lines ? book.line : 0, versions[0], canonical, 0, 0, t)) {
        MessageBoxA(window, dtr(N_("The number cannot be dialed from the current location. Check Tools > Dialing Properties.")), dtr(N_("Phone Dialer")), MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    if (!open_line()) { MessageBoxA(window, dtr(N_("The modem is in use by another program, or it could not be opened.")), dtr(N_("Phone Dialer")), MB_OK | MB_ICONEXCLAMATION); return; }
    static uint8_t params[sizeof(LINECALLPARAMS) + 2 * DIALER_NAME + 16];
    for (unsigned i = 0; i < sizeof(params); i++) params[i] = 0;
    LINECALLPARAMS *cp = (LINECALLPARAMS *)params;
    cp->dwTotalSize = sizeof(params); cp->dwBearerMode = LINEBEARERMODE_VOICE; cp->dwMediaMode = LINEMEDIAMODE_INTERACTIVEVOICE;
    if (name && name[0]) {
        unsigned n = tc_len(name) + 1;
        cp->dwCalledPartySize = n; cp->dwCalledPartyOffset = sizeof(LINECALLPARAMS);
        tc_copy((char *)params + sizeof(LINECALLPARAMS), n, name);
    }
    for (unsigned i = 0; i < sizeof(current); i++) ((uint8_t *)&current)[i] = 0;
    tc_copy(current.number, sizeof(current.number), typed);
    tc_copy(current.name, sizeof(current.name), name ? name : "");
    SYSTEMTIME now; GetLocalTime(&now);
    current.year = now.year; current.month = now.month; current.day = now.day; current.hour = now.hour; current.minute = now.minute; current.second = now.second;
    talked = connected = closing = 0; drop_request = 0;
    make_request = lineMakeCallA(line, &call, (const char *)out + t->dwDialableStringOffset, 0, cp);
    if (make_request <= 0) {
        call = 0;
        MessageBoxA(window, make_request == (LONG)LINEERR_RESOURCEUNAVAIL || make_request == (LONG)LINEERR_CALLUNAVAIL ? dtr(N_("The modem is in use by another program.")) :
                    dtr(N_("The call could not be placed.")), dtr(N_("Phone Dialer")), MB_OK | MB_ICONEXCLAMATION);
        current.number[0] = 0;
        return;
    }
    calling = 1;
    dialer_add_recent(&book, typed);
    SendMessageA(number_box, CB_RESETCONTENT, 0, 0);
    for (unsigned i = 0; i < book.recents; i++) SendMessageA(number_box, CB_ADDSTRING, 0, (LPARAM)book.recent[i]);
    SetWindowTextA(number_box, typed);
    save();
    status(dtr(N_("Dialing...")));
    struct tpl d = {template_buffer, 0};
    begin(&d, 220, 104, dtr(N_("Dialing")));
    item(&d, 0xffff, STATIC, 0, 8, 8, 40, 10, dtr(N_("Number:"))); item(&d, D_NUMBER, STATIC, 0, 52, 8, 160, 10, "");
    item(&d, 0xffff, STATIC, 0, 8, 22, 40, 10, dtr(N_("Name:"))); item(&d, D_NAME, STATIC, 0, 52, 22, 160, 10, "");
    item(&d, D_STATUS, STATIC, 0, 8, 40, 204, 34, "");
    item(&d, IDOK, BUTTON, WS_TABSTOP | BS_DEFPUSHBUTTON, 104, 82, 50, 14, dtr(NC_("dialog:dialer-call", "&Talk")));
    item(&d, IDCANCEL, BUTTON, WS_TABSTOP, 162, 82, 50, 14, dtr(NC_("dialog:dialer-call", "&Hang Up")));
    run_dialog(&d, status_proc, 0);
    status_dialog = 0;
}
static void check_requests(void)
{
    if (calling) return;
    request_pending = 0;
    static LINEREQMAKECALL r;
    if (lineGetRequestA(app, LINEREQUESTMODE_MAKECALL, &r)) return;
    SetWindowTextA(number_box, r.szDestAddress);
    /* dial after the current message: the request may arrive in a callback */
    static char name[DIALER_NAME];
    tc_copy(name, sizeof(name), r.szCalledParty);
    PostMessageA(window, WM_REQUEST_DIAL, 0, (LPARAM)(uintptr_t)name);
    request_pending = 1;   /* more requests may be queued */
}

/* ---- speed dial ---- */
static void speed_labels(void)
{
    for (unsigned i = 0; i < DIALER_SPEED; i++) {
        char label[DIALER_NAME + 4]; label[0] = (char)('1' + i); label[1] = ' '; label[2] = 0;
        tc_append(label, sizeof(label), book.speed[i].number[0] ? book.speed[i].name : "");
        SetWindowTextA(speed_buttons[i], label);
    }
}
struct speed_edit { unsigned slot; int dial; };
static intptr_t W32API speed_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    static struct speed_edit *e;
    if (m == WM_INITDIALOG) {
        e = (struct speed_edit *)l;
        for (unsigned i = 0; i < DIALER_SPEED; i++) {
            char row[DIALER_NAME + DIALER_NUMBER + 8]; row[0] = (char)('1' + i); row[1] = ' '; row[2] = 0;
            tc_append(row, sizeof(row), book.speed[i].number[0] ? book.speed[i].name : dtr(N_("(empty)")));
            SendDlgItemMessageA(h, S_LIST, LB_ADDSTRING, 0, (LPARAM)row);
        }
        SendDlgItemMessageA(h, S_LIST, LB_SETCURSEL, e->slot, 0);
        SetDlgItemTextA(h, S_NAME, book.speed[e->slot].name); SetDlgItemTextA(h, S_NUMBER, book.speed[e->slot].number);
        SendDlgItemMessageA(h, S_NAME, EM_LIMITTEXT, DIALER_NAME - 1, 0); SendDlgItemMessageA(h, S_NUMBER, EM_LIMITTEXT, DIALER_NUMBER - 1, 0);
        return 1;
    }
    if (m != WM_COMMAND) return 0;
    unsigned id = w & 0xffff;
    if (id == S_LIST && (w >> 16) == LBN_SELCHANGE) {
        int s = (int)SendDlgItemMessageA(h, S_LIST, LB_GETCURSEL, 0, 0);
        if (s >= 0 && s < DIALER_SPEED) { e->slot = (unsigned)s; SetDlgItemTextA(h, S_NAME, book.speed[s].name); SetDlgItemTextA(h, S_NUMBER, book.speed[s].number); }
    } else if (id == IDOK || id == S_DIAL) {
        char name[DIALER_NAME], number[DIALER_NUMBER];
        get(h, S_NAME, name, sizeof(name)); get(h, S_NUMBER, number, sizeof(number));
        if (dialer_set_speed(&book, e->slot, name, number)) { MessageBoxA(h, dtr(N_("Type a name and a telephone number of up to 40 digits.")), dtr(N_("Speed Dial")), MB_OK | MB_ICONEXCLAMATION); return 1; }
        save(); speed_labels();
        e->dial = id == S_DIAL;
        EndDialog(h, IDOK);
    } else if (id == S_CLEAR) {
        dialer_set_speed(&book, e->slot, "", ""); save(); speed_labels();
        SetDlgItemTextA(h, S_NAME, ""); SetDlgItemTextA(h, S_NUMBER, "");
        char row[32]; row[0] = (char)('1' + e->slot); row[1] = ' '; row[2] = 0; tc_append(row, sizeof(row), dtr(N_("(empty)")));
        SendDlgItemMessageA(h, S_LIST, LB_DELETESTRING, e->slot, 0); SendDlgItemMessageA(h, S_LIST, LB_INSERTSTRING, e->slot, (LPARAM)row);
        SendDlgItemMessageA(h, S_LIST, LB_SETCURSEL, e->slot, 0);
    } else if (id == IDCANCEL) EndDialog(h, IDCANCEL);
    return 1;
}
static void edit_speed(unsigned slot)
{
    struct tpl d = {template_buffer, 0};
    begin(&d, 250, 132, dtr(N_("Program Speed Dial")));
    item(&d, S_LIST, LISTBOX, WS_TABSTOP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY, 8, 8, 100, 96, "");
    item(&d, 0xffff, STATIC, 0, 116, 8, 126, 10, dtr(NC_("dialog:dialer-speed", "&Name:"))); item(&d, S_NAME, EDIT, WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, 116, 20, 126, 13, "");
    item(&d, 0xffff, STATIC, 0, 116, 40, 126, 10, dtr(NC_("dialog:dialer-speed", "Nu&mber to dial:"))); item(&d, S_NUMBER, EDIT, WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, 116, 52, 126, 13, "");
    item(&d, S_CLEAR, BUTTON, WS_TABSTOP, 116, 72, 60, 14, dtr(NC_("dialog:dialer-speed", "C&lear")));
    item(&d, IDOK, BUTTON, WS_TABSTOP | BS_DEFPUSHBUTTON, 8, 112, 54, 14, dtr(NC_("dialog:dialer-speed", "&Save")));
    item(&d, S_DIAL, BUTTON, WS_TABSTOP, 68, 112, 72, 14, dtr(NC_("dialog:dialer-speed", "Save and &Dial")));
    item(&d, IDCANCEL, BUTTON, WS_TABSTOP, 188, 112, 54, 14, dtr(N_("Cancel")));
    struct speed_edit e = {slot, 0};
    if (run_dialog(&d, speed_proc, (LPARAM)&e) == IDOK && e.dial && book.speed[e.slot].number[0]) dial(book.speed[e.slot].number, book.speed[e.slot].name);
}

/* ---- call log ---- */
static intptr_t W32API log_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    if (m == WM_INITDIALOG) {
        for (unsigned i = book.logs; i > 0; i--) {
            char row[200]; dialer_log_line(&book.log[i - 1], row, sizeof(row));
            SendDlgItemMessageA(h, L_LIST, LB_ADDSTRING, 0, (LPARAM)row);
        }
        return 1;
    }
    if (m != WM_COMMAND) return 0;
    unsigned id = w & 0xffff;
    int sel = (int)SendDlgItemMessageA(h, L_LIST, LB_GETCURSEL, 0, 0);
    if ((id == L_DIAL || (id == L_LIST && (w >> 16) == LBN_DBLCLK)) && sel >= 0 && (unsigned)sel < book.logs) {
        static struct dialer_call pick;
        pick = book.log[book.logs - 1 - (unsigned)sel];
        EndDialog(h, IDOK);
        dial(pick.number, pick.name);
    } else if (id == L_CLEAR) {
        if (MessageBoxA(h, dtr(N_("Delete all entries in the call log?")), dtr(N_("Call Log")), MB_YESNO | MB_ICONQUESTION) == IDYES) {
            dialer_log_clear(&book); save(); SendDlgItemMessageA(h, L_LIST, LB_RESETCONTENT, 0, 0);
        }
    } else if (id == IDCANCEL) EndDialog(h, IDCANCEL);
    return 1;
}
static void show_log(void)
{
    struct tpl d = {template_buffer, 0};
    begin(&d, 300, 180, dtr(N_("Call Log")));
    item(&d, L_LIST, LISTBOX, WS_TABSTOP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_USETABSTOPS, 8, 8, 284, 140, "");
    item(&d, L_DIAL, BUTTON, WS_TABSTOP, 8, 158, 54, 14, dtr(NC_("dialog:dialer-log", "&Dial")));
    item(&d, L_CLEAR, BUTTON, WS_TABSTOP, 68, 158, 60, 14, dtr(NC_("dialog:dialer-log", "&Clear Log")));
    item(&d, IDCANCEL, BUTTON, WS_TABSTOP | BS_DEFPUSHBUTTON, 238, 158, 54, 14, dtr(N_("Close")));
    run_dialog(&d, log_proc, 0);
}

/* ---- Connect Using ---- */
static intptr_t W32API connect_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    if (m == WM_INITDIALOG) {
        static uint8_t caps_buf[1024];
        for (DWORD i = 0; i < lines; i++) {
            LINEDEVCAPS *c = (LINEDEVCAPS *)caps_buf; c->dwTotalSize = sizeof(caps_buf);
            const char *name = !lineGetDevCapsA(app, i, versions[i], 0, c) && c->dwLineNameSize ? (const char *)caps_buf + c->dwLineNameOffset : dtr(N_("Line"));
            SendDlgItemMessageA(h, C_LINE, CB_ADDSTRING, 0, (LPARAM)name);
        }
        SendDlgItemMessageA(h, C_LINE, CB_SETCURSEL, book.line < lines ? book.line : 0, 0);
        DWORD priority = 0;
        lineGetAppPriorityA("DIALER.EXE", 0, 0, LINEREQUESTMODE_MAKECALL, 0, &priority);
        CheckDlgButton(h, C_REQUESTS, priority == 1 ? BST_CHECKED : BST_UNCHECKED);
        EnableWindow(GetDlgItem(h, C_PROPS), lines != 0);
        return 1;
    }
    if (m != WM_COMMAND) return 0;
    unsigned id = w & 0xffff;
    if (id == C_PROPS) { int s = (int)SendDlgItemMessageA(h, C_LINE, CB_GETCURSEL, 0, 0); if (s >= 0) lineConfigDialogA((DWORD)s, h, "comm/datamodem"); }
    else if (id == IDOK) {
        int s = (int)SendDlgItemMessageA(h, C_LINE, CB_GETCURSEL, 0, 0);
        if (s >= 0 && (DWORD)s < lines) book.line = (DWORD)s;
        lineSetAppPriorityA("DIALER.EXE", 0, 0, LINEREQUESTMODE_MAKECALL, 0, IsDlgButtonChecked(h, C_REQUESTS) == BST_CHECKED);
        save();
        EndDialog(h, IDOK);
    } else if (id == IDCANCEL) EndDialog(h, IDCANCEL);
    return 1;
}
static void connect_using(void)
{
    struct tpl d = {template_buffer, 0};
    begin(&d, 260, 96, dtr(N_("Connect Using")));
    item(&d, 0xffff, STATIC, 0, 8, 8, 40, 10, dtr(NC_("dialog:dialer-connect", "&Line:")));
    item(&d, C_LINE, COMBO, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 50, 6, 140, 100, "");
    item(&d, C_PROPS, BUTTON, WS_TABSTOP, 196, 5, 56, 14, dtr(NC_("dialog:dialer-connect", "Line &Properties")));
    item(&d, C_REQUESTS, BUTTON, WS_TABSTOP | BS_AUTOCHECKBOX, 8, 34, 244, 20, dtr(NC_("dialog:dialer-connect", "&Use Phone Dialer to handle voice call requests from other programs")));
    item(&d, IDOK, BUTTON, WS_TABSTOP | BS_DEFPUSHBUTTON, 140, 74, 54, 14, "OK");
    item(&d, IDCANCEL, BUTTON, WS_TABSTOP, 198, 74, 54, 14, dtr(N_("Cancel")));
    run_dialog(&d, connect_proc, 0);
}

/* ---- main window ---- */
static void command(unsigned id)
{
    char number[DIALER_NUMBER];
    if (id == ID_DIAL || id == IDOK) {   /* Enter in the number box (IsDialogMessage) dials too */
        GetWindowTextA(number_box, number, sizeof(number));
        dial(number, 0);
    } else if (id >= ID_KEYS && id < ID_KEYS + 12) {
        static const char keys[] = "123456789*0#";
        GetWindowTextA(number_box, number, sizeof(number));
        unsigned n = tc_len(number);
        if (n + 1 < sizeof(number)) { number[n] = keys[id - ID_KEYS]; number[n + 1] = 0; SetWindowTextA(number_box, number); }
    } else if (id >= ID_SPEED && id < ID_SPEED + DIALER_SPEED) {
        unsigned s = id - ID_SPEED;
        if (book.speed[s].number[0]) dial(book.speed[s].number, book.speed[s].name); else edit_speed(s);
    } else if (id == M_SPEED) edit_speed(0);
    else if (id == M_CONNECT) connect_using();
    else if (id == M_DIALPROPS) {
        GetWindowTextA(number_box, number, sizeof(number));
        char country[8], area[8], canonical[TC_ADDRESS]; uint32_t code = 1;
        if (!tapiGetLocationInfoA(country, area)) tc_atou(country, &code); else area[0] = 0;
        int have = number[0] && !dialer_canonical(code, area, number, canonical, sizeof(canonical));
        LONG e = lineTranslateDialogA(app, book.line < lines ? book.line : 0, TAPI_CURRENT_VERSION, window, have ? canonical : 0);
        if (e && e != (LONG)LINEERR_INUSE) MessageBoxA(window, dtr(N_("Dialing Properties could not be opened.")), dtr(N_("Phone Dialer")), MB_OK | MB_ICONEXCLAMATION);
    } else if (id == M_LOG) show_log();
    else if (id == M_ABOUT) {
        /* fx-aboutui: the desktop's About window (shell32 ShellAbout, Windows 98); the message box stays as the fallback when the shell refuses. */
        if (!ShellAboutA(window, dtr(N_("Phone Dialer")), dtr(N_("Dials voice calls through your modem, using Dialing Properties.")), 0))
            MessageBoxA(window, dtr(N_("Phone Dialer\r\n\r\nDials voice calls through your modem, using the location and calling card information in Dialing Properties.")), dtr(N_("About Phone Dialer")), MB_OK | MB_ICONASTERISK);
    }
    else if (id == M_EXIT) PostMessageA(window, WM_CLOSE, 0, 0);
}
static LRESULT W32API window_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_COMMAND) { command((unsigned)(w & 0xffff)); return 0; }
    if (m == WM_REQUEST_DIAL) {
        /* tapiRequestMakeCall from another program: the request's name */
        char number[DIALER_NUMBER];
        GetWindowTextA(number_box, number, sizeof(number));
        dial(number, (const char *)(uintptr_t)l);
        return 0;
    }
    if (m == WM_CLOSE) {
        if (calling && MessageBoxA(h, dtr(N_("A call is in progress. Hang up and close Phone Dialer?")), dtr(N_("Phone Dialer")), MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
        if (call) lineDrop(call, 0, 0);
        DestroyWindow(h);
        return 0;
    }
    if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcA(h, m, w, l);
}
static HWND child(const char *klass, const char *label, DWORD style, int x, int y, int w, int hgt, unsigned id)
{ return CreateWindowExA(klass[0] == 'E' || klass[0] == 'C' ? WS_EX_CLIENTEDGE : 0, klass, label, WS_CHILD | WS_VISIBLE | style, x, y, w, hgt, window, (HMENU)(uintptr_t)id, instance, 0); }
static HMENU menus(void)
{
    HMENU bar = CreateMenu(), file = CreatePopupMenu(), edit = CreatePopupMenu(), tools = CreatePopupMenu(), help = CreatePopupMenu();
    AppendMenuA(file, MF_STRING, M_EXIT, dtr(NC_("menu:dialer-main", "E&xit")));
    AppendMenuA(edit, MF_STRING, M_SPEED, dtr(NC_("menu:dialer-main", "&Speed Dial...")));
    AppendMenuA(tools, MF_STRING, M_CONNECT, dtr(NC_("menu:dialer-main", "&Connect Using...")));
    AppendMenuA(tools, MF_STRING, M_DIALPROPS, dtr(NC_("menu:dialer-main", "&Dialing Properties...")));
    AppendMenuA(tools, MF_SEPARATOR, 0, 0);
    AppendMenuA(tools, MF_STRING, M_LOG, dtr(NC_("menu:dialer-main", "Show &Log")));
    AppendMenuA(help, MF_STRING, M_ABOUT, dtr(NC_("menu:dialer-main", "&About Phone Dialer")));
    AppendMenuA(bar, MF_POPUP, (uintptr_t)file, dtr(NC_("menu:dialer-bar", "&File")));
    AppendMenuA(bar, MF_POPUP, (uintptr_t)edit, dtr(NC_("menu:dialer-bar", "&Edit")));
    AppendMenuA(bar, MF_POPUP, (uintptr_t)tools, dtr(NC_("menu:dialer-bar", "&Tools")));
    AppendMenuA(bar, MF_POPUP, (uintptr_t)help, dtr(NC_("menu:dialer-bar", "&Help")));
    return bar;
}
void W32API entry(void)
{
    instance = GetModuleHandleA(0);
    batch_open(); dialer_load(&store, &book); batch_close();
    stored = book;
    WNDCLASSA wc = {0};
    wc.lpfnWndProc = window_proc; wc.hInstance = instance; wc.hbrBackground = (HBRUSH)(uintptr_t)16; wc.lpszClassName = "CiukiPhoneDialer";
    if (!RegisterClassA(&wc)) ExitProcess(1);
    window = CreateWindowExA(0, wc.lpszClassName, dtr(N_("Phone Dialer")), 0x00ca0000u, 120, 90, 320, 360, 0, menus(), instance, 0);   /* upd13b: 8 speed-dial buttons end at y 290 (330 clipped the last) */
    if (!window) ExitProcess(1);
    child("STATIC", dtr(NC_("dialog:dialer", "&Number to dial:")), 0, 12, 10, 200, 18, 0xffff);
    number_box = child("COMBOBOX", "", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWN | CBS_AUTOHSCROLL, 12, 30, 200, 200, ID_NUMBER);
    SendMessageA(number_box, CB_LIMITTEXT, DIALER_NUMBER - 1, 0);
    for (unsigned i = 0; i < book.recents; i++) SendMessageA(number_box, CB_ADDSTRING, 0, (LPARAM)book.recent[i]);
    child("BUTTON", dtr(NC_("dialog:dialer", "&Dial")), WS_TABSTOP | BS_DEFPUSHBUTTON, 222, 28, 76, 26, ID_DIAL);
    static const char *const keys[] = {"1", "2 ABC", "3 DEF", "4 GHI", "5 JKL", "6 MNO", "7 PQRS", "8 TUV", "9 WXYZ", "*", "0", "#"};  /* l10n-ignore */
    for (unsigned i = 0; i < 12; i++) child("BUTTON", keys[i], WS_TABSTOP, 12 + (int)(i % 3) * 64, 66 + (int)(i / 3) * 40, 60, 36, ID_KEYS + i);
    child("STATIC", dtr(N_("Speed dial")), 0, 210, 66, 90, 16, 0xffff);
    for (unsigned i = 0; i < DIALER_SPEED; i++) speed_buttons[i] = child("BUTTON", "", WS_TABSTOP, 210, 84 + (int)i * 26, 90, 24, ID_SPEED + i);
    speed_labels();
    DWORD version = TAPI_CURRENT_VERSION;
    LINEINITIALIZEEXPARAMS p = {0};
    p.dwTotalSize = sizeof(p); p.dwOptions = LINEINITIALIZEEXOPTION_USEHIDDENWINDOW;
    if (lineInitializeExA(&app, instance, tapi_event, "Phone Dialer", &lines, &version, &p)) { app = 0; lines = 0; }  /* l10n-ignore: TAPI application name */
    for (DWORD i = 0; app && i < lines && i < 16; i++) {
        LINEEXTENSIONID ext;
        if (lineNegotiateAPIVersion(app, i, 0x00010004, TAPI_CURRENT_VERSION, &versions[i], &ext)) versions[i] = 0x00010004;
    }
    if (lines > 16) lines = 16;
    /* Phone Dialer is the default recipient of tapiRequestMakeCall */
    if (app) lineRegisterRequestRecipient(app, 0, LINEREQUESTMODE_MAKECALL, 1);
    ShowWindow(window, 1);
    MSG m;
    while (GetMessageA(&m, 0, 0, 0) > 0) {
        if (!IsDialogMessageA(window, &m)) { TranslateMessage(&m); DispatchMessageA(&m); }
    }
    if (line) lineClose(line);
    if (app) { lineRegisterRequestRecipient(app, 0, LINEREQUESTMODE_MAKECALL, 0); lineShutdown(app); }
    save();
    ExitProcess(0);
}

/* BEGIN generated dialer table (tests/host/l10n/test_apps.py, CIUKI_L10N_WRITE_DIALER=1) */
static const struct dialer_tr dialer_it[] = {
    {"&About Phone Dialer", "&Informazioni su Connessione telefonica"},  /* l10n-ignore */
    {"&Clear Log", "Cancella &registro"},  /* l10n-ignore */
    {"&Connect Using...", "&Connetti tramite..."},  /* l10n-ignore */
    {"&Dial", "&Componi"},  /* l10n-ignore */
    {"&Dialing Properties...", "&Propriet\340 di composizione..."},  /* l10n-ignore */
    {"&Edit", "&Modifica"},  /* l10n-ignore */
    {"&File", "&File"},  /* l10n-ignore */
    {"&Hang Up", "&Riaggancia"},  /* l10n-ignore */
    {"&Help", "&?"},  /* l10n-ignore */
    {"&Line:", "&Linea:"},  /* l10n-ignore */
    {"&Name:", "&Nome:"},  /* l10n-ignore */
    {"&Number to dial:", "&Numero da comporre:"},  /* l10n-ignore */
    {"&Save", "&Salva"},  /* l10n-ignore */
    {"&Speed Dial...", "&Selezione rapida..."},  /* l10n-ignore */
    {"&Talk", "&Parla"},  /* l10n-ignore */
    {"&Tools", "&Strumenti"},  /* l10n-ignore */
    {"&Use Phone Dialer to handle voice call requests from other programs", "&Usa Connessione telefonica per gestire le richieste di chiamate vocali da altri programmi"},  /* l10n-ignore */
    {"(empty)", "(vuoto)"},  /* l10n-ignore */
    {"(no name)", "(senza nome)"},  /* l10n-ignore */
    {"A call is in progress. Hang up and close Phone Dialer?", "\310 in corso una chiamata. Riagganciare e chiudere Connessione telefonica?"},  /* l10n-ignore */
    {"About Phone Dialer", "Informazioni su Connessione telefonica"},  /* l10n-ignore */
    {"C&lear", "&Cancella"},  /* l10n-ignore */
    {"Call Log", "Registro chiamate"},  /* l10n-ignore */
    {"Cancel", "Annulla"},  /* l10n-ignore */
    {"Close", "Chiudi"},  /* l10n-ignore */
    {"Connect Using", "Connetti tramite"},  /* l10n-ignore */
    {"Delete all entries in the call log?", "Eliminare tutte le voci del registro chiamate?"},  /* l10n-ignore */
    {"Dialing", "Composizione in corso"},  /* l10n-ignore */
    {"Dialing Properties could not be opened.", "Impossibile aprire Propriet\340 di composizione."},  /* l10n-ignore */
    {"Dialing...", "Composizione in corso..."},  /* l10n-ignore */
    {"Dials voice calls through your modem, using Dialing Properties.", "Effettua chiamate vocali tramite il modem, usando Propriet\340 di composizione."},  /* l10n-ignore */
    {"Disconnected.", "Disconnesso."},  /* l10n-ignore */
    {"E&xit", "&Esci"},  /* l10n-ignore */
    {"Hanging up...", "Riaggancio in corso..."},  /* l10n-ignore */
    {"Lift the receiver, and then click Talk. To disconnect, click Hang Up.", "Sollevare la cornetta, quindi fare clic su Parla. Per disconnettersi, fare clic su Riaggancia."},  /* l10n-ignore */
    {"Line", "Linea"},  /* l10n-ignore */
    {"Line &Properties", "&Propriet\340 linea"},  /* l10n-ignore */
    {"Name:", "Nome:"},  /* l10n-ignore */
    {"No modem is installed. Install a modem in Control Panel > Modems.", "Nessun modem installato. Installare un modem da Pannello di controllo > Modem."},  /* l10n-ignore */
    {"Nu&mber to dial:", "Numero da co&mporre:"},  /* l10n-ignore */
    {"Number:", "Numero:"},  /* l10n-ignore */
    {"Phone Dialer", "Connessione telefonica"},  /* l10n-ignore */
    {"Phone Dialer\r\n\r\nDials voice calls through your modem, using the location and calling card information in Dialing Properties.", "Connessione telefonica\r\n\r\nEffettua chiamate vocali tramite il modem, usando le informazioni su localit\340 e carta telefonica contenute in Propriet\340 di composizione."},  /* l10n-ignore */
    {"Phone Dialer could not save its settings.", "Connessione telefonica non \350 riuscito a salvare le impostazioni."},  /* l10n-ignore */
    {"Program Speed Dial", "Programma selezione rapida"},  /* l10n-ignore */
    {"Save and &Dial", "Salva e c&omponi"},  /* l10n-ignore */
    {"Show &Log", "Mostra &registro"},  /* l10n-ignore */
    {"Speed Dial", "Selezione rapida"},  /* l10n-ignore */
    {"Speed dial", "Selezione rapida"},  /* l10n-ignore */
    {"The call could not be completed.", "Impossibile completare la chiamata."},  /* l10n-ignore */
    {"The call could not be placed.", "Impossibile effettuare la chiamata."},  /* l10n-ignore */
    {"The call could not be placed. Check the modem and its connection.", "Impossibile effettuare la chiamata. Controllare il modem e la relativa connessione."},  /* l10n-ignore */
    {"The line is busy.", "La linea \350 occupata."},  /* l10n-ignore */
    {"The modem is in use by another program, or it could not be opened.", "Il modem \350 in uso da un altro programma oppure non \350 stato possibile aprirlo."},  /* l10n-ignore */
    {"The modem is in use by another program.", "Il modem \350 in uso da un altro programma."},  /* l10n-ignore */
    {"The number cannot be dialed from the current location. Check Tools > Dialing Properties.", "Impossibile comporre il numero dalla posizione corrente. Controllare Strumenti > Propriet\340 di composizione."},  /* l10n-ignore */
    {"There is no dial tone. Check that the phone line is connected.", "Segnale di linea assente. Verificare che la linea telefonica sia collegata."},  /* l10n-ignore */
    {"There was no answer.", "Nessuna risposta."},  /* l10n-ignore */
    {"Type a name and a telephone number of up to 40 digits.", "Digitare un nome e un numero di telefono di massimo 40 cifre."},  /* l10n-ignore */
    {"Type a telephone number of up to 40 digits. Use + and parentheses for international numbers, for example +1 (425) 555-0100.", "Digitare un numero di telefono di massimo 40 cifre. Usare + e le parentesi per i numeri internazionali, ad esempio +1 (425) 555-0100."},  /* l10n-ignore */
    {"Waiting for a dial tone...", "In attesa del segnale di linea..."},  /* l10n-ignore */
    {"You can talk now. The modem is leaving the line...", "Ora \350 possibile parlare. Il modem sta lasciando la linea..."},  /* l10n-ignore */
};
static const unsigned dialer_it_count = sizeof(dialer_it) / sizeof(dialer_it[0]);

static const char *dtr(const char *s)
{
    static int italian = -1;
    if (italian < 0) italian = (GetUserDefaultUILanguage() & 0x3ff) == 0x10;
    if (!italian) return s;
    unsigned lo = 0, hi = dialer_it_count;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2; const char *a = s, *b = dialer_it[mid].en;
        while (*a && *a == *b) { a++; b++; }
        int d = (unsigned char)*a - (unsigned char)*b;
        if (!d) return dialer_it[mid].it;
        if (d < 0) hi = mid; else lo = mid + 1;
    }
    return s;
}
/* END generated dialer table */
