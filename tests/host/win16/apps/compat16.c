/* fx-is5win16: the KERNEL/USER/GDI calls of a Windows 3.1 setup stub (the
 * InstallShield 5 16-bit SETUP.EXE, _SETUP.DLL and _ISDEL.EXE import them)
 * on the production Win16 host, with the results Windows 3.1 gives
 * (Windows 3.1 SDK; Wine 10.0 krnl386.exe16/user.exe16/gdi.exe16). Exit
 * code 88 when every check passes, else the number of the first failing
 * check. Command lines "dos3call", "fatal" and "fatalexit" end the task
 * through KERNEL.102 (AH=4Ch, code 42), KERNEL.137 (255) and KERNEL.1 (33).
 * SPDX-License-Identifier: MIT */
#include <windows.h>
#include <string.h>
#include <dos.h>

static UINT seen;
static int step;
#define CHECK(c) do { step++; if (!(c)) return step; } while (0)

LRESULT CALLBACK __export CompatProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_USER + 5) { seen = msg; return 0; }
    return DefWindowProc(hwnd, msg, wp, lp);
}

extern void FAR PASCAL DOS3Call(void);   /* KERNEL.102, register interface */
static void dos3exit(void);
#pragma aux dos3exit = "mov ax,4c2ah" "call far ptr DOS3Call" modify [ax bx cx dx];

static int ends_with(LPCSTR text, LPCSTR tail)
{
    int n = lstrlen(text), m = lstrlen(tail);
    return n >= m && !lstrcmpi(text + n - m, tail);
}

static int text_checks(void)
{
    char text[16], *p;
    lstrcpy(text, "caf\xe9 a");
    CHECK(AnsiUpper(text) == text && !lstrcmp(text, "CAF\xc9 A"));
    CHECK(LOBYTE(LOWORD((DWORD)AnsiUpper((LPSTR)(DWORD)(BYTE)'q'))) == 'Q');
    lstrcpy(text, "ABC");
    CHECK(AnsiLower(text) == text && !lstrcmp(text, "abc"));
    lstrcpy(text, "ab c");
    CHECK(AnsiUpperBuff(text, 2) == 2 && !lstrcmp(text, "AB c"));
    CHECK(AnsiLowerBuff(text, 1) == 1 && !lstrcmp(text, "aB c"));
    p = text;
    CHECK(AnsiNext(p) == p + 1 && AnsiNext(p + 4) == p + 4);
    CHECK(AnsiPrev(p, p + 2) == p + 1 && AnsiPrev(p, p) == p);
    CHECK(IsCharAlpha('a') && !IsCharAlpha('1') && IsCharAlphaNumeric('7') && IsCharUpper('A') && IsCharLower('a'));
    return 0;
}

static int rect_checks(void)
{
    RECT a = {0, 0, 10, 10}, b = {5, 0, 15, 10}, c = {0, 0, 10, 10}, d;
    CHECK(EqualRect(&a, &c) && !EqualRect(&a, &b));
    CHECK(SubtractRect(&d, &a, &b) && d.left == 0 && d.top == 0 && d.right == 5 && d.bottom == 10);
    b.left = -5;
    CHECK(!SubtractRect(&d, &a, &b) && IsRectEmpty(&d));
    return 0;
}

static int window_checks(HINSTANCE inst, HWND hwnd)
{
    HDC dc = GetDC(hwnd);
    RECT r = {0, 0, 200, 50};
    int dx[4] = {8, 8, 8, 8};
    HPALETTE old;
    PALETTEENTRY entry;
    WINDOWPLACEMENT wp;
    MSG m;
    HWND other, gone;
    UINT id = RegisterWindowMessage("CiukiIS5Probe");
    CHECK(id >= 0xc000 && RegisterWindowMessage("CiukiIS5Probe") == id);
    CHECK(DrawText(dc, "woof", -1, &r, DT_CALCRECT | DT_SINGLELINE) > 0 && r.bottom > r.top && r.right > r.left);
    CHECK(ExtTextOut(dc, 2, 2, ETO_CLIPPED, &r, "woof", 4, dx));
    old = SelectPalette(dc, GetStockObject(DEFAULT_PALETTE), FALSE);
    CHECK(old != 0);
    RealizePalette(dc);
    CHECK(GetSystemPaletteEntries(dc, 0, 1, &entry) <= 1);
    CHECK(UnrealizeObject(GetStockObject(WHITE_BRUSH)));
    ReleaseDC(hwnd, dc);
    wp.length = sizeof(wp);
    CHECK(GetWindowPlacement(hwnd, &wp) && wp.length == 22 && SetWindowPlacement(hwnd, &wp));
    m.hwnd = hwnd; m.message = WM_USER + 5; m.wParam = 0; m.lParam = 0; m.time = 0; m.pt.x = m.pt.y = 0;
    seen = 0;
    CHECK(IsDialogMessage(hwnd, &m) && seen == WM_USER + 5);
    other = CreateWindow("CompatClass", "other", WS_OVERLAPPED, 0, 0, 10, 10, 0, 0, inst, 0);
    m.hwnd = other; seen = 0;
    CHECK(other && !IsDialogMessage(hwnd, &m) && !seen);
    gone = CreateWindow("CompatClass", "gone", WS_OVERLAPPED, 0, 0, 10, 10, 0, 0, inst, 0);
    CHECK(gone && DestroyWindow(gone));
    CHECK(!IsWindow(gone) && IsWindow(hwnd));
    DestroyWindow(other);
    /* A resource the module does not have is the API's failure value. */
    {
        char buffer[16];
        CHECK(LoadString(inst, 999, buffer, sizeof buffer) == 0);
        CHECK(LoadIcon(inst, "NOICON") == 0 && LoadMenu(inst, "NOMENU") == 0);
    }
    return 0;
}

