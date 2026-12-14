/* Private session-local console RPC; no pointers. SPDX-License-Identifier:
 * LGPL-2.1-or-later */
#ifndef WR_CONSOLE_PROTOCOL_H
#define WR_CONSOLE_PROTOCOL_H
#include "../../sdk/win32/include/w32/console.h"
#include "../../sdk/win32/include/w32/server.h"
#define W32C_OP 0x1d0u
/* Native desktop enrollment: two words {magic, version=1}, one channel FD.
 * Only the kernel-attested desktop PID may replace the notification sink. */
#define W32C_WATCH_MAGIC 0x57433332u
/* fx-idlework: a one-word message on the same channel telling the desktop
 * that an end-session request (ExitWindowsEx, InitiateSystemShutdown) is
 * waiting for its W32R_SHUTDOWN_POLL. Windows 98 starts the end-session
 * inside the call; the desktop no longer polls the service every 500 ms to
 * find out. */
#define W32C_WATCH_SESSION 0x57435353u
/* fx-pointprint c20: a one-word message on the same channel telling the desktop that a Point and Print connection request
 * (W32R_PRINT_CONNECT) waits for its TAKE; the desktop also takes once when it enrolls and at a slow safety interval. */
#define W32C_WATCH_PRINTCONN 0x57435043u
enum {
  W32C_ALLOC = 1,
  W32C_ATTACH,
  W32C_FREE,
  W32C_CHILD,
  W32C_WRITE,
  W32C_READ,
  W32C_INPUT,
  W32C_PEEK,
  W32C_EVENTS,
  W32C_GETMODE,
  W32C_SETMODE,
  W32C_INFO,
  W32C_CURSOR,
  W32C_ATTR,
  W32C_FILLCHAR,
  W32C_FILLATTR,
  W32C_RECT,
  W32C_SIZE,
  W32C_TITLE,
  W32C_GETTITLE,
  W32C_FLUSH,
  W32C_CONTROL,
  W32C_ENUM,
  W32C_SNAPSHOT,
  W32C_INJECT,
  W32C_PROPERTIES,
  W32C_CLOSE,
  W32C_CURSORINFO,
  W32C_HANDLE_CLOSE,
  W32C_LINEAR,
  /* fx-gap61 G1 (Wine 10.0 programs/conhost/conhost.c read_output,
   * scroll_output, create_screen_buffer, screen_buffer_activate). */
  W32C_READOUT,
  W32C_SCROLL,
  W32C_NEWBUFFER,
  W32C_ACTIVATE
};
#define W32C_LAST W32C_ACTIVATE
/* ALLOC request flags (fx-followups8): bit 0 makes a console no window shows (CREATE_NO_WINDOW). The desktop's
 * ENUM never lists it. */
#define W32C_ALLOC_NO_WINDOW 1u
#define W32C_INPUT_HANDLE 0x7fffeff3u
#define W32C_OUTPUT_HANDLE 0x7fffeff7u
/* CreateConsoleScreenBuffer handles: 3 modulo 4, so never a native standard
 * handle (W32_NATIVE_STD_HANDLE, multiples of 4) nor a kernel object handle. */
#define W32C_BUFFERS 15u
#define W32C_BUFFER_HANDLE(n) (0x7fffef03u + 4u * (uint32_t)(n))
#define W32C_IS_BUFFER_HANDLE(h)                                                \
  ((uint32_t)(h) >= W32C_BUFFER_HANDLE(1) &&                                    \
   (uint32_t)(h) <= W32C_BUFFER_HANDLE(W32C_BUFFERS) && ((uint32_t)(h) & 3u) == 3u)
#define W32C_WIDTH 80u
#define W32C_ROWS 25u
#define W32C_MAX_WIDTH 160u
#define W32C_MAX_ROWS 2000u
#define W32C_QUEUE 512u
#define W32C_LINE 1024u
/* Request: index=action, key=handle (client) or console ID (desktop),
 * type/flags/access action arguments, data fixed records or UTF16 text.
 * Reply count=items, key=console ID; type=mode (GETMODE) or revision (ENUM),
 * disposition=inherited Ctrl+C ignore flag (ALLOC/ATTACH), first live
 * represented PID (desktop-only ENUM; the window is hosted by the desktop).
 * Empty READ/EVENTS gives error 232; clients wait outside the RPC lock.
 * CONTROL type=private worker TID enrolls/rearms its W32SRV latch. Input
 * changes notify that worker, which signals the process's waiting readers.
 * ATTACH key=0 claims an already reserved inherited attachment, -1 uses
 * attested parent, otherwise it is a target process ID. CHILD key=child PID.
 * SNAPSHOT: type=first row; reply state followed by <=25 rows of CHAR_INFO.
 * Desktop INJECT supplies INPUT_RECORDs, CLOSE queues CTRL_CLOSE_EVENT. */
struct w32c_state {
  CONSOLE_SCREEN_BUFFER_INFO info;
  CONSOLE_CURSOR_INFO cursor;
  uint32_t id;
  uint32_t revision;
  uint32_t font;
  uint32_t processes;
  char title[778];
};
struct w32c_rect {
  COORD size;
  COORD origin;
  SMALL_RECT region;
};
/* READOUT: type = start coordinate, flags = 0 characters, 1 attributes
 * (access = count), 2 cells (access = width | rows << 16; the reply is the
 * SMALL_RECT read followed by width*rows CHAR_INFO). */
#define W32C_READ_TEXT 0u
#define W32C_READ_ATTR 1u
#define W32C_READ_CELLS 2u
/* SCROLL data: ScrollConsoleScreenBuffer's rectangles, origin and fill. */
struct w32c_scroll {
  SMALL_RECT scroll;
  SMALL_RECT clip;
  COORD origin;
  CHAR_INFO fill;
};
#endif
