/* Authored GUI-thread fixture (fx-inst-engines): the pattern of the Wise 32-bit installers (a progress window in a
 * worker thread driven by a 150 ms timer, the main thread waiting for it) and of NSIS (a worker thread reporting to
 * the UI thread with SendMessage). Exit code: 0 ok, 1/2 no class/window, 3 the worker never ended, 4 a send from
 * the main thread to the worker's window returned a wrong value, 5 a send from the worker to the main window did.
 * SPDX-License-Identifier: MIT */
#include <w32/user32.h>
#include <w32/kernel32.h>
extern void W32API ExitProcess(DWORD);
extern void W32API Sleep(DWORD);
extern HINSTANCE W32API GetModuleHandleA(const char *);
extern LRESULT W32API DefWindowProcA(HWND, UINT, WPARAM, LPARAM);
extern LRESULT W32API SendMessageA(HWND, UINT, WPARAM, LPARAM);
extern BOOL W32API PeekMessageA(MSG *, HWND, UINT, UINT, UINT);
extern DWORD W32API MsgWaitForMultipleObjects(DWORD, const HANDLE *, BOOL, DWORD, DWORD);
#define WM_PING (0x400 + 1)
#define WM_PONG (0x400 + 2)
static volatile int stop, worker_send_result, timer_ticks, destroyed;
static HWND main_window, worker_window;
static LRESULT W32API main_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_PONG)
        return (LRESULT)(w * 2 + l);
    return DefWindowProcA(h, m, w, l);
}
static LRESULT W32API worker_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_PING)
        return (LRESULT)(w + l + 100);
    if (m == WM_TIMER)
        timer_ticks++;
    if (m == WM_DESTROY) {
        destroyed = 1;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}
static DWORD W32API worker(void *unused) {
    (void)unused;
    WNDCLASSA c = {0};
    c.lpfnWndProc = worker_proc;
    c.hInstance = GetModuleHandleA(0);
    c.lpszClassName = "CiukiWorkerWindow";
    if (!RegisterClassA(&c))
        return 1;
    worker_window = CreateWindowExA(0, "CiukiWorkerWindow", "", 0x40000000 /* WS_CHILD */, 0, 0, 10, 10, main_window, 0, c.hInstance, 0);
    if (!worker_window)
        return 2;
    SetTimer(worker_window, 25, 150, 0);
    /* the worker reports to the UI thread, which is in its message loop */
    worker_send_result = (int)SendMessageA(main_window, WM_PONG, 20, 2);
    int quit_posted = 0;
    MSG m;
    while (GetMessageA(&m, 0, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
        /* as the Wise progress thread: the main thread's flag is looked at on every (timer) message */
        if (stop && !quit_posted) {
            PostQuitMessage(0);
            quit_posted = 1;
        }
    }
    return 0;
}
static DWORD W32API quick_thread(void *unused) {
    (void)unused;
    return 0;
}
int W32API entry(void) {
    WNDCLASSA c = {0};
    c.lpfnWndProc = main_proc;
    c.hInstance = GetModuleHandleA(0);
    c.lpszClassName = "CiukiMainWindow";
    if (!RegisterClassA(&c))
        ExitProcess(1);
    main_window = CreateWindowExA(0, "CiukiMainWindow", "main", 0x10000000 /* WS_VISIBLE */, 0, 0, 100, 100, 0, 0, c.hInstance, 0);
    if (!main_window)
        ExitProcess(2);
    DWORD id;
    /* NSIS runs a decoder thread that ends while its handle stays open (never closed): the next thread
     * must not be refused for the exited one's slot (exit 6). */
    HANDLE quick = CreateThread(0, 0, quick_thread, 0, 0, &id);
    if (!quick || WaitForSingleObject(quick, 5000) != 0)
        ExitProcess(6);
    HANDLE thread = CreateThread(0, 0, worker, 0, 0, &id);
    if (!thread)
        ExitProcess(6);
    int pinged = 0, ping_result = 0;
    for (DWORD began = GetTickCount(); GetTickCount() - began < 20000;) {
        MSG m;
        while (PeekMessageA(&m, 0, 0, 0, 1)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
        if (worker_window && !pinged) {
            ping_result = (int)SendMessageA(worker_window, WM_PING, 1, 2);   /* to the worker's window */
            pinged = 1;
        }
        if (pinged && timer_ticks >= 2) {   /* the 150 ms timer kept firing: the worker's loop is alive */
            stop = 1;
            if (WaitForSingleObject(thread, 5000) != 0)
                ExitProcess(3);
            ExitProcess(ping_result != 103 ? 4 : worker_send_result != 42 ? 5 : 0);
        }
        MsgWaitForMultipleObjects(1, &thread, 0, 50, 0x4ff /* QS_ALLINPUT */);
    }
    ExitProcess(3);
    return 3;
}
