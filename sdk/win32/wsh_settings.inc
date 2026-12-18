/* fx-bc-net7 (AX-14): the rest of the WSH host command line and settings.
 * Private inclusion into programs/wscript/main.c after ciuki_options.inc.
 *
 *  - wscript.exe without a script shows the Windows Script Host Settings
 *    dialog ("If you don't specify a script or any script arguments,
 *    wscript.exe displays the Windows Script Host Settings dialog box",
 *    https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/wscript);
 *    it stores the per-user Timeout and DisplayLogo as //S does.
 *    cscript.exe without parameters shows its usage, as //? does (IIS 4.0
 *    WSH reference, 1998).
 *  - //H:CScript and //H:WScript register the default host: the Open verb of
 *    the script file types the WSH component registers (wsh_registration.py).
 *  - A .wsh file runs its [ScriptFile] Path with its [Options] (wsh_ini.h);
 *    a relative Path is relative to the .wsh file. Command-line switches
 *    still win (ciuki_explicit).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_WSH_SETTINGS_HOST
#include <winuser.h>
#endif
#include "ciuki_wsh_ini.h"
#include "ciuki_extfold.h"   /* fx-regcase: sdk/libreg/extfold.h, the registry's extension rule */
#ifdef CSCRIPT_BUILD
#define CIUKI_HOST_NAME L"CScript"
#else
#define CIUKI_HOST_NAME L"WScript"
#endif

static BOOL ciuki_italian(void)
{ return (GetUserDefaultUILanguage() & 0x3ff) == 0x10; }
#define CIUKI_TEXT(english, italian) (ciuki_italian() ? (italian) : (english))

static void ciuki_report(const WCHAR *text, BOOL error)
{
#ifndef CSCRIPT_BUILD
    if (wshInteractive != VARIANT_FALSE) {
        MessageBoxW(NULL, text, L"Windows Script Host", MB_OK | (error ? MB_ICONERROR : MB_ICONINFORMATION));
        return;
    }
#endif
    int n = WideCharToMultiByte(CP_ACP, 0, text, -1, NULL, 0, NULL, NULL);
    char *bytes = n > 0 ? malloc(n + 2) : NULL; DWORD wrote;
    if (!bytes) return;
    WideCharToMultiByte(CP_ACP, 0, text, -1, bytes, n, NULL, NULL);
    bytes[n - 1] = '\r'; bytes[n] = '\n';
    WriteFile(GetStdHandle(error ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE), bytes, n + 1, &wrote, NULL);
    free(bytes);
}

/* The switches this host implements (wsh_options.inc), in both languages;
 * //U is a cscript switch (WSH 5.6 "Running Your Scripts"). */
