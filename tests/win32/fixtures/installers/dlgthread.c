/* Authored model of an installer wizard that works in a thread (fx-gap61 G7,
 * W32-5): NSIS 2.x, Wise and Setup Factory run the installation in a worker
 * thread that reports to the wizard with cross-thread SendMessage, and the
 * wizard ends from the UI thread's handling of the last message:
 *
 *   UI thread    DialogBoxIndirectParam(outer)             modal wizard
 *                outer WM_INITDIALOG: CreateDialog(inner, child page),
 *                  SendMessage(inner, WM_USER+5)           "start" notification
 *                inner WM_USER+5: CreateThread(worker)
 *   worker       SendMessage(inner, WM_USER+2)  x N        progress
 *                SendMessage(inner, WM_USER+4)             "done", then the thread ends
 *   UI thread    inner WM_USER+4: SendMessage(outer, WM_USER+8)   same thread, direct call
 *                outer WM_USER+8: DestroyWindow(inner); EndDialog(outer)
 *   entry        DialogBoxIndirectParam returns 7; C:\WINDOWS\TEMP\DLGTHREAD.TXT
 *                holds "OK 7" and the process exits 0.
 *
 * Microsoft Learn: SendMessage ("if the window was created by a different
 * thread, the system switches to that thread and calls the window procedure;
 * the sending thread is blocked until the message is processed"), EndDialog
 * ("the dialog box ... the DialogBox function returns the value of nResult");
 * NSIS 2.51 Source/exehead/Ui.c (InstProc, install_thread, NotifyCurWnd,
 * outernotify). With the argument "burst" the worker sends 300 progress
 * messages (0x402) in a tight loop before the final one. No commercial bytes.
 * SPDX-License-Identifier: MIT */
#include <w32/kernel32.h>
#include <w32/user32.h>
#include <w32/controls.h>
extern char *W32API GetCommandLineA(void);
extern void W32API ExitProcess(DWORD);

#define WM_START (0x400u + 5)
#define WM_DONE (0x400u + 4)
#define WM_PROGRESS (0x400u + 2)
#define WM_OUTER_NEXT (0x400u + 8)

static HWND outer, inner;
/* One marker file per stage reached (C:\\WINDOWS\\TEMP\\DT-<stage>.TXT): when the wizard hangs the
 * markers show which handler the UI thread never ran. */
static void mark(const char *stage) {
  static const char prefix[] = "C:\\WINDOWS\\TEMP\\DT-";
  char name[64];
  unsigned n = 0;
  for (; prefix[n]; n++) name[n] = prefix[n];
  while (*stage) name[n++] = *stage++;
  name[n++] = '.'; name[n++] = 'T'; name[n++] = 'X'; name[n++] = 'T'; name[n] = 0;
  HANDLE h = CreateFileA(name, 0x40000000u, 0, 0, 2, 128, 0);
  if (h != K32_INVALID) CloseHandle(h);
}
static volatile unsigned progress_count;
static unsigned burst;
static volatile unsigned worker_done;
static HANDLE worker_thread;

/* A DLGTEMPLATE with no controls, as the resource compiler writes it: the
 * 18-byte header, an empty menu, the default class and a title. */
static unsigned template_for(unsigned char *out, DWORD style, int cx, int cy) {
  unsigned char *p = out;
#define PUT16(v) do { *p++ = (unsigned char)(v); *p++ = (unsigned char)((v) >> 8); } while (0)
#define PUT32(v) do { PUT16((v) & 0xffff); PUT16(((v) >> 16) & 0xffff); } while (0)
  PUT32(style); PUT32(0); PUT16(0); PUT16(10); PUT16(10); PUT16(cx); PUT16(cy);
  PUT16(0); PUT16(0); PUT16('w'); PUT16(0);
  return (unsigned)(p - out);
}

static DWORD W32API worker(void *unused) {
  (void)unused;
  unsigned n = burst ? 300 : 6;
  for (unsigned i = 0; i < n; i++)
    SendMessageA(inner, WM_PROGRESS, i, 0);
  mark("WORKERDONE");
  SendMessageA(inner, WM_DONE, 0, 0);
  worker_done = 1;
  mark("WORKERRETURNED");
  return 0;   /* the thread ends right after its last SendMessage, as install_thread */
}

static intptr_t W32API inner_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
  (void)lp;
  if (message == WM_START) {
    mark("START");
    worker_thread = CreateThread(0, 0, worker, 0, 0, 0);
    return 0;
  }
  if (message == WM_PROGRESS) {
    if (!progress_count) mark("PROGRESS");
    progress_count++;
    return 0;
  }
  if (message == WM_DONE) {
    mark("DONE");
    SendMessageA(outer, WM_OUTER_NEXT, 1, 0);
    return 0;
  }
  (void)hwnd; (void)wp;
  return 0;
}

static intptr_t W32API outer_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
  (void)lp; (void)wp;
  if (message == WM_INITDIALOG) {
    static unsigned char page[64];
    outer = hwnd;
    template_for(page, WS_CHILD | WS_VISIBLE, 100, 50);
    inner = CreateDialogIndirectParamA(0, (const DLGTEMPLATE *)page, hwnd, inner_proc, 0);
    if (inner) SendMessageA(inner, WM_START, 0, 0);
    return 1;
  }
  if (message == WM_OUTER_NEXT) {
    mark("NEXT");
    DestroyWindow(inner);
    mark("DESTROYED");
    EndDialog(hwnd, 7);
    mark("ENDED");
    return 1;
  }
  return 0;
}

int W32API entry(void) {
  static unsigned char frame[64];
  const char *p = GetCommandLineA();
  while (*p) { if (p[0] == 'b' && p[1] == 'u' && p[2] == 'r' && p[3] == 's' && p[4] == 't') burst = 1; p++; }
  template_for(frame, 0x80000000u | 0x00C00000u | 0x00080000u | 0x80u | 0x10000000u, 200, 100); /* POPUP CAPTION SYSMENU MODALFRAME VISIBLE */
  intptr_t result = DialogBoxIndirectParamA(0, (const DLGTEMPLATE *)frame, 0, outer_proc, 0);
  /* EndDialog runs inside the worker's synchronous send. The UI thread
   * may return here before the sender resumes and sets worker_done. */
  if (worker_thread) {
    WaitForSingleObject(worker_thread, 60000);
    CloseHandle(worker_thread);
  }
  char text[16];
  text[0] = 'O'; text[1] = 'K'; text[2] = ' '; text[4] = ' '; text[6] = '\r'; text[7] = '\n';
  text[3] = (char)('0' + (result >= 0 && result < 10 ? result : 9));
  text[5] = (char)('0' + (worker_done ? 1 : 0));
  HANDLE h = CreateFileA("C:\\WINDOWS\\TEMP\\DLGTHREAD.TXT", 0x40000000u, 0, 0, 2, 128, 0);
  DWORD done;
  if (h != K32_INVALID) { WriteFile(h, text, 8, &done, 0); CloseHandle(h); }
  ExitProcess(result == 7 && worker_done && progress_count ? 0 : 1);
  return 0;
}
