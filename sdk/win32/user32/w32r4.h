/* fx-gap61 w32r4: Windows 98 USER32 functions ported from Wine 10.0
 * (w32r4_ports.c). PE32 layouts of the Platform SDK records (winuser.h)
 * and the private seams the ports use in the other USER modules.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef U32_W32R4_H
#define U32_W32R4_H
#include "unicode.h"

typedef struct {
  DWORD cbSize, flags;
  HCURSOR hCursor;
  POINT ptScreenPos;
} U32CURSORINFO;
#define U32_CURSOR_SHOWING 1u

typedef struct {
  DWORD cbSize, flags;
  HWND hwndActive, hwndFocus, hwndCapture, hwndMenuOwner, hwndMoveSize, hwndCaret;
  RECT rcCaret;
} U32GUITHREADINFO;
#define U32_GUI_CARETBLINKING 1u
#define U32_GUI_INMOVESIZE 2u
#define U32_GUI_INMENUMODE 4u

typedef struct {
  DWORD cbSize;
  RECT rcScrollBar;
  int dxyLineButton, xyThumbTop, xyThumbBottom, reserved;
  DWORD rgstate[6];
} U32SCROLLBARINFO;

typedef struct {
  DWORD cbSize;
  RECT rcTitleBar;
  DWORD rgstate[6];
} U32TITLEBARINFO;

typedef struct {
  UINT cbSize;
  HWND hwnd;
  DWORD dwFlags;
  UINT uCount;
  DWORD dwTimeout;
} U32FLASHWINFO;

/* oleacc.h STATE_SYSTEM_* and winuser.h OBJID_* values. */
#define U32_STATE_UNAVAILABLE 0x00000001u
#define U32_STATE_PRESSED 0x00000008u
#define U32_STATE_INVISIBLE 0x00008000u
#define U32_STATE_OFFSCREEN 0x00010000u
#define U32_STATE_FOCUSABLE 0x00100000u
#define U32_OBJID_VSCROLL ((LONG)0xFFFFFFFB)
#define U32_OBJID_HSCROLL ((LONG)0xFFFFFFFA)
#define U32_OBJID_CLIENT ((LONG)0xFFFFFFFC)
#define U32_SBM_GETSCROLLBARINFO 0x00EBu

typedef void(W32API *U32SENDASYNCPROC)(HWND, UINT, uintptr_t, LRESULT);
typedef BOOL(W32API *U32PROPENUMPROCA)(HWND, const char *, HANDLE);
typedef BOOL(W32API *U32PROPENUMPROCW)(HWND, const WCHAR *, HANDLE);
typedef BOOL(W32API *U32PROPENUMPROCEXA)(HWND, char *, HANDLE, uintptr_t);
typedef BOOL(W32API *U32PROPENUMPROCEXW)(HWND, WCHAR *, HANDLE, uintptr_t);

/* Seams of the other modules. */
BOOL u32_caret_info(DWORD tid, HWND *window, RECT *rect); /* classic.c */
extern HWND u32_move_size_window;                          /* childframe.c */
BOOL u32_scroll_bar_info(HWND, int bar, U32SCROLLBARINFO *); /* scroll.c */
/* SendMessageCallback results waiting for the calling thread
 * (w32r4_ports.c): delivered by GetMessage, PeekMessage and WaitMessage. */
BOOL u32_callbacks_pending(void);
UINT u32_callbacks_dispatch(void);
void u32_callbacks_cleanup(DWORD tid);
#endif