#ifdef CSCRIPT_BUILD
#define CIUKI_USAGE_U_EN L" //U         Use Unicode for redirected I/O from the console\r\n"
#define CIUKI_USAGE_U_IT L" //U         Usa Unicode per l'I/O reindirizzato dalla console\r\n"
#else
#define CIUKI_USAGE_U_EN
#define CIUKI_USAGE_U_IT
#endif
static const WCHAR *ciuki_usage_text(BOOL italian)
{
    if (italian) return
        L"Uso: " CIUKI_HOST_NAME L" nomescript.estensione [opzione...] [argomenti...]\r\n\r\n"
        L"Opzioni:\r\n"
        L" //B         Modalit\x00e0 batch: non visualizza errori e richieste degli script\r\n"
        L" //D         Attiva il debug attivo (nessun debugger installato)\r\n"
        L" //E:motore  Usa il motore indicato per eseguire lo script\r\n"
        L" //H:CScript Imposta CScript.exe come host di script predefinito\r\n"
        L" //H:WScript Imposta WScript.exe come host di script predefinito (predefinito)\r\n"
        L" //I         Modalit\x00e0 interattiva (predefinita, opposta a //B)\r\n"
        L" //Job:xxxx  Esegue un processo WSF\r\n"
        L" //Logo      Visualizza il logo (predefinito)\r\n"
        L" //Nologo    Non visualizza il logo all'esecuzione\r\n"
        L" //S         Salva le opzioni correnti della riga di comando per l'utente\r\n"
        L" //T:nn      Timeout in secondi: tempo massimo di esecuzione dello script\r\n"
        CIUKI_USAGE_U_IT
        L" //X         Esegue lo script nel debugger (nessun debugger installato)\r\n"
        L" //?         Visualizza questo messaggio";
    return
        L"Usage: " CIUKI_HOST_NAME L" scriptname.extension [option...] [arguments...]\r\n\r\n"
        L"Options:\r\n"
        L" //B         Batch mode: Suppresses script errors and prompts from displaying\r\n"
        L" //D         Enable Active Debugging (no debugger is installed)\r\n"
        L" //E:engine  Use engine for executing script\r\n"
        L" //H:CScript Changes the default script host to CScript.exe\r\n"
        L" //H:WScript Changes the default script host to WScript.exe (default)\r\n"
        L" //I         Interactive mode (default, opposite of //B)\r\n"
        L" //Job:xxxx  Execute a WSF job\r\n"
        L" //Logo      Display logo (default)\r\n"
        L" //Nologo    Prevent logo display: No banner will be shown at execution time\r\n"
        L" //S         Save current command line options for this user\r\n"
        L" //T:nn      Time out in seconds: Maximum time a script is permitted to run\r\n"
        CIUKI_USAGE_U_EN
        L" //X         Execute script in debugger (no debugger is installed)\r\n"
        L" //?         Display this message";
}
static void ciuki_usage_show(void) { ciuki_report(ciuki_usage_text(ciuki_italian()), FALSE); }

/* //H: the Open verb of every script file type of the WSH component. The
 * command strings equal the component's registration (wsh_defaults.inc). */
static const WCHAR *const ciuki_script_types[] = {L"VBSFile", L"JSFile", L"WSHFile", L"WSFFile"};
static const WCHAR ciuki_wscript_open[] = L"\"C:\\WINDOWS\\WSCRIPT.EXE\" \"%1\" %*";
static const WCHAR ciuki_cscript_open[] = L"\"C:\\WINDOWS\\COMMAND\\CSCRIPT.EXE\" \"%1\" %*";
static BOOL ciuki_host_register(int host)
{
    const WCHAR *command = host == 2 ? ciuki_cscript_open : ciuki_wscript_open;
    LONG error = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(ciuki_script_types) && !error; i++) {
        WCHAR key[64]; HKEY handle;
        swprintf(key, ARRAY_SIZE(key), L"%ls\\shell\\Open\\command", ciuki_script_types[i]);
        error = RegCreateKeyExW(HKEY_CLASSES_ROOT, key, 0, NULL, 0, KEY_SET_VALUE, NULL, &handle, NULL);
        if (!error) {
            error = RegSetValueExW(handle, NULL, 0, REG_SZ, (const BYTE *)command, (DWORD)((wcslen(command) + 1) * sizeof(WCHAR)));
            RegCloseKey(handle);
        }
    }
    WCHAR text[160];
    if (error) swprintf(text, ARRAY_SIZE(text), CIUKI_TEXT(L"The default script host could not be changed (error %ld).",
                        L"Impossibile modificare l'host di script predefinito (errore %ld)."), (long)error);
    else swprintf(text, ARRAY_SIZE(text), CIUKI_TEXT(L"The default script host is now set to \"%ls\".",
                  L"L'host di script predefinito \x00e8 ora \"%ls\"."), host == 2 ? L"cscript.exe" : L"wscript.exe");
    ciuki_report(text, error != 0);
    return !error;
}

