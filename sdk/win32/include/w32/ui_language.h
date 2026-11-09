/* fx-l10n: CiukiOS's own Win32 texts (USER message boxes and property
 * sheets, MPR, printing and shell dialogs, TAPI) in the user's UI language,
 * Windows 98 Italian edition wording (docs/design/localization.md 7),
 * CP1252 like every ANSI string of these DLLs. The language is kernel32's
 * GetUserDefaultUILanguage() (the user's then the machine's ui_language=)
 * unless a caller names one (MessageBoxEx wLanguageId); 0 or a neutral
 * language means the user's. Each DLL imports GetUserDefaultUILanguage from
 * kernel32 (the import lists of scripts/win32).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef W32_UI_LANGUAGE_H
#define W32_UI_LANGUAGE_H
#include <stdint.h>
#ifdef W32_HOST_MODEL
uint16_t W32API GetUserDefaultUILanguage(void) __attribute__((weak));
#else
uint16_t W32API GetUserDefaultUILanguage(void);
#endif
static inline int w32_ui_italian(uint16_t language) {
  if (!(language & 0x3ff)) {
#ifdef W32_HOST_MODEL
    if (!GetUserDefaultUILanguage)
      return 0;
#endif
    language = GetUserDefaultUILanguage();
  }
  return (language & 0x3ff) == 0x10;
}
#define W32_TEXT(english, italian) (w32_ui_italian(0) ? (italian) : (english))
#endif
