/* Authored CUI fixture; also executed by the production-client host replay.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
static volatile DWORD controls;
static BOOL W32API control(DWORD event) {
  if (event == CTRL_C_EVENT) {
    controls++;
    return 1;
  }
  return 0;
}
DWORD W32API console_probe(void) {
  HANDLE input = GetStdHandle(STD_INPUT_HANDLE),
         output = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD n;
  if (!SetConsoleTextAttribute(output, 0x1e) ||
      !WriteFile(output, "Ciuki console\r\n", 15, &n, 0) || n != 15)
    return 1;
  if (!SetConsoleCursorPosition(output, (COORD){4, 2}) ||
      !WriteConsoleA(output, "Colour", 6, &n, 0))
    return 2;
  CHAR_INFO cell = {.Char.UnicodeChar = 'X', .Attributes = 0x4f};
  SMALL_RECT region = {0, 4, 0, 4};
  if (!WriteConsoleOutputW(output, &cell, (COORD){1, 1}, (COORD){0, 0},
                           &region))
    return 3;
  char line[32];
  if (!ReadConsoleA(input, line, sizeof(line), &n, 0) || n != 4 ||
      line[0] != 'o' || line[1] != 'k' || line[2] != '\r' || line[3] != '\n')
    return 4;
  if (!SetConsoleMode(input, 0))
    return 5;
  INPUT_RECORD key;
  if (!ReadConsoleInputW(input, &key, 1, &n) || n != 1 ||
      key.EventType != KEY_EVENT || key.Event.KeyEvent.uChar.UnicodeChar != 'R')
    return 6;
  if (!SetConsoleMode(input, ENABLE_PROCESSED_INPUT) ||
      !SetConsoleCtrlHandler((void *)control, 1))
    return 7;
  Sleep(100);
  if (!controls)
    return 8;
  if (!SetConsoleCtrlHandler((void *)control, 0))
    return 9;
  return 0;
}

DWORD W32API gui_console_probe(void) {
  if (!AllocConsole())
    return 10;
  DWORD written;
  BOOL ok = WriteConsoleA(GetStdHandle(STD_OUTPUT_HANDLE), "GUI console\r\n",
                          13, &written, 0);
  return FreeConsole() && ok && written == 13 ? 0 : 11;
}
