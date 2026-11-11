/* Win32 console ABI. Original code; SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifndef CIUKI_W32_CONSOLE_H
#define CIUKI_W32_CONSOLE_H
#include <stdint.h>
typedef struct {
  int16_t X;
  int16_t Y;
} COORD;
typedef struct {
  int16_t Left;
  int16_t Top;
  int16_t Right;
  int16_t Bottom;
} SMALL_RECT;
typedef struct {
  union {
    uint16_t UnicodeChar;
    char AsciiChar;
  } Char;
  uint16_t Attributes;
} CHAR_INFO;
typedef struct {
  int32_t bKeyDown;
  uint16_t wRepeatCount;
  uint16_t wVirtualKeyCode;
  uint16_t wVirtualScanCode;
  union {
    uint16_t UnicodeChar;
    char AsciiChar;
  } uChar;
  uint32_t dwControlKeyState;
} KEY_EVENT_RECORD;
typedef struct {
  uint16_t EventType;
  union {
    KEY_EVENT_RECORD KeyEvent;
    uint8_t reserved[16];
  } Event;
} INPUT_RECORD;
typedef struct {
  COORD dwSize;
  COORD dwCursorPosition;
  uint16_t wAttributes;
  SMALL_RECT srWindow;
  COORD dwMaximumWindowSize;
} CONSOLE_SCREEN_BUFFER_INFO;
typedef struct {
  uint32_t dwSize;
  int32_t bVisible;
} CONSOLE_CURSOR_INFO;
#define STD_INPUT_HANDLE ((uint32_t)-10)
#define STD_OUTPUT_HANDLE ((uint32_t)-11)
#define STD_ERROR_HANDLE ((uint32_t)-12)
#define ATTACH_PARENT_PROCESS ((uint32_t)-1)
#define ENABLE_PROCESSED_INPUT 1u
#define ENABLE_LINE_INPUT 2u
#define ENABLE_ECHO_INPUT 4u
#define ENABLE_WINDOW_INPUT 8u
#define ENABLE_MOUSE_INPUT 16u
#define ENABLE_INSERT_MODE 32u
#define ENABLE_QUICK_EDIT_MODE 64u
#define ENABLE_EXTENDED_FLAGS 128u
#define ENABLE_PROCESSED_OUTPUT 1u
#define ENABLE_WRAP_AT_EOL_OUTPUT 2u
#define KEY_EVENT 1u
#define CTRL_C_EVENT 0u
#define CTRL_BREAK_EVENT 1u
#define CTRL_CLOSE_EVENT 2u
/* fx-bc-ax8: a PE started by a native program that mapped its descriptors
 * 0-2 (environment CIUKI_STD_HANDLES=<mask>, bit n = descriptor n) gets these
 * private standard handles; kernel32 reads and writes the descriptors with
 * the native calls. Personality-private values, never kernel object handles. */
#define W32_NATIVE_STD_BASE 0x7fffefe0u
#define W32_NATIVE_STD_HANDLE(fd) (W32_NATIVE_STD_BASE + 4u * (uint32_t)(fd))
/* Round 2: any native descriptor below 128 (CIUKI_OPEN_MAX), so anonymous
 * pipes (CreatePipe over the kernel byte pipes) use the same handle space. */
#define W32_NATIVE_FD_MAX 128u
#define W32_NATIVE_STD_ENV "CIUKI_STD_HANDLES="
#endif
