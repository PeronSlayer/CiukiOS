/* fx-inst-win16 (instwin16b lane): the Windows 3.1 calls of the Microsoft ACME setup engine (ACMSETUP.EXE, MSSETUP.DLL,
 * the product DLL such as TRANS16.DLL) and of the WinZip Self-Extractor 16-bit stub on the production Win16 host, with
 * the results Windows 3.1/95 and Wine 10.0's 16-bit modules give:
 *   - USER window properties (window.c RemoveProp/GetProp/SetProp: a string name and an atom), GetClassLong, HideCaret
 *     and ShowCaret, GetCapture, ExcludeUpdateRgn;
 *   - USER WNetAddConnection/WNetCancelConnection (network.c stubs: WN_NET_ERROR / WN_NOT_SUPPORTED);
 *   - GDI Escape (QUERYESCSUPPORT, the INT16-in group), RectVisible (also its old ordinal), GetNearestColor,
 *     CreateDiscardableBitmap, GetRasterizerCaps (TT_AVAILABLE | TT_ENABLED);
 *   - lstrcpy/lstrcat/lstrcpyn with a NULL source or destination answer 0 (kernel.c lstrcpy16 over lstrcpyA);
 *   - the Windows 9x long-file-name interface of DOS3Call as WinZip SE 2.x uses it on its own image: 7160h (truename)
 *     and 716Ch (extended open) reach the file system, every other 71xx subfunction answers CF=1 AX=7100h.
 * Exit code 77 when every check passes, else the number of the first failing check. SPDX-License-Identifier: MIT */
#include <windows.h>
#include <string.h>
#include <dos.h>

static int step;
#define CHECK(c) do { step++; if (!(c)) return step; } while (0)

LRESULT CALLBACK __export AcmeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    return DefWindowProc(hwnd, msg, wp, lp);
}

/* INT 21h through DOS3Call's register convention (the Watcom int86x call reaches the same dispatcher). */
static unsigned dos_lfn(unsigned ax, unsigned cx, char far *ds_si, char far *es_di, unsigned *carry)
{
    union REGS r;
    struct SREGS s;
    r.x.ax = ax; r.x.cx = cx; r.x.bx = 0; r.x.dx = 0x0001;
    r.x.si = FP_OFF(ds_si); r.x.di = FP_OFF(es_di);
    s.ds = FP_SEG(ds_si); s.es = FP_SEG(es_di);
    int86x(0x21, &r, &r, &s);
    *carry = r.x.cflag;
    return r.x.ax;
}

static int user_checks(HWND hwnd)
{
    ATOM atom;
    HANDLE got;
    DWORD value;
    HDC dc;
    CHECK(SetProp(hwnd, "AcmeProp", (HANDLE)0x1234));
    CHECK(GetProp(hwnd, "AcmeProp") == (HANDLE)0x1234);
    atom = GlobalAddAtom("AcmeAtomProp");
    CHECK(atom != 0);
    CHECK(SetProp(hwnd, (LPCSTR)MAKELP(0, atom), (HANDLE)0x4321));
    CHECK(GetProp(hwnd, (LPCSTR)MAKELP(0, atom)) == (HANDLE)0x4321);
    got = RemoveProp(hwnd, "AcmeProp");
    CHECK(got == (HANDLE)0x1234);
    CHECK(GetProp(hwnd, "AcmeProp") == 0);
    CHECK(RemoveProp(hwnd, (LPCSTR)MAKELP(0, atom)) == (HANDLE)0x4321);
    GlobalDeleteAtom(atom);
    value = GetClassLong(hwnd, -26);                                 /* GCW_STYLE */
    (void)value;                                                    /* readable without a fault */
    CHECK(GetClassLong(hwnd, -18) == 0);                             /* GCW_CBWNDEXTRA */
    HideCaret(hwnd);
    ShowCaret(hwnd);
    HideCaret(0);
    ShowCaret(0);
    CHECK(GetCapture() == 0);
    SetCapture(hwnd);
    CHECK(GetCapture() == hwnd);
    ReleaseCapture();
    CHECK(GetCapture() == 0);
    dc = GetDC(hwnd);
    CHECK(dc != 0);
    CHECK(ExcludeUpdateRgn(dc, hwnd) >= 0);
    ReleaseDC(hwnd, dc);
    CHECK(WNetAddConnection("\\\\server\\share", NULL, "X:") == 2);       /* WN_NET_ERROR */
    CHECK(WNetCancelConnection("X:", FALSE) == 1);                         /* WN_NOT_SUPPORTED */
    return 0;
}

