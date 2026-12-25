/* SPDX-License-Identifier: MIT. fx-explorerperf round 6: member names in the system's OEM code page, included by zip.c.
 *
 * PKWARE APPNOTE.TXT 6.3.10 (https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT) 4.4.4, general purpose bit 11
 * (Language encoding flag, EFS): "If this bit is set, the filename and comment fields for this file MUST be encoded
 * using UTF-8"; Appendix D.1: without it the name is in IBM Code Page 437 ("the ZIP format has historically supported
 * only the original IBM PC character encoding set, commonly referred to as IBM Code Page 437"). Windows XP's
 * Compressed Folders write the names in the system's OEM code page and never set bit 11, which DOS PKUNZIP and every
 * Windows reads the same way. Lead decision 4 (round 6): a name is written in the system's OEM code page when every
 * character of it exists there, and in UTF-8 with bit 11 only when one does not; reading takes both.
 *
 * The OEM code page is the one CiukiOS's Win32 GetOEMCP answers (sdk/win32/kernel32/text.c): 850 when the system's UI
 * language is Italian, 437 otherwise (Windows' OEM code pages of those locales: 850 Multilingual Latin I for Italy,
 * 437 for the United States). The tables are the upper halves of the Unicode Consortium's mappings
 * (https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/PC/CP437.TXT and CP850.TXT); test_zipwrite.py checks them
 * against Python's codecs. Bytes 0x00-0x7F are ASCII (control characters never reach a name: ciukizip_safe_name). */
static const uint16_t zip_cp437[128]={
    0x00c7,0x00fc,0x00e9,0x00e2,0x00e4,0x00e0,0x00e5,0x00e7,0x00ea,0x00eb,0x00e8,0x00ef,0x00ee,0x00ec,0x00c4,0x00c5,
    0x00c9,0x00e6,0x00c6,0x00f4,0x00f6,0x00f2,0x00fb,0x00f9,0x00ff,0x00d6,0x00dc,0x00a2,0x00a3,0x00a5,0x20a7,0x0192,
    0x00e1,0x00ed,0x00f3,0x00fa,0x00f1,0x00d1,0x00aa,0x00ba,0x00bf,0x2310,0x00ac,0x00bd,0x00bc,0x00a1,0x00ab,0x00bb,
    0x2591,0x2592,0x2593,0x2502,0x2524,0x2561,0x2562,0x2556,0x2555,0x2563,0x2551,0x2557,0x255d,0x255c,0x255b,0x2510,
    0x2514,0x2534,0x252c,0x251c,0x2500,0x253c,0x255e,0x255f,0x255a,0x2554,0x2569,0x2566,0x2560,0x2550,0x256c,0x2567,
    0x2568,0x2564,0x2565,0x2559,0x2558,0x2552,0x2553,0x256b,0x256a,0x2518,0x250c,0x2588,0x2584,0x258c,0x2590,0x2580,
    0x03b1,0x00df,0x0393,0x03c0,0x03a3,0x03c3,0x00b5,0x03c4,0x03a6,0x0398,0x03a9,0x03b4,0x221e,0x03c6,0x03b5,0x2229,
    0x2261,0x00b1,0x2265,0x2264,0x2320,0x2321,0x00f7,0x2248,0x00b0,0x2219,0x00b7,0x221a,0x207f,0x00b2,0x25a0,0x00a0,
};
static const uint16_t zip_cp850[128]={
    0x00c7,0x00fc,0x00e9,0x00e2,0x00e4,0x00e0,0x00e5,0x00e7,0x00ea,0x00eb,0x00e8,0x00ef,0x00ee,0x00ec,0x00c4,0x00c5,
    0x00c9,0x00e6,0x00c6,0x00f4,0x00f6,0x00f2,0x00fb,0x00f9,0x00ff,0x00d6,0x00dc,0x00f8,0x00a3,0x00d8,0x00d7,0x0192,
    0x00e1,0x00ed,0x00f3,0x00fa,0x00f1,0x00d1,0x00aa,0x00ba,0x00bf,0x00ae,0x00ac,0x00bd,0x00bc,0x00a1,0x00ab,0x00bb,
    0x2591,0x2592,0x2593,0x2502,0x2524,0x00c1,0x00c2,0x00c0,0x00a9,0x2563,0x2551,0x2557,0x255d,0x00a2,0x00a5,0x2510,
    0x2514,0x2534,0x252c,0x251c,0x2500,0x253c,0x00e3,0x00c3,0x255a,0x2554,0x2569,0x2566,0x2560,0x2550,0x256c,0x00a4,
    0x00f0,0x00d0,0x00ca,0x00cb,0x00c8,0x0131,0x00cd,0x00ce,0x00cf,0x2518,0x250c,0x2588,0x2584,0x00a6,0x00cc,0x2580,
    0x00d3,0x00df,0x00d4,0x00d2,0x00f5,0x00d5,0x00b5,0x00fe,0x00de,0x00da,0x00db,0x00d9,0x00fd,0x00dd,0x00af,0x00b4,
    0x00ad,0x00b1,0x2017,0x00be,0x00b6,0x00a7,0x00f7,0x00b8,0x00b0,0x00a8,0x00b7,0x00b9,0x00b3,0x00b2,0x25a0,0x00a0,
};
static unsigned zip_oem_page;   /* 437 or 850; 0 until first asked (files_zip_codepage) */
void files_zip_codepage(unsigned page) { __atomic_store_n(&zip_oem_page, page == 850 ? 850u : 437u, __ATOMIC_RELEASE); }
static const uint16_t *zip_oem_table(void)
{
    unsigned page = __atomic_load_n(&zip_oem_page, __ATOMIC_ACQUIRE);
    if (!page) {
        /* the machine's UI language, as GetOEMCP (k32_ui_language(1): the machine desktop.cfg) */
        char spelled[96]; const char *path = ciuki_settings_path(CIUKI_MACHINE_SETTINGS, spelled, sizeof(spelled));
        page = path && ciuki_intl_settings_language_(path) == CIUKI_LANG_IT ? 850u : 437u;
        __atomic_store_n(&zip_oem_page, page, __ATOMIC_RELEASE);
    }
    return page == 850 ? zip_cp850 : zip_cp437;
}
static size_t zip_utf8_put(char *out, unsigned c)
{
    if (c < 0x80) { out[0] = (char)c; return 1; }
    if (c < 0x800) { out[0] = (char)(0xC0 | c >> 6); out[1] = (char)(0x80 | (c & 63)); return 2; }
    out[0] = (char)(0xE0 | c >> 12); out[1] = (char)(0x80 | (c >> 6 & 63)); out[2] = (char)(0x80 | (c & 63)); return 3;
}
/* The next code point of a UTF-8 string (advances *s), or -1 for a malformed sequence. */
static long zip_utf8_get(const unsigned char **s)
{
    const unsigned char *p = *s; unsigned c = *p++, n = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : 9;
    if (n == 9) return -1;
    unsigned long v = n ? c & (0x3Fu >> n) : c;
    for (unsigned i = 0; i < n; i++) { if ((*p & 0xC0) != 0x80) return -1; v = v << 6 | (*p++ & 63u); }
    if ((n == 2 && v < 0x800) || (n == 3 && (v < 0x10000 || v > 0x10FFFF)) || (v >= 0xD800 && v <= 0xDFFF)) return -1;
    *s = p; return (long)v;
}
/* An OEM-code-page name (n bytes) as UTF-8 in out (cap bytes, NUL-terminated); -ENAMETOOLONG when it does not fit. */
static int zip_oem_to_utf8(const char *in, size_t n, char *out, size_t cap)
{
    const uint16_t *table = zip_oem_table(); size_t used = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char b = (unsigned char)in[i];
        if (used + 4 > cap) return -ENAMETOOLONG;
        used += zip_utf8_put(out + used, b < 0x80 ? b : table[b - 0x80]);
    }
    if (used >= cap) return -ENAMETOOLONG;
    out[used] = 0; return 0;
}
/* A UTF-8 name in the OEM code page (out: cap bytes, *length the bytes written); -EILSEQ when a character is not in it
 * (or the name is not UTF-8): the caller writes UTF-8 with bit 11. */
