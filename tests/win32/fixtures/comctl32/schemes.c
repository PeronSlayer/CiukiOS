/* fx-syscolor round 2: the reused Wine 10.0 COMDLG32 and COMCTL32 under the
 * active CiukiOS appearance scheme. The program opens the Explorer-style
 * Open box (GetOpenFileNameA on C:\TEST\DOCS), then a dialog with a tab
 * control, a report-view list view with a selected item, a tree view with an
 * expanded, selected branch, a progress bar and a track bar. It does not
 * answer either box itself: the H1 stand-in desktop dumps every open window
 * and presses Alt+F4 when the box has been idle ("defaults=" and
 * "gdiframes=1"), and the scheme comes from its "appearance=" record, so the
 * frames show what the DLLs draw from USER's GetSysColor/GetSysColorBrush.
 * Standard output: SCHEMES open=<0|1> controls=<result> colours=<29 COLORREFs>.
 * Test-only; never part of an image.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stddef.h>
#include <stdint.h>
#define WINAPI __attribute__((stdcall))
typedef uint16_t WCHAR;
typedef uint32_t DWORD, UINT;
typedef int32_t BOOL, LONG;
typedef uint16_t WORD;
typedef void *HANDLE, *HWND;
typedef uintptr_t WPARAM, UINT_PTR;
typedef intptr_t LPARAM, LRESULT, INT_PTR;
typedef INT_PTR(WINAPI *DLGPROC)(HWND, UINT, WPARAM, LPARAM);

typedef struct {
    DWORD lStructSize;
    HWND hwndOwner;
    HANDLE hInstance;
    const char *lpstrFilter;
    char *lpstrCustomFilter;
    DWORD nMaxCustFilter, nFilterIndex;
    char *lpstrFile;
    DWORD nMaxFile;
    char *lpstrFileTitle;
    DWORD nMaxFileTitle;
    const char *lpstrInitialDir, *lpstrTitle;
    DWORD Flags;
    WORD nFileOffset, nFileExtension;
    const char *lpstrDefExt;
    LPARAM lCustData;
    void *lpfnHook;
    const char *lpTemplateName;
} OPENFILENAMEA; /* OPENFILENAME_SIZE_VERSION_400 */
_Static_assert(sizeof(OPENFILENAMEA) == 76, "Windows 98 OPENFILENAME size");
/* Windows 98 (comctl32 4.72) records. */
typedef struct { UINT mask; int fmt, cx; char *pszText; int cchTextMax, iSubItem; } LVCOLUMNA;
typedef struct { UINT mask; int iItem, iSubItem; UINT state, stateMask; char *pszText; int cchTextMax, iImage; LPARAM lParam; int iIndent; } LVITEMA;
typedef struct { UINT mask; void *hItem; UINT state, stateMask; char *pszText; int cchTextMax, iImage, iSelectedImage, cChildren; LPARAM lParam; } TVITEMA;
typedef struct { void *hParent, *hInsertAfter; TVITEMA item; } TVINSERTSTRUCTA;
typedef struct { UINT mask; DWORD dwState, dwStateMask; char *pszText; int cchTextMax, iImage; LPARAM lParam; } TCITEMA;

/* KERNEL32 */
HANDLE WINAPI GetStdHandle(DWORD);
BOOL WINAPI WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
void WINAPI ExitProcess(UINT);
BOOL WINAPI SetCurrentDirectoryA(const char *);
HANDLE WINAPI GetModuleHandleA(const char *);
/* USER32 */
LRESULT WINAPI SendMessageA(HWND, UINT, WPARAM, LPARAM);
HWND WINAPI GetDlgItem(HWND, int);
INT_PTR WINAPI DialogBoxIndirectParamA(HANDLE, const void *, HWND, DLGPROC, LPARAM);
BOOL WINAPI EndDialog(HWND, INT_PTR);
DWORD WINAPI GetSysColor(int);
DWORD WINAPI GetLastError(void);
/* COMCTL32, COMDLG32 */
void WINAPI InitCommonControls(void);
BOOL WINAPI GetOpenFileNameA(OPENFILENAMEA *);

