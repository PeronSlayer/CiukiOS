/* fx-l10n (lane setup-ext): CiukiOS's own Win32 texts in Italian.
 *
 * kernel32 FormatMessage FROM_SYSTEM: the Italian system table answers the
 * Italian UI language (0, LANG_USER_DEFAULT, LANG_SYSTEM_DEFAULT) and an
 * explicit LANG_ITALIAN request, English stays the answer for English, and
 * every English id has its own Italian text; a FROM_HMODULE lookup with
 * language 0 still asks the loader for LANG_NEUTRAL (ntdll then applies the
 * UI language, tests/host/win32/adapter/runtime_tests.c). The shared
 * w32/ui_language.h helper follows GetUserDefaultUILanguage and an explicit
 * MessageBoxEx language. Production message.c, host-model stubs.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#include <w32/ui_language.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures, checks;
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

static struct w32_teb teb;
_Thread_local struct w32_teb *w32_model_teb = &teb;
static DWORD last_error;
void W32API SetLastError(DWORD e) { last_error = e; }

static uint16_t user_ui = 0x409, system_ui = 0x409;
uint16_t W32API GetUserDefaultUILanguage(void) { return user_ui; }
uint16_t W32API GetSystemDefaultUILanguage(void) { return system_ui; }

/* CP1252 = Latin-1 for every character of the tables (accented letters). */
int W32API MultiByteToWideChar(DWORD cp, DWORD flags, const char *s, int n, WCHAR *w, int cap) {
  (void)cp; (void)flags;
  if (n < 0) n = (int)strlen(s) + 1;
  if (!w || !cap) return n;
  int i = 0;
  for (; i < n && i < cap; i++) w[i] = (uint8_t)s[i];
  return i;
}
int W32API WideCharToMultiByte(DWORD cp, DWORD flags, const WCHAR *w, int n, char *s, int cap,
                               const char *dflt, BOOL *used) {
  (void)cp; (void)flags; (void)dflt;
  if (used) *used = 0;
  if (n < 0) { n = 0; while (w[n]) n++; n++; }
  if (!s || !cap) return n;
  int i = 0;
  for (; i < n && i < cap; i++) s[i] = w[i] < 256 ? (char)w[i] : '?';
  return i;
}
void k32_widen(const char *a, WCHAR *out, DWORD n) { MultiByteToWideChar(1252, 0, a, (int)n, out, (int)n); }
void *k32_alloc(DWORD n) { return calloc(1, n); }
void k32_free(void *p, DWORD n) { (void)n; free(p); }
HANDLE W32API LocalAlloc(DWORD f, DWORD n) { (void)f; return calloc(1, n); }
void *w32_copy(void *d, const void *s, uint32_t n) { return memmove(d, s, n); }
uint32_t w32_strlen(const char *s) { return (uint32_t)strlen(s); }
static DWORD module_lang = 0xffffffffu;
HANDLE k32_find_resource(HANDLE h, const void *name, const void *type, DWORD lang, int wide) {
  (void)h; (void)name; (void)type; (void)wide;
  module_lang = lang;
  return 0;
}
HANDLE W32API LoadResource(HANDLE h, HANDLE r) { (void)h; return r; }
DWORD W32API SizeofResource(HANDLE h, HANDLE r) { (void)h; (void)r; return 0; }

DWORD W32API FormatMessageA(DWORD, const void *, DWORD, DWORD, char *, DWORD, void *);
DWORD W32API FormatMessageW(DWORD, const void *, DWORD, DWORD, WCHAR *, DWORD, void *);

/* Every id of the English system table (message.c system_messages). */
static const DWORD ids[] = {0, 1, 2, 3, 4, 5, 6, 8, 13, 14, 15, 16, 17, 18, 19, 21, 24, 29, 30, 31, 32, 33,
  38, 39, 50, 53, 80, 82, 87, 110, 111, 112, 120, 122, 123, 126, 127, 145, 170, 183, 193, 203, 206,
  234, 259, 267, 317, 998, 1004, 1010, 1011, 1012, 1013, 1018, 1062, 1113, 1114, 1223, 1400, 1812,
  1813, 1814, 1815, 0x80004001u, 0x80004002u, 0x80004003u, 0x80004004u, 0x80004005u, 0x8000ffffu};

