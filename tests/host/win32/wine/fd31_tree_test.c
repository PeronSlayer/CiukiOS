/* fx-t31-ddraw: unit test of the reused Wine 10.0 comdlg32 filedlg31.c with
 * the CiukiOS patches (0017, 0023), compiled natively. test_fd31_tree.py
 * extracts the pinned source, applies the comdlg32 patches and writes
 * unit.c (filedlg31.c with its shlwapi/cdlg includes narrowed to what the
 * file uses); this file includes it and stands in for USER, GDI and the
 * file system: a dialog with lst2 and stc1, an owner-drawn list box, a
 * folder tree on drive C. It checks the Windows 3.1-style "Directories"
 * list (Wine bug 48589): root and path folders open and indented, then the
 * sorted subfolders closed, plain names, the drawing per level, and the
 * double click opening the folder an item names.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "unit.c"
#ifndef FD31_INDENT
#define FD31_INDENT 8 /* the unpatched source has no levels */
#endif
#include <stdio.h>
#include <stdlib.h>

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FD31 CHECK %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* ---- wide strings (the PE build has msvcrt's 16-bit wcs functions) ---- */
size_t fd31_wcslen(const WCHAR *s) { size_t n = 0; while (s[n]) n++; return n; }
WCHAR *fd31_wcschr(const WCHAR *s, WCHAR c) { for (;; s++) { if (*s == c) return (WCHAR *)s; if (!*s) return NULL; } }
WCHAR *fd31_wcsrchr(const WCHAR *s, WCHAR c) { const WCHAR *r = NULL; for (;; s++) { if (*s == c) r = s; if (!*s) return (WCHAR *)r; } }
static WCHAR up(WCHAR c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
int fd31_wcsicmp(const WCHAR *a, const WCHAR *b) { while (*a && up(*a) == up(*b)) a++, b++; return up(*a) - up(*b); }
int WINAPI lstrcmpW(LPCWSTR a, LPCWSTR b) { while (*a && *a == *b) a++, b++; return *a - *b; }
int WINAPI lstrcmpiW(LPCWSTR a, LPCWSTR b) { return fd31_wcsicmp(a, b); }
static void w(WCHAR *out, const char *s) { while ((*out++ = (unsigned char)*s++)) {} }
static int same(const WCHAR *a, const char *s) { while (*a && *a == (unsigned char)*s) a++, s++; return !*a && !*s; }
static void narrow(char *out, const WCHAR *s) { while ((*out++ = (char)*s++)) {} }

/* ---- heap ---- */
HANDLE WINAPI GetProcessHeap(void) { return (HANDLE)1; }
LPVOID WINAPI HeapAlloc(HANDLE h, DWORD f, SIZE_T n) { (void)h; return f & HEAP_ZERO_MEMORY ? calloc(1, n) : malloc(n); }
LPVOID WINAPI HeapReAlloc(HANDLE h, DWORD f, LPVOID p, SIZE_T n) { (void)h; (void)f; return realloc(p, n); }
BOOL WINAPI HeapFree(HANDLE h, DWORD f, LPVOID p) { (void)h; (void)f; free(p); return TRUE; }

/* ---- the folder tree on drive C (paths without the trailing '\') ---- */
static const char *const tree[] = {"C:\\GIOCHI", "C:\\GIOCHI\\HALF-LIFE", "C:\\GIOCHI\\HALF-LIFE\\valve",
                                   "C:\\GIOCHI\\HALF-LIFE\\cstrike", "C:\\GIOCHI\\HALF-LIFE\\Bshift",
                                   "C:\\Programmi", "C:\\GIOCHI\\HALF-LIFE\\SYSDATA",
                                   "\\\\SRV\\GAMES", "\\\\SRV\\GAMES\\quake", 0};
/* A hidden+system folder: DlgDirList(DDL_DIRECTORY | DDL_EXCLUSIVE) leaves it out. */
static const char *const hidden = "C:\\GIOCHI\\HALF-LIFE\\SYSDATA";
static const char *const files[] = {"C:\\GIOCHI\\HALF-LIFE\\hl.exe", "C:\\AUTOEXEC.BAT", 0};
static char cwd[MAX_PATH] = "C:\\GIOCHI\\HALF-LIFE";
static int is_dir(const char *p) {
    if (!strcmp(p, "C:\\") || !strcmp(p, "E:\\")) return 1;
    for (int i = 0; tree[i]; i++) if (!strcasecmp(tree[i], p)) return 1;
    return 0;
}
BOOL WINAPI SetCurrentDirectoryW(LPCWSTR path) {
    char p[MAX_PATH], rel[MAX_PATH]; narrow(rel, path);
    if (rel[1] == ':' || (rel[0] == '\\' && rel[1] == '\\')) strcpy(p, rel);
    else if (!strcmp(rel, "..")) { strcpy(p, cwd); char *cut = strrchr(p, '\\'); if (cut) *cut = 0; }
    else snprintf(p, sizeof(p), "%s\\%s", cwd, rel);   /* relative (DlgDirList's "[name]") */
    size_t n = strlen(p);
    if (n == 2 && p[1] == ':') { p[2] = '\\'; p[3] = 0; n = 3; }
    if (p[1] == ':') p[0] = (char)up(p[0]);
    if (n > 3 && p[n - 1] == '\\') p[--n] = 0;
    if (!is_dir(p)) return FALSE;
    strcpy(cwd, p);
    return TRUE;
}
DWORD WINAPI GetCurrentDirectoryW(DWORD n, LPWSTR out) {
    if (strlen(cwd) + 1 > n) return strlen(cwd) + 1;
    w(out, cwd); return strlen(cwd);
}
DWORD WINAPI GetCurrentDirectoryA(DWORD n, LPSTR out) { snprintf(out, n, "%s", cwd); return strlen(cwd); }
/* FindFirstFileW over "<dir>\*.*": ".", "..", the children, files included. */
static struct { char names[16][MAX_PATH]; int dirs[16], hide[16], count, at; } search;
HANDLE WINAPI FindFirstFileW(LPCWSTR spec, WIN32_FIND_DATAW *data) {
    char dir[MAX_PATH]; narrow(dir, spec);
    char *star = strrchr(dir, '\\'); if (!star) return INVALID_HANDLE_VALUE;
    *star = 0; if (strlen(dir) == 2) strcat(dir, "\\");
    size_t n = strlen(dir);
    search.count = search.at = 0;
    memset(search.hide, 0, sizeof(search.hide));
    strcpy(search.names[search.count], "."); search.dirs[search.count++] = 1;
    strcpy(search.names[search.count], ".."); search.dirs[search.count++] = 1;
    for (int k = 0; k < 2; k++)
        for (int i = 0; (k ? files : tree)[i]; i++) {
            const char *p = (k ? files : tree)[i];
            size_t prefix = dir[n - 1] == '\\' ? n : n + 1;
            if (strncasecmp(p, dir, n) || (dir[n - 1] != '\\' && p[n] != '\\') || strchr(p + prefix, '\\')) continue;
            search.hide[search.count] = !k && !strcasecmp(p, hidden);
            strcpy(search.names[search.count], p + prefix); search.dirs[search.count++] = !k;
        }
    if (!FindNextFileW((HANDLE)7, data)) return INVALID_HANDLE_VALUE;
    return (HANDLE)7;
}
BOOL WINAPI FindNextFileW(HANDLE h, WIN32_FIND_DATAW *data) {
    (void)h;
    if (search.at >= search.count) return FALSE;
    memset(data, 0, sizeof(*data));
    data->dwFileAttributes = search.dirs[search.at] ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_ARCHIVE;
    if (search.hide[search.at]) data->dwFileAttributes |= FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM;
    w(data->cFileName, search.names[search.at++]);
    return TRUE;
}
BOOL WINAPI FindClose(HANDLE h) { (void)h; return TRUE; }

/* ---- the dialog: lst2 (owner-drawn list box) and stc1 ---- */
#define DLG ((HWND)0x100)
#define LIST ((HWND)0x102)
#define DRIVES ((HWND)0x103)
static WCHAR drive_text[6] = {'[', '-', 'e', '-', ']', 0};
static struct { WCHAR text[32][MAX_PATH]; LPARAM data[32]; int count, sel; } box = {.sel = -1};
static WCHAR static1[MAX_PATH];
HWND WINAPI GetDlgItem(HWND d, INT id) { return d != DLG ? NULL : id == lst2 ? LIST : id == cmb2 ? DRIVES : NULL; }
LRESULT WINAPI SendMessageW(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (h == DRIVES && m == CB_GETCURSEL) return 0;
    if (h == DRIVES && m == CB_GETLBTEXTLEN) return 5;
    if (h == DRIVES && m == CB_GETLBTEXT) {
        memcpy((void *)lp, drive_text, sizeof(drive_text));
        return 5;
    }
    if (h != LIST) return 0;
    switch (m) {
    case LB_RESETCONTENT: box.count = 0; box.sel = -1; return 0;
    case LB_INSERTSTRING: {
        int at = (int)wp < 0 ? box.count : (int)wp;
        for (int i = box.count; i > at; i--) { memcpy(box.text[i], box.text[i - 1], sizeof(box.text[0])); box.data[i] = box.data[i - 1]; }
        memcpy(box.text[at], (const WCHAR *)lp, (fd31_wcslen((const WCHAR *)lp) + 1) * sizeof(WCHAR));
        box.data[at] = 0; box.count++; return at;
    }
    case LB_ADDSTRING: return SendMessageW(h, LB_INSERTSTRING, -1, lp);
    case LB_SETITEMDATA: if ((int)wp >= box.count) return LB_ERR; box.data[wp] = lp; return 0;
    case LB_GETITEMDATA: return (int)wp < box.count ? box.data[wp] : LB_ERR;
    case LB_SETCURSEL: box.sel = (int)wp < box.count ? (int)wp : -1; return box.sel;
    case LB_GETCURSEL: return box.sel < 0 ? LB_ERR : box.sel;
    case LB_GETCOUNT: return box.count;
    case LB_GETTEXTLEN: return (int)wp < box.count ? (LRESULT)fd31_wcslen(box.text[wp]) : LB_ERR;
    case LB_GETTEXT: if ((int)wp >= box.count) return LB_ERR;
        memcpy((WCHAR *)lp, box.text[wp], (fd31_wcslen(box.text[wp]) + 1) * sizeof(WCHAR)); return fd31_wcslen(box.text[wp]);
    }
    return 0;
}
LRESULT WINAPI SendDlgItemMessageW(HWND d, INT id, UINT m, WPARAM wp, LPARAM lp) { return SendMessageW(GetDlgItem(d, id), m, wp, lp); }
/* DlgDirList as USER implements it: the path in the static and, for a list,
 * "[..]" and "[name]" for every subfolder (what the unpatched dialog shows). */
INT WINAPI DlgDirListW(HWND d, LPWSTR spec, INT list, INT path, UINT type) {
    (void)spec; (void)type;
    if (path == stc1) w(static1, cwd);
    if (list == lst2) {
        WIN32_FIND_DATAW data; WCHAR name[MAX_PATH], pattern[MAX_PATH];
        SendDlgItemMessageW(d, lst2, LB_RESETCONTENT, 0, 0);
        char p[MAX_PATH]; snprintf(p, sizeof(p), "%s%s*.*", cwd, cwd[strlen(cwd) - 1] == '\\' ? "" : "\\");
        w(pattern, p);
        if (FindFirstFileW(pattern, &data) != INVALID_HANDLE_VALUE)
            do if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !same(data.cFileName, ".") &&
                   !(data.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN)) {
                name[0] = '['; memcpy(name + 1, data.cFileName, (fd31_wcslen(data.cFileName) + 1) * 2);
                size_t n = fd31_wcslen(name); name[n] = ']'; name[n + 1] = 0;
                SendDlgItemMessageW(d, lst2, LB_ADDSTRING, 0, (LPARAM)name);
            } while (FindNextFileW(0, &data));
    }
    return TRUE;
}
INT WINAPI DlgDirListComboBoxW(HWND d, LPWSTR s, INT l, INT p, UINT t) { (void)d; (void)s; (void)l; (void)p; (void)t; return TRUE; }

/* ---- drawing records ---- */
static struct { int x, y; HICON icon; } icon_draw;
static struct { int x; RECT clip; WCHAR text[MAX_PATH]; int opaque_text; } text_draw;
BOOL WINAPI DrawIconEx(HDC dc, INT x, INT y, HICON i, INT cx, INT cy, UINT step, HBRUSH b, UINT f) {
    (void)dc; (void)cx; (void)cy; (void)step; (void)b; (void)f; icon_draw.x = x; icon_draw.y = y; icon_draw.icon = i; return TRUE;
}
BOOL WINAPI ExtTextOutW(HDC dc, INT x, INT y, UINT f, const RECT *r, LPCWSTR s, UINT n, const INT *dx) {
    (void)dc; (void)y; (void)f; (void)dx;
    if (!s || !n) return TRUE;
    text_draw.x = x; text_draw.clip = *r; memcpy(text_draw.text, s, n * 2); text_draw.text[n] = 0; return TRUE;
}
COLORREF WINAPI SetBkColor(HDC d, COLORREF c) { (void)d; (void)c; return 0; }
COLORREF WINAPI SetTextColor(HDC d, COLORREF c) { (void)d; (void)c; return 0; }
DWORD WINAPI GetSysColor(INT i) { (void)i; return 0; }
BOOL WINAPI DrawFocusRect(HDC d, const RECT *r) { (void)d; (void)r; return TRUE; }
HANDLE WINAPI LoadImageA(HINSTANCE i, LPCSTR n, UINT t, INT cx, INT cy, UINT f) {
    (void)i; (void)t; (void)cx; (void)cy; (void)f;
    return !strcmp(n, "FOLDER") ? (HANDLE)0x11 : !strcmp(n, "FOLDER2") ? (HANDLE)0x12 :
           !strcmp(n, "CDROM") ? (HANDLE)0x14 : (HANDLE)0x13;
}

/* ---- the rest of filedlg31.c's imports, unused by these paths ---- */
HINSTANCE COMDLG32_hInstance;
void COMDLG32_SetCommDlgExtendedError(DWORD e) { (void)e; }
HCURSOR WINAPI LoadCursorA(HINSTANCE i, LPCSTR n) { (void)i; (void)n; return NULL; }
HCURSOR WINAPI SetCursor(HCURSOR c) { (void)c; return NULL; }
INT_PTR WINAPI DialogBoxIndirectParamA(HINSTANCE a, LPCDLGTEMPLATEA b, HWND c, DLGPROC d, LPARAM e) { (void)a; (void)b; (void)c; (void)d; (void)e; return -1; }
INT_PTR WINAPI DialogBoxIndirectParamW(HINSTANCE a, LPCDLGTEMPLATEW b, HWND c, DLGPROC d, LPARAM e) { (void)a; (void)b; (void)c; (void)d; (void)e; return -1; }
BOOL WINAPI EndDialog(HWND h, INT_PTR r) { (void)h; (void)r; return TRUE; }
HRSRC WINAPI FindResourceA(HMODULE m, LPCSTR n, LPCSTR t) { (void)m; (void)n; (void)t; return NULL; }
HRSRC WINAPI FindResourceW(HMODULE m, LPCWSTR n, LPCWSTR t) { (void)m; (void)n; (void)t; return NULL; }
HGLOBAL WINAPI LoadResource(HMODULE m, HRSRC r) { (void)m; (void)r; return NULL; }
LPVOID WINAPI LockResource(HGLOBAL g) { (void)g; return NULL; }
INT WINAPI LoadStringW(HINSTANCE i, UINT id, LPWSTR b, INT n) { (void)i; (void)id; if (n) b[0] = 0; return 0; }
UINT WINAPI GetDlgItemTextW(HWND d, INT id, LPWSTR s, INT n) { (void)d; (void)id; if (n) s[0] = 0; return 0; }
BOOL WINAPI SetDlgItemTextW(HWND d, INT id, LPCWSTR s) { (void)d; if (id == stc1) memcpy(static1, s, (fd31_wcslen(s) + 1) * 2); return TRUE; }
UINT WINAPI GetDriveTypeA(LPCSTR r) { (void)r; return DRIVE_FIXED; }
UINT WINAPI GetDriveTypeW(LPCWSTR r) {
    CHECK(r[1] == ':' && r[2] == '\\' && !r[3]);
    return r[0] == 'e' ? DRIVE_CDROM : DRIVE_FIXED;
}
static BOOL no_label;
BOOL WINAPI GetVolumeInformationW(LPCWSTR r, LPWSTR label, DWORD cap, LPDWORD serial,
                                  LPDWORD component, LPDWORD flags, LPWSTR fs, DWORD fcap) {
    (void)serial; (void)component; (void)flags; (void)fs; (void)fcap;
    CHECK(r[1] == ':' && r[2] == '\\' && !r[3] && cap >= 8);
    if (no_label) return FALSE;
    w(label, r[0] == 'e' ? "HALFLIFE" : r[0] == 'd' ? "DATA" : "CIUKIOS");
    return TRUE;
}
DWORD WINAPI GetFullPathNameW(LPCWSTR n, DWORD l, LPWSTR b, LPWSTR *f) { (void)n; (void)l; (void)b; (void)f; return 0; }
DWORD WINAPI GetShortPathNameW(LPCWSTR a, LPWSTR b, DWORD n) { (void)a; (void)b; (void)n; return 0; }
HANDLE WINAPI GetPropA(HWND h, LPCSTR n) { (void)h; (void)n; return NULL; }
HANDLE WINAPI RemovePropA(HWND h, LPCSTR n) { (void)h; (void)n; return NULL; }
BOOL WINAPI SetPropA(HWND h, LPCSTR n, HANDLE v) { (void)h; (void)n; (void)v; return TRUE; }
INT WINAPI GetWindowTextLengthW(HWND h) { (void)h; return 0; }
INT WINAPI GetWindowTextW(HWND h, LPWSTR s, INT n) { (void)h; if (n) s[0] = 0; return 0; }
BOOL WINAPI SetWindowTextW(HWND h, LPCWSTR s) { (void)h; (void)s; return TRUE; }
BOOL WINAPI ShowWindow(HWND h, INT c) { (void)h; (void)c; return TRUE; }
UINT WINAPI RegisterWindowMessageA(LPCSTR s) { (void)s; return 0xc000; }
INT WINAPI MultiByteToWideChar(UINT c, DWORD f, LPCSTR s, INT n, LPWSTR d, INT m) { (void)c; (void)f; (void)s; (void)n; (void)d; (void)m; return 0; }
INT WINAPI WideCharToMultiByte(UINT c, DWORD f, LPCWSTR s, INT n, LPSTR d, INT m, LPCSTR x, LPBOOL u) { (void)c; (void)f; (void)s; (void)n; (void)d; (void)m; (void)x; (void)u; return 0; }
BOOLEAN WINAPI RtlCreateUnicodeStringFromAsciiz(PUNICODE_STRING u, LPCSTR s) { (void)u; (void)s; return FALSE; }
LPWSTR WINAPI PathFindFileNameW(LPCWSTR p) {
    const WCHAR *name = p;
    for (; *p; p++) if (*p == '\\' || *p == '/' || *p == ':') name = p + 1;
    return (LPWSTR)name;
}
LPSTR WINAPI PathFindFileNameA(LPCSTR p) { return (LPSTR)p; }
LPWSTR WINAPI PathFindExtensionW(LPCWSTR p) { return (LPWSTR)p + fd31_wcslen(p); }
LPSTR WINAPI PathFindExtensionA(LPCSTR p) { return (LPSTR)p + strlen(p); }
BOOL WINAPI PathIsDirectoryW(LPCWSTR p) { (void)p; return FALSE; }
BOOL WINAPI PathRemoveFileSpecW(LPWSTR p) { (void)p; return FALSE; }
INT WINAPIV wsprintfW(LPWSTR b, LPCWSTR f, ...) { (void)f; b[0] = 0; return 0; }
const char * __cdecl __wine_dbg_strdup(const char *s) { return s; }
int __cdecl __wine_dbg_output(const char *s) { (void)s; return 0; }
int __cdecl __wine_dbg_header(enum __wine_debug_class c, struct __wine_debug_channel *ch, const char *f) { (void)c; (void)ch; (void)f; return -1; }

/* ---- the tests ---- */
static void expect(const char *const names[], int count, int path_items) {
    CHECK(box.count == count);
    for (int i = 0; i < count && i < box.count; i++) {
        if (!same(box.text[i], names[i])) {
            char got[MAX_PATH]; narrow(got, box.text[i]);
            printf("FD31 item %d: \"%s\", expected \"%s\"\n", i, got, names[i]); failures++;
        }
        CHECK(LOWORD(box.data[i]) == (i < path_items ? i : path_items));
        CHECK(!!HIWORD(box.data[i]) == (i < path_items));
    }
    CHECK(box.sel == path_items - 1);
}
static void draw(int item, int left) {
    memset(&icon_draw, 0, sizeof(icon_draw));
    memset(&text_draw, 0, sizeof(text_draw));
    if (item >= box.count) { printf("FD31 no item %d to draw\n", item); failures++; return; }
    DRAWITEMSTRUCT d = {.CtlType = ODT_LISTBOX, .CtlID = lst2, .itemID = item, .itemAction = ODA_DRAWENTIRE,
                        .hwndItem = LIST, .rcItem = {left, item * 16, left + 160, item * 16 + 16},
                        .itemData = box.data[item]};
    FD31_WMDrawItem(DLG, 0, 0, 0, &d);
}
static void double_click(OPENFILENAMEW *ofn, int item) {
    FD31_DATA data = {.hwnd = DLG, .ofnW = ofn};
    box.sel = item;
    FD31_DirListDblClick(&data);
}

#ifdef FD31_DESTINATION_BROWSE
static int accepted_paths;
static int drive_changes;
static UINT_PTR CALLBACK changed_drive(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    (void)hwnd; (void)lp;
    CHECK(msg == 0xc002 && wp == cmb2 && !strcmp(cwd, "E:\\"));
    drive_changes++;
    return 0;
}
static UINT_PTR CALLBACK accept_path(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    (void)hwnd; (void)wp;
    CHECK(msg == 0xc001 && same(((OPENFILENAMEW *)lp)->lpstrFile, "C:\\New parent\\Half-Life"));
    accepted_paths++;
    return 0;
}
static void destinations(void) {
    WCHAR file[MAX_PATH];
    w(file, "C:\\GIOCHI\\Uncreated\\Half-Life");
    OPENFILENAMEW ofn = {.lStructSize = sizeof(ofn), .lpstrFile = file,
                         .nMaxFile = MAX_PATH, .Flags = OFN_NOVALIDATE};
    strcpy(cwd, "E:\\");
    CHECK(FD31_InitialDir(&ofn, DLG));
    CHECK(!strcmp(cwd, "C:\\GIOCHI") && same(file, "C:\\GIOCHI\\Uncreated\\Half-Life"));
    ofn.lpstrInitialDir = L"C:\\Programmi";
    CHECK(FD31_InitialDir(&ofn, DLG) && !strcmp(cwd, "C:\\Programmi"));
    ofn.lpstrInitialDir = L"Z:\\Unavailable";
    CHECK(!FD31_InitialDir(&ofn, DLG) && !strcmp(cwd, "C:\\Programmi"));
    ofn.lpstrInitialDir = L"\\\\SRV\\GAMES\\Uncreated";
    CHECK(FD31_InitialDir(&ofn, DLG) && !strcmp(cwd, "\\\\SRV\\GAMES"));
    ofn.lpstrInitialDir = L"\\\\SRV\\Absent\\Uncreated";
    CHECK(!FD31_InitialDir(&ofn, DLG) && !strcmp(cwd, "\\\\SRV\\GAMES"));
    strcpy(cwd, "C:\\Programmi");
    ofn.lpstrInitialDir = NULL;
    w(file, "hl.exe");
    CHECK(FD31_InitialDir(&ofn, DLG) && !strcmp(cwd, "C:\\Programmi"));
    /* Missing parents reach FILEOK unmodified; no directory is created. */
    ofn.lpfnHook = accept_path;
    FD31_DATA data = {.hwnd = DLG, .ofnW = &ofn, .hook = TRUE,
                      .fileokstring = 0xc001, .lParam = (LPARAM)&ofn};
    CHECK(FD31_Validate(&data, L"C:\\New parent\\Half-Life", edt1, 0, FALSE));
    CHECK(accepted_paths == 1 && same(file, "C:\\New parent\\Half-Life") &&
          !strcmp(cwd, "C:\\Programmi"));
    CHECK(ofn.nFileOffset == 14 && !is_dir("C:\\New parent"));
    /* The raw API string remains [-x-]; only its owner-draw text changes. */
    DRAWITEMSTRUCT d = {.CtlType = ODT_COMBOBOX, .CtlID = cmb2, .itemID = 0,
                         .hwndItem = DRIVES, .rcItem = {0, 0, 160, 16}};
    const char *labels[] = {"c: [CIUKIOS]", "d: [DATA]", "e: [HALFLIFE]"};
    for (int i = 0; i < 3; i++) {
        drive_text[2] = 'c' + i;
        CHECK(FD31_WMDrawItem(DLG, 0, 0, 0, &d));
        CHECK(same(text_draw.text, labels[i]) && drive_text[0] == '[');
        CHECK(icon_draw.icon == (i == 2 ? hCDRom : hHDisk));
    }
    no_label = TRUE;
    CHECK(FD31_WMDrawItem(DLG, 0, 0, 0, &d) && same(text_draw.text, "e:"));
    no_label = FALSE;
    ofn.lpfnHook = changed_drive;
    data.lbselchstring = 0xc002;
    CHECK(FD31_DiskChange(&data) && drive_changes == 1 && !strcmp(cwd, "E:\\"));
    puts("PASS fd31 destination: initial path on another drive, missing ancestors, explicit precedence, FILEOK raw path, drive labels and icons");
}
#endif

int main(void) {
    OPENFILENAMEW ofn = {.lStructSize = sizeof(ofn)};
    setvbuf(stdout, NULL, _IONBF, 0);
    CHECK(FD31_Init());
    /* C:\GIOCHI\HALF-LIFE: the path open and indented, then the sorted subfolders. */
    CHECK(FD31_ScanDir(&ofn, DLG, L""));
    static const char *const at_game[] = {"C:\\", "GIOCHI", "HALF-LIFE", "Bshift", "cstrike", "valve"};
    expect(at_game, 6, 3);
    CHECK(same(static1, "C:\\GIOCHI\\HALF-LIFE"));
    for (int i = 0; i < box.count; i++) CHECK(box.text[i][0] != '[');
    /* Drawing: open icon at the item's level for the path, closed below it. */
    draw(0, 2);
    CHECK(icon_draw.x == 2 && icon_draw.icon == hFolder2 && text_draw.x == 2 + fldrWidth && same(text_draw.text, "C:\\"));
    draw(2, 2);
    CHECK(icon_draw.x == 2 + 2 * FD31_INDENT && icon_draw.icon == hFolder2);
    CHECK(text_draw.x == 2 + 2 * FD31_INDENT + fldrWidth && same(text_draw.text, "HALF-LIFE"));
    draw(4, 2);
    CHECK(icon_draw.x == 2 + 3 * FD31_INDENT && icon_draw.icon == hFolder && icon_draw.y == 64);
    CHECK(text_draw.x == 2 + 3 * FD31_INDENT + fldrWidth && same(text_draw.text, "cstrike"));
    CHECK(text_draw.clip.left == 2 + 3 * FD31_INDENT + fldrWidth - 2 && text_draw.clip.right == 162);
    CHECK(hFolder != hFolder2);
    /* A path item opens the folder up to it; a subfolder opens below the current one. */
    double_click(&ofn, 1);
    CHECK(!strcmp(cwd, "C:\\GIOCHI"));
    static const char *const at_games[] = {"C:\\", "GIOCHI", "HALF-LIFE"};
    expect(at_games, 3, 2);
    double_click(&ofn, 2);
    CHECK(!strcmp(cwd, "C:\\GIOCHI\\HALF-LIFE"));
    double_click(&ofn, 0);
    CHECK(!strcmp(cwd, "C:\\"));
    static const char *const at_root[] = {"C:\\", "GIOCHI", "Programmi"};
    expect(at_root, 3, 1);
    CHECK(same(static1, "C:\\"));
    double_click(&ofn, 2);
    CHECK(!strcmp(cwd, "C:\\Programmi"));
    static const char *const at_programs[] = {"C:\\", "Programmi"};
    expect(at_programs, 2, 2);
    /* A UNC current directory keeps DlgDirList's list; its "[name]" opens. */
    strcpy(cwd, "\\\\SRV\\GAMES");
    CHECK(FD31_ScanDir(&ofn, DLG, L""));
    CHECK(box.count == 2 && same(box.text[0], "[..]") && same(box.text[1], "[quake]") && !box.data[1]);
    double_click(&ofn, 1);
    CHECK(!strcmp(cwd, "\\\\SRV\\GAMES\\quake"));
#ifdef FD31_DESTINATION_BROWSE
    destinations();
#endif
    if (failures) { printf("FAIL fd31 folder tree: %d\n", failures); return 1; }
    puts("PASS fd31 folder tree: path folders open and indented, sorted subfolders closed one level below, "
         "plain names, icon and text per level, double click opens the named folder");
    return 0;
}