/* .wsh: replace the script by the one it names and apply its options. */
static WCHAR ciuki_wsh_target[MAX_PATH];
static BOOL ciuki_wsh_redirect(WCHAR **filename, WCHAR **filepart)
{
    WCHAR text[MAX_PATH + 96];
    HANDLE file = CreateFileW(scriptFullName, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    char bytes[4096]; DWORD got = 0; struct ciuki_wsh_settings settings;
    BOOL ok = file != INVALID_HANDLE_VALUE && ReadFile(file, bytes, sizeof(bytes), &got, NULL);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    if (!ok || got == sizeof(bytes) || ciuki_wsh_parse(bytes, got, &settings)) {
        swprintf(text, ARRAY_SIZE(text), CIUKI_TEXT(L"%ls: the settings file names no script ([ScriptFile] Path=).",
                 L"%ls: il file di impostazioni non indica alcuno script ([ScriptFile] Path=)."), scriptFullName);
        ciuki_report(text, TRUE);
        return FALSE;
    }
    WCHAR path[MAX_PATH], combined[MAX_PATH];
    if (!MultiByteToWideChar(CP_ACP, 0, settings.path, -1, path, ARRAY_SIZE(path))) return FALSE;
    BOOL absolute = (path[0] && path[1] == L':') || path[0] == L'\\' || path[0] == L'/';
    if (!absolute) {
        size_t dir = (size_t)(*filepart - scriptFullName);
        if (dir + wcslen(path) >= ARRAY_SIZE(combined)) return FALSE;
        memcpy(combined, scriptFullName, dir * sizeof(WCHAR));
        wcscpy(combined + dir, path);
    } else wcscpy(combined, path);
    DWORD n = GetFullPathNameW(combined, ARRAY_SIZE(ciuki_wsh_target), ciuki_wsh_target, NULL);
    const WCHAR *dot = n ? wcsrchr(ciuki_wsh_target, L'.') : NULL;
    if (!n || n >= ARRAY_SIZE(ciuki_wsh_target) || (dot && ciuki_reg_name_is_u16((const uint16_t *)dot + 1, "wsh")) ||
        GetFileAttributesW(ciuki_wsh_target) == INVALID_FILE_ATTRIBUTES) {
        swprintf(text, ARRAY_SIZE(text), CIUKI_TEXT(L"Cannot find the script \"%ls\" named by the settings file.",
                 L"Impossibile trovare lo script \"%ls\" indicato dal file di impostazioni."), path);
        ciuki_report(text, TRUE);
        return FALSE;
    }
    if (settings.has_timeout && !(ciuki_explicit & CIUKI_SET_TIMEOUT)) ciuki_timeout_set(settings.timeout);
    if (settings.has_logo && !(ciuki_explicit & CIUKI_SET_LOGO)) ciuki_logo = settings.logo != 0;
    if (settings.has_batch && !(ciuki_explicit & CIUKI_SET_INTERACTIVE)) wshInteractive = settings.batch ? VARIANT_FALSE : VARIANT_TRUE;
    wcscpy(scriptFullName, ciuki_wsh_target);
    WCHAR *slash = wcsrchr(scriptFullName, L'\\'), *forward = wcsrchr(scriptFullName, L'/');
    if (forward > slash) slash = forward;
    *filepart = slash ? slash + 1 : scriptFullName;
    *filename = scriptFullName;
    return TRUE;
}

/* ---- Windows Script Host Settings dialog (wscript.exe without a script) ---- */
enum { CIUKI_ID_STOP = 100, CIUKI_ID_SECONDS, CIUKI_ID_SECONDS_LABEL, CIUKI_ID_LOGO };
/* The values the OK button stores: the seconds only count while "Stop" is
 * checked and must then be 1..32767 (the //T limit). */
static __attribute__((unused)) BOOL ciuki_settings_values(BOOL stop, const WCHAR *seconds, BOOL logo, LONG *timeout, BOOL *show_logo)
{
    LONG value = 0;
    if (stop && (!ciuki_number(seconds, &value) || !value)) return FALSE;
    *timeout = stop ? value : 0; *show_logo = logo;
    return TRUE;
}
/* DLGTEMPLATE + DLGITEMTEMPLATEs in memory (no resource script): returns
 * the WORD count or 0 when cap is too small. Font: DS_SETFONT 8 pt
 * "MS Sans Serif", like the Windows 98 property pages. */
struct ciuki_dialog_item { DWORD style; short x, y, cx, cy; WORD id, atom; const WCHAR *text; };
static size_t ciuki_put_text(WORD *out, size_t at, size_t cap, const WCHAR *text)
{
    do { if (at >= cap) return 0; out[at++] = *text; } while (*text++);
    return at;
}
static __attribute__((unused)) size_t ciuki_dialog_template(WORD *out, size_t cap, const WCHAR *title, const struct ciuki_dialog_item *items,
                                    unsigned count, short cx, short cy)
{
    size_t at = 0;
    if (cap < 13) return 0;
    DWORD style = DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU;
    out[at++] = LOWORD(style); out[at++] = HIWORD(style); out[at++] = 0; out[at++] = 0;
    out[at++] = (WORD)count; out[at++] = 0; out[at++] = 0; out[at++] = (WORD)cx; out[at++] = (WORD)cy;
    out[at++] = 0; out[at++] = 0;                         /* no menu, default class */
    if (!(at = ciuki_put_text(out, at, cap, title)) || at >= cap) return 0;
    out[at++] = 8;
    if (!(at = ciuki_put_text(out, at, cap, L"MS Sans Serif"))) return 0;
    for (unsigned i = 0; i < count; i++) {
        if (at & 1) { if (at >= cap) return 0; out[at++] = 0; }   /* DWORD alignment */
        if (at + 11 > cap) return 0;
        DWORD s = items[i].style | WS_CHILD | WS_VISIBLE;
        out[at++] = LOWORD(s); out[at++] = HIWORD(s); out[at++] = 0; out[at++] = 0;
        out[at++] = (WORD)items[i].x; out[at++] = (WORD)items[i].y; out[at++] = (WORD)items[i].cx; out[at++] = (WORD)items[i].cy;
        out[at++] = items[i].id; out[at++] = 0xffff; out[at++] = items[i].atom;
        if (!(at = ciuki_put_text(out, at, cap, items[i].text)) || at >= cap) return 0;
        out[at++] = 0;                                    /* no creation data */
    }
    return at;
}
static __attribute__((unused)) unsigned ciuki_settings_items(struct ciuki_dialog_item items[6], BOOL italian)
{
    const struct ciuki_dialog_item list[6] = {
        {BS_AUTOCHECKBOX | WS_TABSTOP, 8, 8, 236, 10, CIUKI_ID_STOP, 0x0080,
         italian ? L"&Interrompi lo script dopo il numero di secondi specificato:" : L"&Stop script after specified number of seconds:"},
        {SS_LEFT, 22, 25, 40, 8, CIUKI_ID_SECONDS_LABEL, 0x0082, italian ? L"Seco&ndi:" : L"Seco&nds:"},
        {ES_NUMBER | ES_LEFT | WS_BORDER | WS_TABSTOP, 64, 23, 40, 12, CIUKI_ID_SECONDS, 0x0081, L""},
        {BS_AUTOCHECKBOX | WS_TABSTOP, 8, 44, 236, 10, CIUKI_ID_LOGO, 0x0080,
         italian ? L"&Visualizza il logo quando gli script vengono eseguiti nella console dei comandi"
                 : L"&Display logo when script executed in command console"},
        {BS_DEFPUSHBUTTON | WS_TABSTOP, 136, 70, 50, 14, IDOK, 0x0080, L"OK"},
        {BS_PUSHBUTTON | WS_TABSTOP, 194, 70, 50, 14, IDCANCEL, 0x0080, italian ? L"Annulla" : L"Cancel"}};
    for (unsigned i = 0; i < 6; i++) items[i] = list[i];
    return 6;
}
#ifndef CSCRIPT_BUILD
static void ciuki_settings_enable(HWND dialog)
{
    BOOL stop = IsDlgButtonChecked(dialog, CIUKI_ID_STOP) == BST_CHECKED;
    EnableWindow(GetDlgItem(dialog, CIUKI_ID_SECONDS), stop);
    EnableWindow(GetDlgItem(dialog, CIUKI_ID_SECONDS_LABEL), stop);
}
static INT_PTR CALLBACK ciuki_settings_proc(HWND dialog, UINT message, WPARAM wparam, LPARAM lparam)
{
    (void)lparam;
    switch (message) {
    case WM_INITDIALOG: {
        WCHAR seconds[8];
        LONG timeout = ciuki_wsh_get_timeout();
        swprintf(seconds, ARRAY_SIZE(seconds), L"%ld", (long)(timeout ? timeout : 10));
        CheckDlgButton(dialog, CIUKI_ID_STOP, timeout ? BST_CHECKED : BST_UNCHECKED);
        SetDlgItemTextW(dialog, CIUKI_ID_SECONDS, seconds);
        SendDlgItemMessageW(dialog, CIUKI_ID_SECONDS, EM_LIMITTEXT, 5, 0);
        CheckDlgButton(dialog, CIUKI_ID_LOGO, ciuki_logo ? BST_CHECKED : BST_UNCHECKED);
        ciuki_settings_enable(dialog);
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wparam) == CIUKI_ID_STOP) { ciuki_settings_enable(dialog); return TRUE; }
        if (LOWORD(wparam) == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
        if (LOWORD(wparam) == IDOK) {
            WCHAR seconds[8] = {0}; LONG timeout; BOOL logo;
            GetDlgItemTextW(dialog, CIUKI_ID_SECONDS, seconds, ARRAY_SIZE(seconds));
            if (!ciuki_settings_values(IsDlgButtonChecked(dialog, CIUKI_ID_STOP) == BST_CHECKED, seconds,
                                       IsDlgButtonChecked(dialog, CIUKI_ID_LOGO) == BST_CHECKED, &timeout, &logo)) {
                MessageBoxW(dialog, CIUKI_TEXT(L"Enter a number of seconds from 1 to 32767.",
                                               L"Immettere un numero di secondi compreso tra 1 e 32767."),
                            L"Windows Script Host", MB_OK | MB_ICONEXCLAMATION);
                SetFocus(GetDlgItem(dialog, CIUKI_ID_SECONDS));
                return TRUE;
            }
            ciuki_timeout_set(timeout); ciuki_logo = logo;
            if (!ciuki_options_save()) {
                MessageBoxW(dialog, CIUKI_TEXT(L"The settings could not be saved.", L"Impossibile salvare le impostazioni."),
                            L"Windows Script Host", MB_OK | MB_ICONERROR);
                return TRUE;
            }
            EndDialog(dialog, IDOK);
            return TRUE;
        }
        break;
    }
    return FALSE;
}
#endif
/* No script on the command line. */
static int ciuki_no_script(void)
{
#ifdef CSCRIPT_BUILD
    ciuki_usage_show();
    return 0;
#else
    struct ciuki_dialog_item items[6]; WORD buffer[1024];
    BOOL italian = ciuki_italian();
    unsigned count = ciuki_settings_items(items, italian);
    if (!ciuki_dialog_template(buffer, ARRAY_SIZE(buffer),
                               italian ? L"Impostazioni di Windows Script Host" : L"Windows Script Host Settings",
                               items, count, 252, 92)) return 1;
    INT_PTR r = DialogBoxIndirectParamW(GetModuleHandleW(NULL), (const DLGTEMPLATE *)buffer, NULL, ciuki_settings_proc, 0);
    return r == -1 ? 1 : 0;
#endif
}