static HANDLE out;
static char line[512];
static unsigned used;
static void put(const char *s) { while (*s && used < sizeof(line) - 1) line[used++] = *s++; }
static void put_x(DWORD v) {
    for (int shift = 20; shift >= 0; shift -= 4) { char c[2] = {"0123456789abcdef"[(v >> shift) & 15], 0}; put(c); }
}
static void put_n(int v) {
    char t[12]; int n = 0; unsigned u = v < 0 ? (unsigned)-v : (unsigned)v;
    if (v < 0) put("-");
    do t[n++] = (char)('0' + u % 10); while ((u /= 10) && n < 11);
    while (n) { char c[2] = {t[--n], 0}; put(c); }
}
static void flush(void) { DWORD n = 0; line[used++] = '\n'; WriteFile(out, line, used, &n, 0); used = 0; }

#define WM_INITDIALOG 0x110u
#define WM_COMMAND 0x111u
#define WM_CLOSE 0x10u
#define LVM_INSERTITEMA 0x1007u
#define LVM_SETITEMSTATE 0x102bu
#define LVM_INSERTCOLUMNA 0x101bu
#define LVM_SETITEMTEXTA 0x102eu
#define TVM_INSERTITEMA 0x1100u
#define TVM_EXPAND 0x1102u
#define TVM_SELECTITEM 0x110bu
#define TCM_INSERTITEMA 0x1307u
#define PBM_SETPOS 0x402u
#define TBM_SETPOS 0x405u
#define TBM_SETRANGE 0x406u
#define TVI_ROOT ((void *)(intptr_t)-0x10000)
#define TVI_LAST ((void *)(intptr_t)-0xfffe)

static INT_PTR WINAPI controls_proc(HWND dialog, UINT msg, WPARAM wp, LPARAM lp) {
    (void)lp;
    if (msg == WM_INITDIALOG) {
        HWND tab = GetDlgItem(dialog, 100), list = GetDlgItem(dialog, 101), tree = GetDlgItem(dialog, 102);
        static char *tabs[] = {"General", "Colors", "Advanced"};
        for (int i = 0; i < 3; i++) {
            TCITEMA t = {1, 0, 0, tabs[i], 0, -1, 0};
            SendMessageA(tab, TCM_INSERTITEMA, (WPARAM)i, (LPARAM)&t);
        }
        static char *columns[] = {"Name", "Size", "Type"};
        static const int widths[] = {90, 50, 70};
        for (int i = 0; i < 3; i++) {
            LVCOLUMNA c = {1 | 2 | 4 | 8, 0, widths[i], columns[i], 0, i};
            SendMessageA(list, LVM_INSERTCOLUMNA, (WPARAM)i, (LPARAM)&c);
        }
        static char *rows[][3] = {{"letter.txt", "1 KB", "Text"}, {"notes.txt", "1 KB", "Text"},
                                  {"ciuki.bmp", "12 KB", "Bitmap"}, {"setup.exe", "84 KB", "Application"}};
        for (int r = 0; r < 4; r++) {
            LVITEMA item = {1, r, 0, 0, 0, rows[r][0], 0, 0, 0, 0};
            SendMessageA(list, LVM_INSERTITEMA, 0, (LPARAM)&item);
            for (int k = 1; k < 3; k++) {
                LVITEMA sub = {1, r, k, 0, 0, rows[r][k], 0, 0, 0, 0};
                SendMessageA(list, LVM_SETITEMTEXTA, (WPARAM)r, (LPARAM)&sub);
            }
        }
        LVITEMA selected = {8, 1, 0, 3, 3, 0, 0, 0, 0, 0};   /* LVIS_SELECTED | LVIS_FOCUSED */
        SendMessageA(list, LVM_SETITEMSTATE, 1, (LPARAM)&selected);
        TVINSERTSTRUCTA root = {TVI_ROOT, TVI_LAST, {1, 0, 0, 0, "My Computer", 0, 0, 0, 0, 0}};
        void *computer = (void *)SendMessageA(tree, TVM_INSERTITEMA, 0, (LPARAM)&root);
        static char *drives[] = {"C:", "D:", "Control Panel"};
        void *first = 0;
        for (int i = 0; i < 3; i++) {
            TVINSERTSTRUCTA child = {computer, TVI_LAST, {1, 0, 0, 0, drives[i], 0, 0, 0, 0, 0}};
            void *h = (void *)SendMessageA(tree, TVM_INSERTITEMA, 0, (LPARAM)&child);
            if (!first) first = h;
        }
        SendMessageA(tree, TVM_EXPAND, 2, (LPARAM)computer);
        SendMessageA(tree, TVM_SELECTITEM, 9, (LPARAM)first);
        SendMessageA(GetDlgItem(dialog, 103), PBM_SETPOS, 60, 0);
        SendMessageA(GetDlgItem(dialog, 104), TBM_SETRANGE, 1, 10u << 16);
        SendMessageA(GetDlgItem(dialog, 104), TBM_SETPOS, 1, 4);
        return 1;
    }
    if (msg == WM_COMMAND && (wp & 0xffff) <= 2) { EndDialog(dialog, (INT_PTR)(wp & 0xffff)); return 1; }
    if (msg == WM_CLOSE) { EndDialog(dialog, 2); return 1; }
    return 0;
}

