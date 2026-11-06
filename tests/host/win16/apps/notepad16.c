/* f5-19b wave 2 fixture, Notepad class: a main window with a menu and
 * accelerators (notepad16.rc), a multiline EDIT child filling the client
 * area, File Open/Save through COMMDLG with _lopen/_lread/_lwrite, and a
 * status line painted with GDI text in WM_PAINT. Authored for CiukiOS;
 * compiled by tests/host/win16/test_rt16.py with Open Watcom 1.9.
 * SPDX-License-Identifier: MIT */
#include <windows.h>
#include <commdlg.h>
#include <string.h>
#include "notepad16.h"

static HWND edit;
static char path[260] = "CIUKI.TXT";
static char status[80] = "Ready";

static BOOL file_dialog(HWND owner, BOOL save)
{
    OPENFILENAME o;
    memset(&o, 0, sizeof o);
    o.lStructSize = sizeof o;
    o.hwndOwner = owner;
    o.lpstrFilter = "Text files (*.TXT)\0*.TXT\0All files (*.*)\0*.*\0";
    o.lpstrFile = path;
    o.nMaxFile = sizeof path;
    o.lpstrDefExt = "TXT";
    o.Flags = save ? OFN_OVERWRITEPROMPT | OFN_HIDEREADONLY : OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
    return save ? GetSaveFileName(&o) : GetOpenFileName(&o);
}
static void load(HWND w)
{
    static char text[4096];
    OFSTRUCT of;
    HFILE f = OpenFile(path, &of, OF_READ);
    UINT n;
    if (f == HFILE_ERROR) { lstrcpy(status, "Cannot open"); InvalidateRect(w, NULL, TRUE); return; }
    n = _lread(f, text, sizeof text - 1);
    _lclose(f);
    text[n == (UINT)-1 ? 0 : n] = 0;
    SetWindowText(edit, text);
    wsprintf(status, "Loaded %u bytes", n);
    InvalidateRect(w, NULL, TRUE);
}
static void save(HWND w)
{
    static char text[4096];
    int n = GetWindowText(edit, text, sizeof text);
    HFILE f = _lcreat(path, 0);
    if (f == HFILE_ERROR) { lstrcpy(status, "Cannot save"); InvalidateRect(w, NULL, TRUE); return; }
    _lwrite(f, text, (UINT)n);
    _lclose(f);
    wsprintf(status, "Saved %d bytes", n);
    InvalidateRect(w, NULL, TRUE);
}

LRESULT CALLBACK _export MainProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps;
    RECT r;
    switch (m) {
    case WM_CREATE:
        edit = CreateWindow("EDIT", "Classic computing, one woof at a time.",
                            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL,
                            0, 0, 0, 0, w, (HMENU)ID_EDIT, ((LPCREATESTRUCT)lp)->hInstance, NULL);
        return edit ? 0 : -1;
    case WM_SIZE:
        MoveWindow(edit, 0, 0, LOWORD(lp), HIWORD(lp) > 20 ? HIWORD(lp) - 20 : 0, TRUE);
        return 0;
    case WM_SETFOCUS:
        SetFocus(edit);
        return 0;
    case WM_PAINT:
        BeginPaint(w, &ps);
        GetClientRect(w, &r);
        SetBkMode(ps.hdc, TRANSPARENT);
        TextOut(ps.hdc, 4, r.bottom - 18, status, lstrlen(status));
        EndPaint(w, &ps);
        return 0;
    case WM_COMMAND:
        switch (wp) {
        case IDM_OPEN: if (file_dialog(w, FALSE)) load(w); return 0;
        case IDM_SAVE: if (file_dialog(w, TRUE)) save(w); return 0;
        case IDM_EXIT: DestroyWindow(w); return 0;
        case IDM_ABOUT: MessageBox(w, "Notepad16 fixture", "About", MB_OK); return 0;
        }
        break;
    case WM_DESTROY:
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
    HACCEL accel;
    if (!prev) {
        memset(&c, 0, sizeof c);
        c.lpfnWndProc = MainProc;
        c.hInstance = inst;
        c.hIcon = LoadIcon(NULL, IDI_APPLICATION);
        c.hCursor = LoadCursor(NULL, IDC_ARROW);
        c.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        c.lpszMenuName = "MainMenu";
        c.lpszClassName = "Notepad16";
        if (!RegisterClass(&c)) return 1;
    }
    w = CreateWindow("Notepad16", "Notepad16", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                     400, 300, NULL, NULL, inst, NULL);
    if (!w) return 2;
    accel = LoadAccelerators(inst, "MainKeys");
    if (cmd && *cmd) { lstrcpy(path, cmd); load(w); }
    ShowWindow(w, show);
    UpdateWindow(w);
    while (GetMessage(&msg, NULL, 0, 0)) {
        if (!TranslateAccelerator(w, accel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    }
    return (int)msg.wParam;
}