static int gdi_checks(HWND hwnd)
{
    HDC dc = GetDC(hwnd);
    HBITMAP bitmap;
    RECT rect;
    int support = 8;                       /* QUERYESCSUPPORT's argument: the escape asked about (NEXTBAND = 3) */
    int result;
    RASTERIZER_STATUS status;
    COLORREF near_color;
    CHECK(dc != 0);
    near_color = GetNearestColor(dc, RGB(255, 255, 255));
    CHECK((near_color & 0xffffffL) == 0xffffffL);
    bitmap = CreateDiscardableBitmap(dc, 16, 16);
    CHECK(bitmap != 0);
    CHECK(DeleteObject(bitmap));
    rect.left = 0; rect.top = 0; rect.right = 4; rect.bottom = 4;
    CHECK(RectVisible(dc, &rect));
    support = 3;
    result = Escape(dc, QUERYESCSUPPORT, sizeof support, (LPCSTR)&support, NULL);
    CHECK(result == 0 || result == 1);     /* answered, never a fault (the display driver does not take NEXTBAND) */
    CHECK(GetRasterizerCaps(&status, sizeof status));
    CHECK(status.nSize == sizeof status);
    CHECK((status.wFlags & (TT_AVAILABLE | TT_ENABLED)) == (TT_AVAILABLE | TT_ENABLED));
    ReleaseDC(hwnd, dc);
    return 0;
}

static int string_checks(void)
{
    char buffer[16];
    buffer[0] = 'x'; buffer[1] = 0;
    CHECK(lstrcpy(buffer, (LPCSTR)0L) == 0);
    CHECK(buffer[0] == 'x');
    CHECK(lstrcat(buffer, (LPCSTR)0L) == 0);
    CHECK(lstrcpy(buffer, "ok") != 0);
    CHECK(lstrcmp(buffer, "ok") == 0);
    CHECK(lstrcpyn(buffer, (LPCSTR)0L, 8) == 0);
    return 0;
}

static int lfn_checks(void)
{
    unsigned carry, ax;
    char truename[128];
    char far *name = "C:\\CIUKI\\ACME16.EXE";
    static char dummy[8];
    /* 7160h CL=0: canonical name of a file that exists (the fixture copies the test image there). */
    ax = dos_lfn(0x7160, 0, name, (char far *)truename, &carry);
    CHECK(carry == 0);
    CHECK(truename[0] == 'C' && truename[1] == ':');
    (void)ax;
    /* 716Ch: open the file for reading (BX=0 read, DX=1 open if exists), the handle comes back in AX. */
    {
        union REGS r;
        struct SREGS s;
        r.x.ax = 0x716c; r.x.bx = 0; r.x.cx = 0; r.x.dx = 0x0001;
        r.x.si = FP_OFF(name); s.ds = FP_SEG(name);
        int86x(0x21, &r, &r, &s);
        CHECK(r.x.cflag == 0);
        _dos_close(r.x.ax);
    }
    /* 71A0h (volume information) and 714Eh (find first) are not forwarded: CF=1 AX=7100h, as Windows 95 answers for a
     * missing LFN function. */
    ax = dos_lfn(0x71a0, 0, name, (char far *)dummy, &carry);
    CHECK(carry == 1 && ax == 0x7100);
    ax = dos_lfn(0x714e, 0, name, (char far *)dummy, &carry);
    CHECK(carry == 1 && ax == 0x7100);
    return 0;
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS wc;
    HWND hwnd;
    int failed;
    (void)prev; (void)show; (void)cmd;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = AcmeProc;
    wc.hInstance = inst;
    wc.hbrBackground = GetStockObject(WHITE_BRUSH);
    wc.lpszClassName = "Acme16Class";
    if (!RegisterClass(&wc)) return 100;
    hwnd = CreateWindow("Acme16Class", "acme16", WS_OVERLAPPEDWINDOW, 0, 0, 240, 120, 0, 0, inst, 0);
    if (!hwnd) return 101;
    step = 0; if ((failed = user_checks(hwnd)) != 0) return 10 + failed;
    step = 0; if ((failed = gdi_checks(hwnd)) != 0) return 40 + failed;
    step = 0; if ((failed = string_checks()) != 0) return 60 + failed;
    step = 0; if ((failed = lfn_checks()) != 0) return 70 + failed;
    DestroyWindow(hwnd);
    return 77;
}