static int kernel_checks(void)
{
    static char data_marker;
    UINT ds = FP_SEG((void __far *)&data_marker);
    LPSTR env;
    UINT n;
    CHECK(LockSegment((UINT)-1) == ds);
    UnlockSegment((UINT)-1);
    SetErrorMode(1);
    CHECK(SetErrorMode(0) == 1);
    env = GetDOSEnvironment();
    CHECK(env != 0);
    for (n = 0; env[n] || env[n + 1]; n++) {}
    CHECK(*(WORD FAR *)(env + n + 2) == 1 && ends_with(env + n + 4, "COMPAT16.EXE"));
    CHECK(GetFreeSpace(0) > 0);
    return 0;
}

static int huge_checks(void)
{
    HGLOBAL a = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 70000L), b = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 70000L);
    BYTE __huge *p = (BYTE __huge *)GlobalLock(a), __huge *q = (BYTE __huge *)GlobalLock(b);
    BYTE pattern[16];
    HFILE f;
    long at;
    int i;
    CHECK(p && q);
    for (i = 0; i < 16; i++) pattern[i] = (BYTE)(i * 17 + 1);
    for (at = 0; at + 16 <= 70000L; at += 16) hmemcpy(p + at, pattern, 16);
    hmemcpy(q, p + 65530L, 12);                      /* source crosses the 64 KiB tile */
    CHECK(q[0] == pattern[65530L % 16] && q[11] == pattern[65541L % 16]);
    f = _lcreat("C:\\HUGE.BIN", 0);
    CHECK(f != HFILE_ERROR && _hwrite(f, (LPCSTR)p, 70000L) == 70000L);
    CHECK(_llseek(f, 0, 0) == 0 && _hread(f, (LPVOID)q, 70000L) == 70000L);
    _lclose(f);
    CHECK(q[0] == p[0] && q[65535L] == p[65535L] && q[65536L] == p[65536L] && q[69999L] == p[69999L]);
    GlobalUnlock(a); GlobalUnlock(b); GlobalFree(a); GlobalFree(b);
    return 0;
}

static int openfile_checks(void)
{
    OFSTRUCT of;
    HFILE f;
    /* OF_EXIST returns the (closed) handle and the qualified name. */
    CHECK(OpenFile("C:\\CIUKI.TXT", &of, OF_EXIST) > 0 && !lstrcmpi(of.szPathName, "C:\\CIUKI.TXT"));
    CHECK(OpenFile("C:\\NOFILE.TXT", &of, OF_EXIST) == HFILE_ERROR && of.nErrCode == 2);
    /* Windows 3.1 order: current directory, Windows, System, task directory, PATH. */
    f = _lcreat("C:\\WINDOWS\\SYSTEM\\SRCHTEST.TXT", 0); _lclose(f);
    CHECK(OpenFile("SRCHTEST.TXT", &of, OF_EXIST) > 0 && !lstrcmpi(of.szPathName, "C:\\WINDOWS\\SYSTEM\\SRCHTEST.TXT"));
    f = _lcreat("C:\\WINDOWS\\SRCHTEST.TXT", 0); _lclose(f);
    CHECK(OpenFile("SRCHTEST.TXT", &of, OF_EXIST) > 0 && !lstrcmpi(of.szPathName, "C:\\WINDOWS\\SRCHTEST.TXT"));
    f = _lcreat("C:\\SRCHTEST.TXT", 0); _lclose(f);
    CHECK(OpenFile("SRCHTEST.TXT", &of, OF_EXIST) > 0 && !lstrcmpi(of.szPathName, "C:\\SRCHTEST.TXT"));
    CHECK(OpenFile("C:\\SRCHTEST.TXT", &of, OF_DELETE) == 1 && OpenFile("C:\\SRCHTEST.TXT", &of, OF_EXIST) == HFILE_ERROR);
    return 0;
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS wc;
    HWND hwnd;
    int failed;
    (void)prev; (void)show;
    if (!lstrcmp(cmd, "dos3call")) { dos3exit(); return 1; }
    if (!lstrcmp(cmd, "fatal")) { FatalAppExit(0, "woof"); return 2; }
    if (!lstrcmp(cmd, "fatalexit")) { FatalExit(33); return 3; }
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = CompatProc;
    wc.hInstance = inst;
    wc.hbrBackground = GetStockObject(WHITE_BRUSH);
    wc.lpszClassName = "CompatClass";
    if (!RegisterClass(&wc)) return 100;
    hwnd = CreateWindow("CompatClass", "compat16", WS_OVERLAPPEDWINDOW, 0, 0, 240, 120, 0, 0, inst, 0);
    if (!hwnd) return 101;
    if ((failed = text_checks()) != 0 || (failed = rect_checks()) != 0 || (failed = window_checks(inst, hwnd)) != 0 ||
        (failed = kernel_checks()) != 0 || (failed = huge_checks()) != 0 || (failed = openfile_checks()) != 0) {
        DestroyWindow(hwnd);
        return failed;
    }
    DestroyWindow(hwnd);
    return 88;
}