static const char *system_text(DWORD id, DWORD lang) {
  static char text[512];
  text[0] = 0;
  /* IGNORE_INSERTS keeps %1 of ids 193 and 317. */
  return FormatMessageA(0x1200, 0, id, lang, text, sizeof(text), 0) ? text : NULL;
}

int main(void) {
  char english[512], italian[512];
  /* English UI: unchanged output (tests/host/win32/kernel32_upper_test.c). */
  CHECK(!strcmp(system_text(2, 0), "The system cannot find the file specified.\r\n"));
  CHECK(!strcmp(system_text(5, 0x409), "Access is denied.\r\n"));
  /* Explicit Italian, LANG_ITALIAN with a neutral sublanguage included. */
  CHECK(!strcmp(system_text(2, 0x410), "Impossibile trovare il file specificato.\r\n"));
  CHECK(!strcmp(system_text(5, 0x10), "Accesso negato.\r\n"));
  CHECK(!strcmp(system_text(0x80070005u, 0x410), "Accesso negato.\r\n"));
  CHECK(!strcmp(system_text(193, 0x410), "%1 non \xe8 un'applicazione Win32 valida.\r\n"));
  /* Another language: ERROR_RESOURCE_LANG_NOT_FOUND, as before. */
  last_error = 0;
  CHECK(!system_text(2, 0x407) && last_error == 15100);
  /* Every English id has an Italian text of its own. */
  unsigned missing = 0;
  for (unsigned i = 0; i < sizeof(ids) / sizeof(*ids); i++) {
    const char *e = system_text(ids[i], 0x409);
    CHECK(e != NULL);
    snprintf(english, sizeof(english), "%s", e ? e : "");
    const char *t = system_text(ids[i], 0x410);
    snprintf(italian, sizeof(italian), "%s", t ? t : "");
    if (!t || !strcmp(english, italian)) {
      missing++;
      printf("untranslated system message %#lx\n", (unsigned long)ids[i]);
    }
    CHECK(!t || (strstr(english, "%1") != NULL) == (strstr(italian, "%1") != NULL));
    CHECK(!t || (strstr(english, "%2") != NULL) == (strstr(italian, "%2") != NULL));
  }
  CHECK(!missing);
  /* Italian UI language: 0 and LANG_USER_DEFAULT follow the user, the
   * system default the machine; UTF-16 keeps the accents. */
  user_ui = 0x410;
  CHECK(!strcmp(system_text(3, 0), "Impossibile trovare il percorso specificato.\r\n"));
  CHECK(!strcmp(system_text(3, 0x400), "Impossibile trovare il percorso specificato.\r\n"));
  CHECK(!strcmp(system_text(3, 0x800), "The system cannot find the path specified.\r\n"));
  CHECK(!strcmp(system_text(3, 0x409), "The system cannot find the path specified.\r\n"));
  WCHAR w[128];
  CHECK(FormatMessageW(0x1000, 0, 19, 0, w, 128, 0) && w[0] == 'I' && w[12] == 0xe8);  /* "Il supporto è ..." */
  system_ui = 0x410;
  user_ui = 0x409;
  CHECK(!strcmp(system_text(39, 0x800), "Il disco \xe8 pieno.\r\n"));
  CHECK(!strcmp(system_text(39, 0), "The disk is full.\r\n"));
  /* FROM_HMODULE with language 0 asks the loader for LANG_NEUTRAL. */
  module_lang = 0xffffffffu;
  CHECK(!FormatMessageA(0x800, (void *)(uintptr_t)0x800, 100, 0, english, sizeof(english), 0) && module_lang == 0);
  /* w32/ui_language.h: the user's language unless the caller names one. */
  user_ui = 0x409;
  CHECK(!w32_ui_italian(0) && w32_ui_italian(0x410) && w32_ui_italian(0x810) && !w32_ui_italian(0x409));
  CHECK(!strcmp(W32_TEXT("Cancel", "Annulla"), "Cancel"));
  user_ui = 0x410;
  CHECK(w32_ui_italian(0) && w32_ui_italian(0x400) && !w32_ui_italian(0x409) && !w32_ui_italian(0x407));
  CHECK(!strcmp(W32_TEXT("Cancel", "Annulla"), "Annulla"));
  if (failures) {
    printf("FAIL l10n win32 %d/%d\n", failures, checks);
    return 1;
  }
  printf("PASS l10n win32 checks=%d: FormatMessage Italian system table (UI, explicit, parity), "
         "LANG_NEUTRAL module lookups, ui_language helper\n", checks);
  return 0;
}
