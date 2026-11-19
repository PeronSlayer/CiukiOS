/* fx-gap61 G1: the Windows 98 NLS enumerations and calendar queries
 * (EnumDateFormats[Ex], EnumTimeFormats, EnumCalendarInfo[Ex],
 * GetCalendarInfo, EnumSystemLocalesW, EnumSystemCodePages, GetCPInfoExA)
 * over the production locale records, with and without the user's Regional
 * Settings overrides (regional_test.h). Expectations: Microsoft Learn for
 * each API; order and refusals as Wine 10.0 dlls/kernelbase/locale.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
DECL(BOOL, EnumDateFormatsA, (void *, DWORD, DWORD));
DECL(BOOL, EnumDateFormatsW, (void *, DWORD, DWORD));
DECL(BOOL, EnumDateFormatsExA, (void *, DWORD, DWORD));
DECL(BOOL, EnumTimeFormatsA, (void *, DWORD, DWORD));
DECL(BOOL, EnumTimeFormatsW, (void *, DWORD, DWORD));
DECL(BOOL, EnumCalendarInfoA, (void *, DWORD, DWORD, DWORD));
DECL(BOOL, EnumCalendarInfoExW, (void *, DWORD, DWORD, DWORD));
DECL(int, GetCalendarInfoA, (DWORD, DWORD, DWORD, char *, int, DWORD *));
DECL(int, GetCalendarInfoW, (DWORD, DWORD, DWORD, WCHAR *, int, DWORD *));
DECL(BOOL, EnumSystemLocalesW, (void *, DWORD));
DECL(BOOL, EnumSystemCodePagesA, (void *, DWORD));
DECL(BOOL, EnumSystemCodePagesW, (void *, DWORD));
struct nls_cpinfoexa {
  DWORD max_size;
  uint8_t default_char[2], lead[12];
  WCHAR unicode_default;
  DWORD code_page;
  char name[260];
};
DECL(BOOL, GetCPInfoExA, (DWORD, DWORD, struct nls_cpinfoexa *));
static char nls_seen[16][64];
static DWORD nls_ids[16];
static unsigned nls_count, nls_stop_after;
static void nls_reset(unsigned stop_after) { nls_count = 0; nls_stop_after = stop_after; }
static BOOL nls_keep(void) { return !nls_stop_after || nls_count < nls_stop_after; }
static BOOL W32API nls_text_a(char *s) {
  if (nls_count < 16) snprintf(nls_seen[nls_count], 64, "%s", s);
  nls_count++;
  return nls_keep();
}
static BOOL W32API nls_text_w(WCHAR *s) {
  if (nls_count < 16) {
    unsigned i = 0;
    for (; s[i] && i < 63; i++) nls_seen[nls_count][i] = s[i] < 256 ? (char)s[i] : '?';
    nls_seen[nls_count][i] = 0;
  }
  nls_count++;
  return nls_keep();
}
static BOOL W32API nls_text_id_a(char *s, DWORD id) {
  if (nls_count < 16) nls_ids[nls_count] = id;
  return nls_text_a(s);
}
static BOOL W32API nls_text_id_w(WCHAR *s, DWORD id) {
  if (nls_count < 16) nls_ids[nls_count] = id;
  return nls_text_w(s);
}
static int nls_listed(const char *text) {
  for (unsigned i = 0; i < nls_count && i < 16; i++)
    if (!strcmp(nls_seen[i], text)) return 1;
  return 0;
}
static void nls_enum_tests(void) {
  char a[256];
  WCHAR w[256];
  DWORD n;
  regional_active = 0; /* US English defaults, no override */
  /* Short dates: the current picture first, then the locale's alternatives
   * (Regional Settings list), each once. */
  nls_reset(0);
  CHECK(EnumDateFormatsA(nls_text_a, 0x409, 0) && nls_count == 6 &&
        !strcmp(nls_seen[0], "M/d/yy") && nls_listed("yyyy-MM-dd") && nls_listed("dd.MM.yyyy"));
  nls_reset(0);
  CHECK(EnumDateFormatsA(nls_text_a, 0x409, 2) && !strcmp(nls_seen[0], "dddd, MMMM dd, yyyy") &&
        nls_count == 5);
  nls_reset(0);
  CHECK(EnumDateFormatsA(nls_text_a, 0x409, 8) && nls_count == 1 && !strcmp(nls_seen[0], "MMMM, yyyy"));
  nls_reset(0);
  CHECK(EnumDateFormatsExA(nls_text_id_a, 0x409, 0x40000001) && nls_count == 6 && nls_ids[0] == 1 &&
        nls_ids[5] == 1);
  nls_reset(2);
  CHECK(EnumDateFormatsA(nls_text_a, 0x409, 0) && nls_count == 2); /* the callback stops it */
  CHECK(!EnumDateFormatsA(nls_text_a, 0x409, 4) && last_error == 87); /* DATE_USE_ALT_CALENDAR */
  CHECK(!EnumDateFormatsA(nls_text_a, 0x409, 3) && last_error == 87);
  CHECK(!EnumDateFormatsA(NULL, 0x409, 0) && last_error == 87);
  CHECK(!EnumDateFormatsA(nls_text_a, 0x0407, 0) && last_error == 87); /* not installed */
  /* Italian locale data, wide. */
  nls_reset(0);
  CHECK(EnumDateFormatsW(nls_text_w, 0x410, 0) && !strcmp(nls_seen[0], "dd/MM/yyyy") &&
        nls_count == 6 && nls_listed("M/d/yy"));
  /* Times: the current picture, alternatives; TIME_NOSECONDS the short time. */
  nls_reset(0);
  CHECK(EnumTimeFormatsA(nls_text_a, 0x409, 0) && !strcmp(nls_seen[0], "h:mm:ss tt") && nls_count == 5);
  nls_reset(0);
  CHECK(EnumTimeFormatsW(nls_text_w, 0x410, 2) && nls_count == 1 && !strcmp(nls_seen[0], "HH:mm"));
  CHECK(!EnumTimeFormatsA(nls_text_a, 0x409, 1) && last_error == 1004);
  /* With the user's override the override comes first and is not repeated. */
  reg_defaults(&regional_preferences, 1);
  reg_copy(regional_preferences.value[REG_DATE], "yyyy-MM-dd");
  reg_copy(regional_preferences.value[REG_TIME], "h.mm tt");
  regional_active = 1;
  nls_reset(0);
  CHECK(EnumDateFormatsA(nls_text_a, 0x400, 0) && !strcmp(nls_seen[0], "yyyy-MM-dd") &&
        !strcmp(nls_seen[1], "dd/MM/yyyy") && nls_count == 6);
  nls_reset(0);
  CHECK(EnumTimeFormatsA(nls_text_a, 0x410, 0) && !strcmp(nls_seen[0], "h.mm tt") &&
        !strcmp(nls_seen[1], "HH:mm:ss") && nls_count == 6);
  /* Calendar information: Gregorian only; user overrides unless
   * CAL_NOUSEROVERRIDE; numbers through CAL_RETURN_NUMBER. */
  CHECK(GetCalendarInfoA(0x400, 1, 5, a, 256, NULL) == 11 && !strcmp(a, "yyyy-MM-dd"));
  CHECK(GetCalendarInfoA(0x400, 1, 0x80000005, a, 256, NULL) == 11 && !strcmp(a, "dd/MM/yyyy"));
  CHECK(GetCalendarInfoA(0x410, 1, 7, a, 256, NULL) == 7 && !strcmp(a, "luned\xec"));
  CHECK(GetCalendarInfoW(0x410, 1, 7, w, 256, NULL) == 7 && w[5] == 0xec);
  CHECK(GetCalendarInfoA(0x409, 1, 0x0d, a, 256, NULL) && !strcmp(a, "Sunday"));
  CHECK(GetCalendarInfoA(0x409, 1, 0x15, a, 256, NULL) && !strcmp(a, "January"));
  CHECK(GetCalendarInfoA(0x409, 1, 0x2d, a, 256, NULL) && !strcmp(a, "Dec"));
  CHECK(GetCalendarInfoA(0x409, 1, 0x21, a, 256, NULL) == 1 && !a[0]); /* 13th month */
  CHECK(GetCalendarInfoA(0x409, 1, 2, a, 256, NULL) && !strcmp(a, "Gregorian Calendar"));
  CHECK(GetCalendarInfoA(0x409, 1, 0x2f, a, 256, NULL) && !strcmp(a, "MMMM, yyyy"));
  CHECK(GetCalendarInfoA(0x409, 1, 0x30, a, 256, NULL) == 5 && !strcmp(a, "2029"));
  CHECK(GetCalendarInfoA(0x409, 1, 0x20000030, NULL, 0, &n) == 4 && n == 2029);
  CHECK(GetCalendarInfoW(0x409, 1, 0x20000001, NULL, 0, &n) == 2 && n == 1);
  CHECK(GetCalendarInfoA(0x409, 3, 0x20000030, NULL, 0, &n) == 4 && n == 2029); /* any calendar */
  CHECK(!GetCalendarInfoA(0x409, 3, 5, a, 256, NULL) && last_error == 87);
  CHECK(!GetCalendarInfoA(0x409, 1, 0x20000005, NULL, 0, &n) && last_error == 1004);
  CHECK(!GetCalendarInfoA(0x409, 1, 0x30, a, 256, &n) && last_error == 87);
  CHECK(!GetCalendarInfoA(0x409, 1, 0x31, a, 256, NULL) && last_error == 1004);
  CHECK(GetCalendarInfoA(0x409, 1, 2, NULL, 0, NULL) == 19);
  CHECK(!GetCalendarInfoA(0x409, 1, 2, a, 5, NULL) && last_error == 122);
  nls_reset(0);
  CHECK(EnumCalendarInfoA(nls_text_a, 0x409, 0xffffffff, 2) && nls_count == 1 &&
        !strcmp(nls_seen[0], "Gregorian Calendar"));
  nls_reset(0);
  CHECK(EnumCalendarInfoA(nls_text_a, 0x409, 2, 2) && nls_count == 0); /* not a calendar of en-US */
  nls_reset(0);
  CHECK(EnumCalendarInfoExW(nls_text_id_w, 0x410, 1, 0x30) && nls_count == 1 && nls_ids[0] == 1 &&
        !strcmp(nls_seen[0], "2029"));
  CHECK(!EnumCalendarInfoA(nls_text_a, 0x409, 0, 2) && last_error == 87);
  regional_active = 0;
  /* Locales and code pages. */
  nls_reset(0);
  CHECK(EnumSystemLocalesW(nls_text_w, 2) && nls_count == 2 && !strcmp(nls_seen[0], "00000409") &&
        !strcmp(nls_seen[1], "00000410"));
  CHECK(!EnumSystemLocalesW(nls_text_w, 3) && last_error == 1004);
  nls_reset(0);
  CHECK(EnumSystemCodePagesA(nls_text_a, 1) && nls_count == 5 && !strcmp(nls_seen[0], "437") &&
        nls_listed("850") && nls_listed("1252") && nls_listed("65001"));
  nls_reset(1);
  CHECK(EnumSystemCodePagesW(nls_text_w, 2) && nls_count == 1);
  CHECK(!EnumSystemCodePagesA(nls_text_a, 0) && last_error == 1004);
  struct nls_cpinfoexa info;
  CHECK(GetCPInfoExA(850, 0, &info) && info.code_page == 850 && info.max_size == 1 &&
        !strcmp(info.name, "850   (OEM - Multilingual Latin I)"));
  CHECK(GetCPInfoExA(0, 0, &info) && info.code_page == 1252);
  CHECK(!GetCPInfoExA(932, 0, &info) && last_error == 87);
  puts("PASS kernel32 upper fx-gap61 NLS enumerations dates times calendars locales code pages");
}
