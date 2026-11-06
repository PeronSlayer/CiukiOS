/* f5-19b wave 2 fixture, Write/GDI class: TrueType-style font creation and
 * selection, text metrics and extents, a memory DC with a compatible bitmap
 * drawn and stretched to the window with StretchBlt, a pattern brush from a
 * monochrome bitmap, and the printing path (PrintDlg, StartDoc/StartPage/
 * EndPage/EndDoc, AbortProc). Authored for CiukiOS.
 * SPDX-License-Identifier: MIT */
#include <windows.h>
#include <commdlg.h>
#include <string.h>

static const char line1[] = "CiukiOS Write16";
static const char line2[] = "Classic computing, one woof at a time.";
static HBITMAP picture;
static BOOL aborted;

static HFONT font(int height, int weight, BOOL italic, const char *face)
{
    LOGFONT f;
    memset(&f, 0, sizeof f);
    f.lfHeight = height; f.lfWeight = weight; f.lfItalic = (BYTE)italic;
    f.lfCharSet = ANSI_CHARSET; f.lfQuality = DEFAULT_QUALITY; f.lfPitchAndFamily = VARIABLE_PITCH | FF_ROMAN;
    lstrcpy(f.lfFaceName, face);
    return CreateFontIndirect(&f);
}
static void make_picture(HDC screen)
{
    HDC mem = CreateCompatibleDC(screen);
    HBRUSH red = CreateSolidBrush(RGB(192, 0, 0)), old;
    HBITMAP prev;
    RECT r = { 0, 0, 32, 32 };
    picture = CreateCompatibleBitmap(screen, 32, 32);
    prev = SelectObject(mem, picture);
    FillRect(mem, &r, GetStockObject(WHITE_BRUSH));
    old = SelectObject(mem, red);
    Ellipse(mem, 4, 4, 28, 28);
    SelectObject(mem, old);
    MoveTo(mem, 0, 0); LineTo(mem, 31, 31);
    SelectObject(mem, prev);
    DeleteObject(red);
    DeleteDC(mem);
}
static void render(HDC dc, int width)
{
    HFONT title = font(-24, FW_BOLD, FALSE, "Times New Roman"), body = font(-14, FW_NORMAL, TRUE, "Arial"), old;
    TEXTMETRIC tm;
    DWORD extent;
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP prev = SelectObject(mem, picture);
    static const WORD bits[8] = { 0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55 };
    HBITMAP hatch = CreateBitmap(8, 8, 1, 1, bits);
    HBRUSH pattern = CreatePatternBrush(hatch), oldb;
    old = SelectObject(dc, title);
    GetTextMetrics(dc, &tm);
    SetTextColor(dc, RGB(0, 0, 128));
    TextOut(dc, 10, 10, line1, sizeof line1 - 1);
    SelectObject(dc, body);
    extent = GetTextExtent(dc, line2, sizeof line2 - 1);
    TextOut(dc, 10, 20 + tm.tmHeight, line2, sizeof line2 - 1);
    SelectObject(dc, old);
    StretchBlt(dc, 10, 60 + tm.tmHeight, 96, 96, mem, 0, 0, 32, 32, SRCCOPY);
    BitBlt(dc, 120, 60 + tm.tmHeight, 32, 32, mem, 0, 0, SRCCOPY);
    oldb = SelectObject(dc, pattern);
    Rectangle(dc, 170, 60 + tm.tmHeight, 170 + LOWORD(extent) / 4, 120 + tm.tmHeight);
    SelectObject(dc, oldb);
    if (width > 0) { MoveTo(dc, 0, 5); LineTo(dc, width, 5); }
    DeleteObject(pattern); DeleteObject(hatch);
    SelectObject(mem, prev); DeleteDC(mem);
    DeleteObject(title); DeleteObject(body);
}
BOOL CALLBACK _export AbortProc(HDC dc, int code) { (void)dc; (void)code; return !aborted; }
static int print(HWND owner)
{
    PRINTDLG p;
    DOCINFO doc;
    int ok = 0;
    memset(&p, 0, sizeof p);
    p.lStructSize = sizeof p;
    p.hwndOwner = owner;
    p.Flags = PD_RETURNDC | PD_NOPAGENUMS | PD_NOSELECTION;
    if (!PrintDlg(&p) || !p.hDC) return -1;
    SetAbortProc(p.hDC, (ABORTPROC)MakeProcInstance((FARPROC)AbortProc, GetWindowWord(owner, GWW_HINSTANCE)));
    memset(&doc, 0, sizeof doc);
    doc.cbSize = sizeof doc;
    doc.lpszDocName = "Write16";
    if (StartDoc(p.hDC, &doc) > 0 && StartPage(p.hDC) > 0) {
        render(p.hDC, GetDeviceCaps(p.hDC, HORZRES));
        ok = EndPage(p.hDC) > 0 && EndDoc(p.hDC) > 0;
    }
    DeleteDC(p.hDC);
    if (p.hDevMode) GlobalFree(p.hDevMode);
    if (p.hDevNames) GlobalFree(p.hDevNames);
    return ok;
}

LRESULT CALLBACK _export MainProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps;
    RECT r;
    switch (m) {
    case WM_CREATE: { HDC dc = GetDC(w); make_picture(dc); ReleaseDC(w, dc); return 0; }
    case WM_PAINT:
        BeginPaint(w, &ps);
        GetClientRect(w, &r);
        render(ps.hdc, r.right);
        EndPaint(w, &ps);
        return 0;
    case WM_CHAR:
        if (wp == 'p' || wp == 'P') print(w);
        return 0;
    case WM_DESTROY:
        DeleteObject(picture);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(w, m, wp, lp);
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS c;
    MSG msg;
    HWND w;
    if (!prev) {
        memset(&c, 0, sizeof c);
        c.style = CS_HREDRAW | CS_VREDRAW;
        c.lpfnWndProc = MainProc;
        c.hInstance = inst;
        c.hCursor = LoadCursor(NULL, IDC_ARROW);
        c.hbrBackground = GetStockObject(WHITE_BRUSH);
        c.lpszClassName = "Write16";
        if (!RegisterClass(&c)) return 1;
    }
    w = CreateWindow("Write16", "Write16", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 360, 260,
                     NULL, NULL, inst, NULL);
    if (!w) return 2;
    ShowWindow(w, show);
    UpdateWindow(w);
    if (cmd && lstrcmpi(cmd, "/p") == 0) PostMessage(w, WM_CHAR, 'p', 0);
    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return (int)msg.wParam;
}