static int zip_utf8_to_oem(const char *in, char *out, size_t cap, size_t *length)
{
    const uint16_t *table = zip_oem_table(); size_t used = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p;) {
        long c = zip_utf8_get(&p); if (c < 0) return -EILSEQ;
        int b = c < 0x80 ? (int)c : -1;
        for (unsigned k = 0; b < 0 && k < 128; k++) if (table[k] == (unsigned long)c) b = (int)(0x80 + k);
        if (b < 0) return -EILSEQ;
        if (used + 1 >= cap) return -ENAMETOOLONG;
        out[used++] = (char)b;
    }
    out[used] = 0; *length = used; return 0;
}
static int zip_has_high(const char *s, size_t n) { for (size_t i = 0; i < n; i++) if ((unsigned char)s[i] >= 0x80) return 1; return 0; }
/* The reader's spelling of an entry's name: UTF-8 as stored when bit 11 is set, else converted from the OEM code page
 * (in place, e->name holds CIUKIZIP_NAME_MAX bytes). */
static int zip_entry_name(ciukizip_entry *e)
{
    size_t n = strlen(e->name);
    if ((e->flags & 0x0800u) || !zip_has_high(e->name, n)) return 0;
    char *utf8 = malloc(CIUKIZIP_NAME_MAX + 1); if (!utf8) return -ENOMEM;
    int error = zip_oem_to_utf8(e->name, n, utf8, CIUKIZIP_NAME_MAX + 1);
    if (!error) memcpy(e->name, utf8, strlen(utf8) + 1);
    free(utf8); return error;
}
