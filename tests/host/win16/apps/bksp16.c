/* fx-bksp (owner 2026-11-23): Backspace in a Win16 edit control, the way a
 * Windows 3.1 setup program reads a name or serial number: an EDIT child
 * of the main window, a GetMessage loop that gives keys to
 * IsDialogMessage first, then TranslateMessage/DispatchMessage. The test
 * types "abxy", three Backspaces (with the kernel's TEXT '\b', with the
 * TEXT 0 of the old desktop, with no TEXT), "c" and Enter, which presses
 * the OK button; the program exits 77 when the edit holds "ac", else 10 +
 * the length of what it holds.
 * SPDX-License-Identifier: MIT */
#include <windows.h>
#include <string.h>
static HWND edit;
static int result = 1;
long FAR PASCAL __export MainProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_COMMAND && wp == IDOK) {
        char text[32];
        GetWindowText(edit, text, sizeof text);
        result = strcmp(text, "ac") ? 10 + (int)strlen(text) : 77;
        DestroyWindow(h);
        return 0;
    }
    if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProc(h, m, wp, lp);
}
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS c;
    MSG msg;
    HWND main;
    (void)cmd;
    if (!prev) {
        memset(&c, 0, sizeof c);
        c.lpfnWndProc = MainProc;
        c.hInstance = inst;
        c.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        c.lpszClassName = "Bksp16";
        if (!RegisterClass(&c)) return 3;
    }
    main = CreateWindow("Bksp16", "Setup", WS_OVERLAPPEDWINDOW, 20, 20, 300, 120, NULL, NULL, inst, NULL);
    if (!main) return 4;
    edit = CreateWindow("EDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,
                        10, 10, 200, 22, main, (HMENU)101, inst, NULL);
    if (!edit || !CreateWindow("BUTTON", "OK", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                               10, 40, 60, 24, main, (HMENU)IDOK, inst, NULL)) return 5;
    ShowWindow(main, show ? show : SW_SHOWNORMAL);
    UpdateWindow(main);
    SetFocus(edit);
    while (GetMessage(&msg, NULL, 0, 0)) {
        if (!IsDialogMessage(main, &msg)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    }
    return result;
}