/* An in-memory DLGTEMPLATE (Win32 SDK): items DWORD-aligned, UTF-16 strings. */
static WORD templ[1024] __attribute__((aligned(4)));
static unsigned at;
static void word(WORD w) { templ[at++] = w; }
static void dword(DWORD d) { word((WORD)d); word((WORD)(d >> 16)); }
static void text(const char *s) { do word((WORD)(uint8_t)*s); while (*s++); }
static void align(void) { if (at & 1) word(0); }
static void item(DWORD style, short x, short y, short cx, short cy, WORD id, const char *cls, const char *title) {
    align();
    dword(style | 0x50000000u); dword(0);   /* WS_CHILD | WS_VISIBLE */
    word((WORD)x); word((WORD)y); word((WORD)cx); word((WORD)cy); word(id);
    text(cls); text(title); word(0);
}

void WINAPI entry(void) {
    out = GetStdHandle((DWORD)-11);
    SetCurrentDirectoryA("C:\\TEST");
    InitCommonControls();
    static char file[260];
    OPENFILENAMEA ofn = {sizeof(ofn), 0, 0, "Text documents (*.txt)\0*.txt\0All files (*.*)\0*.*\0", 0, 0, 1,
                         file, sizeof(file), 0, 0, "C:\\TEST\\DOCS", "Open", 0x80000u | 0x4u, 0, 0, 0, 0, 0, 0};
    BOOL opened = GetOpenFileNameA(&ofn);
    /* DS_SETFONT | DS_MODALFRAME | WS_POPUP | WS_CAPTION | WS_SYSMENU */
    dword(0x40u | 0x80u | 0x80000000u | 0xc00000u | 0x80000u); dword(0);
    word(8); word(10); word(10); word(260); word(170);
    word(0); word(0); text("Common controls"); word(8); text("MS Sans Serif");
    item(0, 6, 6, 248, 14, 100, "SysTabControl32", "");
    item(0x1u | 0x8u | 0x800000u, 6, 24, 140, 70, 101, "SysListView32", "");   /* LVS_REPORT | LVS_SHOWSELALWAYS | WS_BORDER */
    item(0x1u | 0x2u | 0x4u | 0x20u | 0x800000u, 152, 24, 102, 70, 102, "SysTreeView32", "");   /* lines, buttons, sel. always */
    item(0x800000u, 6, 100, 140, 10, 103, "msctls_progress32", "");
    item(0x1u, 152, 98, 102, 18, 104, "msctls_trackbar32", "");   /* TBS_AUTOTICKS */
    item(0x1u | 0x10000u, 150, 146, 50, 14, 1, "Button", "OK");    /* BS_DEFPUSHBUTTON | WS_TABSTOP */
    item(0x10000u, 204, 146, 50, 14, 2, "Button", "Cancel");
    item(0x3u | 0x10000u, 6, 124, 120, 10, 105, "Button", "Show hidden files");   /* BS_AUTOCHECKBOX */
    INT_PTR controls = DialogBoxIndirectParamA(GetModuleHandleA(0), templ, 0, controls_proc, 0);
    DWORD dialog_error = GetLastError();
    if (controls == -1) {
        put("SCHEMES failure api=DialogBoxIndirectParamA last_error=");put_x(dialog_error);flush();
    }
    put("SCHEMES open="); put_n(opened); put(" controls="); put_n((int)controls); put(" colours=");
    for (int i = 0; i < 29; i++) { put_x(GetSysColor(i)); put(i < 28 ? "," : ""); }
    flush();
    ExitProcess(0);
}
