/* Generated-font regression over production libfont, deskui and GDI.
 * SPDX-License-Identifier: MIT */
#include "../../../sdk/win32/gdi32/native_font.h"
#include "../../../sdk/win32/gdi32/internal.h"
#include "../win32/gdi32/support.h"
#include "../../../apps/libdeskui/deskui.h"
#include <ciuki/font.h>
#include "../../../sdk/sysroot-overlay/include/ciuki/registry.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "symbols_expected.h" /* From the separately reviewed TSV oracle. */

static char links[1024], install[1024];
static DWORD links_size, last_error;
struct reg_root *reg_open_root(const char *name) { return !strcmp(name, "System") ? (struct reg_root *)1 : NULL; }
void reg_close_root(struct reg_root *root) { (void)root; }
int reg_get_binary(struct reg_root *root, const char *key, const char *name, void *out, size_t *n) {
  (void)root;
  if (!links_size || strcmp(key, "System\\Fonts\\SystemLink") || strcmp(name, "Liberation Sans")) return -1;
  assert(*n >= links_size); memcpy(out, links, links_size); *n = links_size; return 0;
}
static void path_of(const char *s, char *out) {
  size_t n = strlen(s); assert(n < 2048);
  for (size_t i = 0; i <= n; i++) out[i] = s[i] == '\\' ? '/' : s[i];
}
void W32API SetLastError(DWORD e) { last_error = e; }
void *W32API CreateFileA(const char *s, DWORD a, DWORD share, void *sa, DWORD c, DWORD f, void *t) {
  (void)share; (void)sa; (void)c; (void)f; (void)t;
  char p[2048]; path_of(s, p);
  FILE *file = fopen(p, a & 0x40000000u ? "wb" : "rb");
  return file ? file : (void *)(intptr_t)-1;
}
BOOL W32API ReadFile(void *h, void *out, DWORD n, DWORD *got, void *o) {
  (void)o; *got = (DWORD)fread(out, 1, n, h); return !ferror(h);
}
BOOL W32API WriteFile(void *h, const void *out, DWORD n, DWORD *put, void *o) {
  (void)o; *put = (DWORD)fwrite(out, 1, n, h); return *put == n;
}
DWORD W32API GetFileSize(void *h, DWORD *high) {
  long at = ftell(h); assert(!fseek(h, 0, SEEK_END)); long n = ftell(h); assert(!fseek(h, at, SEEK_SET));
  if (high) *high = 0;
  return (DWORD)n;
}
DWORD W32API SetFilePointer(void *h, LONG at, LONG *high, DWORD how) {
  (void)high; return fseek(h, at, (int)how) ? 0xffffffffu : (DWORD)ftell(h);
}
BOOL W32API CloseHandle(void *h) { return !fclose(h); }
BOOL W32API CopyFileA(const char *a, const char *b, BOOL exclusive) {
  char from[2048], to[2048]; path_of(a, from); path_of(b, to);
  FILE *existing = exclusive ? fopen(to, "rb") : 0;
  if (existing) { fclose(existing); return 0; }
  FILE *in = fopen(from, "rb"), *out = fopen(to, "wb");
  if (!in || !out) { if (in) fclose(in); if (out) fclose(out); return 0; }
  uint8_t bytes[4096]; size_t n;
  while ((n = fread(bytes, 1, sizeof(bytes), in))) assert(fwrite(bytes, 1, n, out) == n);
  assert(!ferror(in)); fclose(in); fclose(out); return 1;
}
BOOL W32API DeleteFileA(const char *p) { char path[2048]; path_of(p, path); return !remove(path); }
static LONG W32API reg_open(void *r, const char *key, DWORD a, DWORD b, void **out) {
  (void)r; (void)a; (void)b;
  if (!strstr(key, "FontLink\\SystemLink")) return 2;
  *out = (void *)1; return 0;
}
static LONG W32API reg_query(void *key, const char *name, DWORD *r, DWORD *type, uint8_t *out, DWORD *n) {
  (void)key; (void)r;
  if (!links_size || (strcmp(name, "Arial") && strcmp(name, "Liberation Sans"))) return 2;
  *type = 7;
  if (*n < links_size) { *n = links_size; return 234; }
  memcpy(out, links, links_size); *n = links_size; return 0;
}
static LONG W32API reg_close(void *key) { (void)key; return 0; }
/* File enumeration adapter advertises the actual generated store fixture. */
static BOOL W32API find_next(void *h, void *out) { (void)h; (void)out; return 0; }
static void *W32API find_first(const char *p, void *out) {
  (void)p;
  char path[2048]; snprintf(path, sizeof(path), "%s/found.fon", install);
  FILE *file = fopen(path, "rb");
  if (!file) return (void *)(intptr_t)-1;
  fclose(file); memset(out, 0, 320); memcpy((char *)out + 44, "found.fon", 10);
  return (void *)1;
}
static BOOL W32API find_close(void *h) { return h == (void *)1; }
void *W32API LoadLibraryA(const char *s) { (void)s; return (void *)1; }
void *W32API GetProcAddress(void *h, const char *s) {
  (void)h;
#define PROC(n, f) if (!strcmp(s, n)) return (void *)(f)
  PROC("RegOpenKeyExA", reg_open); PROC("RegQueryValueExA", reg_query); PROC("RegCloseKey", reg_close);
  PROC("FindFirstFileA", find_first); PROC("FindNextFileA", find_next); PROC("FindClose", find_close);
#undef PROC
  return 0;
}
static HFONT font(const char *family, int height, int weight, int italic, int charset) {
  HFONT f = CreateFontA(height, 0, 0, 0, weight, italic, 0, 0, charset, 0, 0, 0, 0, family);
  assert(f); return f;
}
static uint8_t *outline(HDC dc, unsigned cp, GLYPHMETRICS *gm, DWORD *n) {
  MAT2 identity = {{0, 1}, {0, 0}, {0, 0}, {0, 1}};
  *n = GetGlyphOutlineW(dc, cp, GGO_GRAY8_BITMAP, gm, 0, 0, &identity);
  assert(*n != GDI_ERROR && *n && *n < 65536);
  uint8_t *data = malloc(*n); assert(data);
  assert(GetGlyphOutlineW(dc, cp, GGO_GRAY8_BITMAP, gm, *n, data, &identity) == *n);
  return data;
}
static void chain(const char *a, const char *b) {
  size_t one = strlen(a) + 1, two = strlen(b) + 1;
  assert(one + two + 1 < sizeof(links));
  memcpy(links, a, one); memcpy(links + one, b, two); links[one + two] = 0;
  links_size = (DWORD)(one + two + 1);
}
static void native(const char *dir) {
  char path[2048]; snprintf(path, sizeof(path), "%s/system/LiberationSans-Regular.ttf", dir);
  struct ciuki_font_face *base, *linked;
  assert(!ciuki_font_open(path, &base));
  snprintf(path, sizeof(path), "%s/system/DejaVuSans.ttf", dir);
  assert(!ciuki_font_open(path, &linked));
  unsigned g; assert(!ciuki_font_lookup(base, 0x3b1, &g) && !g);
  assert(!ciuki_font_lookup(linked, 0x3b1, &g) && g);
  uint32_t a[64 * 32] = {0}, b[64 * 32] = {0};
  struct du_canvas ca = {a, 64, 32, {0, 0, 64, 32}}, cb = {b, 64, 32, {0, 0, 64, 32}};
  assert(!du_text_face(&ca, base, 16 * 64, 4, 24, "\xce\xb1", 0xffffff));
  assert(!du_text_face(&cb, linked, 16 * 64, 4, 24, "\xce\xb1", 0xffffff));
  assert(!memcmp(a, b, sizeof(a)));
  int32_t aa, bb; assert(!ciuki_font_measure(base, 16 * 64, "\xce\xb1", 2, &aa));
  assert(!ciuki_font_measure(linked, 16 * 64, "\xce\xb1", 2, &bb) && aa == bb);
  unsigned ink = 0; for (unsigned i = 0; i < 64 * 32; i++) ink += !!a[i]; assert(ink > 10);
  ciuki_font_close(base); ciuki_font_close(linked);
  /* The registry changes the ordered native chain too, without public ABI. */
  chain("LiberationSerif-Regular.ttf,Liberation Serif", "DejaVuSans.ttf,DejaVu Sans");
  snprintf(path, sizeof(path), "%s/system/LiberationSans-Regular.ttf", dir);
  assert(!ciuki_font_open(path, &base));
  snprintf(path, sizeof(path), "%s/system/LiberationSerif-Regular.ttf", dir);
  assert(!ciuki_font_open(path, &linked));
  memset(a, 0, sizeof(a)); memset(b, 0, sizeof(b));
  assert(!du_text_face(&ca, base, 16 * 64, 4, 24, "\xce\xb1", 0xffffff));
  assert(!du_text_face(&cb, linked, 16 * 64, 4, 24, "\xce\xb1", 0xffffff));
  assert(!memcmp(a, b, sizeof(a)));
  ciuki_font_close(base); ciuki_font_close(linked); links_size = 0;
}
static void native_symbols(const char *dir) {
  char path[2048]; snprintf(path, sizeof(path), "%s/system/wingding.ttf", dir);
  struct ciuki_font_face *face; assert(!ciuki_font_open(path, &face));
  struct ciuki_font_metrics m; assert(!ciuki_font_get_metrics(face, &m));
  assert(m.units_per_em == 2048 && m.ascent == 1837 && m.descent == -357 && !m.line_gap);
  assert(m.typo_ascent == 1638 && m.typo_descent == -410 && !m.typo_line_gap);
  assert(m.win_ascent == 1837 && m.win_descent == 357 && m.glyph_count == 223);
  struct ciuki_font_size_metrics scaled;
  assert(!ciuki_font_get_size_metrics(face, 2048, &scaled) && scaled.max_advance == 2186);
  for (unsigned c = 0; c < 256; c++) {
    unsigned byte, pua;
    assert(!ciuki_font_lookup(face, c, &byte));
    assert(!ciuki_font_lookup(face, 0xf000 + c, &pua) && byte == pua);
    assert(!!byte == !!wingdings_unicode[c]);
    if (wingdings_advance[c]) {
      int advance, bearing;
      assert(!ciuki_font_hmetrics(face, byte, &advance, &bearing));
      assert(advance == wingdings_advance[c]);
    }
  }
  /* Semantic Unicode values describe the payload, not a second encoding. */
  unsigned index; assert(!ciuki_font_lookup(face, 0x2713, &index) && !index);
  ciuki_font_close(face);
}
static void symbol_document(HDC dc, HFONT original, const char *dir) {
  static const unsigned samples[] = {0x21, 0x22, 0x2a, 0x30, 0x43, 0x4a,
                                     0x6c, 0x6f, 0xef, 0xf0, 0xfb, 0xfc, 0xfd, 0xfe};
  HFONT symbols = font("Wingdings", -20, 400, 0, SYMBOL_CHARSET);
  SelectObject(dc, symbols);
  unsigned n = GetOutlineTextMetricsA(dc, 0, NULL); assert(n >= sizeof(OUTLINETEXTMETRICA));
  OUTLINETEXTMETRICA *otm = malloc(n); assert(otm);
  assert(GetOutlineTextMetricsA(dc, n, otm) == n);
  assert(otm->otmEMSquare == 2048 && otm->otmfsType == 0);
  /* Legacy design units rounded to pixels at a 20 px em. */
  assert(otm->otmptSubscriptSize.x == 13 && otm->otmptSubscriptSize.y == 14);
  assert(otm->otmptSubscriptOffset.x == 0 && otm->otmptSubscriptOffset.y == 3);
  assert(otm->otmptSuperscriptSize.x == 13 && otm->otmptSuperscriptSize.y == 14);
  assert(otm->otmptSuperscriptOffset.x == 0 && otm->otmptSuperscriptOffset.y == 10);
  assert(otm->otmsStrikeoutSize == 1 && otm->otmsStrikeoutPosition == 5);
  free(otm);
  TEXTMETRICA before, after; assert(GetTextMetricsA(dc, &before));
  for (unsigned size = 12; size <= 32; size += size == 12 ? 8 : 12) {
    HFONT sized = font("Wingdings", -(int)size, 400, 0, SYMBOL_CHARSET);
    SelectObject(dc, sized);
    for (unsigned i = 0; i < sizeof(samples) / sizeof(*samples); i++) {
      WCHAR c = (WCHAR)samples[i], pua = (WCHAR)(0xf000 + c); uint16_t id;
      assert(GetGlyphIndicesW(dc, &c, 1, &id, GGI_MARK_NONEXISTING_GLYPHS) == 1 && id != 0xffff);
      GLYPHMETRICS one_gm, two_gm, index_gm; DWORD one_n, two_n;
      uint8_t *one = outline(dc, c, &one_gm, &one_n), *two = outline(dc, pua, &two_gm, &two_n);
      assert(one_n == two_n && !memcmp(one, two, one_n) && !memcmp(&one_gm, &two_gm, sizeof(one_gm)));
      MAT2 identity = {{0, 1}, {0, 0}, {0, 0}, {0, 1}};
      assert(GetGlyphOutlineW(dc, id, GGO_GRAY8_BITMAP | GGO_GLYPH_INDEX,
                             &index_gm, 0, 0, &identity) == one_n);
      memset(two, 0, two_n);
      assert(GetGlyphOutlineW(dc, id, GGO_GRAY8_BITMAP | GGO_GLYPH_INDEX,
                             &index_gm, two_n, two, &identity) == one_n);
      assert(!memcmp(one, two, one_n) && !memcmp(&one_gm, &index_gm, sizeof(one_gm)));
      unsigned ink = 0; for (DWORD j = 0; j < one_n; j++) ink += !!one[j]; assert(ink > 2);
      char path[2048]; snprintf(path, sizeof(path), "%s/symbol-%02x-%u.bin", dir, c, size);
      FILE *out = fopen(path, "wb"); assert(out);
      assert(fwrite(one, 1, one_n, out) == one_n && !fclose(out));
      printf("SYMBOL_BITMAP %02x %u %u %u %u %d\n", c, size, one_n,
             one_gm.gmBlackBoxX, one_gm.gmBlackBoxY, one_gm.gmCellIncX);
      free(one); free(two);
    }
    SelectObject(dc, symbols); assert(DeleteObject(sized));
  }
  assert(GetTextMetricsA(dc, &after) && !memcmp(&before, &after, sizeof(before)));
  /* TextOut in document rows and a control-like navigation row. All glyphs
   * pass through production GDI/libfont; labels use the ordinary text face. */
  uint32_t pixels[384 * 224]; for (unsigned i = 0; i < 384 * 224; i++) pixels[i] = 0xffffff;
  struct w32_dib dib = test_dib(pixels, 384, 224, 32, 0, 1);
  HDC document = w32_gdi_surface_dc(&dib, (POINT){0, 0}, 0, 0); assert(document);
  HFONT text = font("Arial", -14, 400, 0, ANSI_CHARSET);
  SetTextColor(document, 0); SetBkMode(document, TRANSPARENT);
  SelectObject(document, text); assert(TextOutA(document, 12, 8, "Document checklist", 18));
  static const WCHAR checks[] = {0x6f, 0xfd, 0xfe, 0xfc};
  static const char *const labels[] = {"Pending item", "Rejected item", "Completed item", "Approved"};
  for (unsigned row = 0; row < 4; row++) {
    SelectObject(document, symbols); assert(TextOutW(document, 16, 36 + row * 28, &checks[row], 1));
    SelectObject(document, text); assert(TextOutA(document, 48, 36 + row * 28, labels[row], (int)strlen(labels[row])));
  }
  WCHAR navigation[] = {0xef, 0xf0, 0xf1, 0xf2, 0x2a, 0x30, 0x22, 0x43};
  SelectObject(document, symbols); assert(TextOutW(document, 16, 164, navigation, 8));
  const char *caption = "Navigation and document pictograms";
  SelectObject(document, text); assert(TextOutA(document, 12, 200, caption, (int)strlen(caption)));
  unsigned ink = 0; for (unsigned i = 0; i < 384 * 224; i++) ink += pixels[i] != 0xffffff; assert(ink > 400);
  test_save(dir, "semantic-document", &dib);
  DeleteDC(document); assert(DeleteObject(text));
  SelectObject(dc, original); assert(DeleteObject(symbols));
}
static void symbol_strikeout(void) {
  /* A real Wingdings run with a blank cell between pictograms exposes the
   * bar independently of the outlines. Compare every pixel to the plain run:
   * at 20 px the legacy 102/530 stroke is 1 px, 5 px above the baseline. */
  static const WCHAR run[] = {0x6f, 0x20, 0xfc};
  uint32_t pixels[2][128 * 64] = {{0}};
  HFONT plain = font("Wingdings", -20, 400, 0, SYMBOL_CHARSET);
  LOGFONTA lf; assert(GetObjectA(plain, sizeof(lf), &lf) == sizeof(lf));
  lf.lfStrikeOut = TRUE;
  HFONT struck = CreateFontIndirectA(&lf); assert(struck);
  SIZE extent = {0};
  for (unsigned i = 0; i < 2; i++) {
    struct w32_dib dib = test_dib(pixels[i], 128, 64, 32, 0, 1);
    HDC dc = w32_gdi_surface_dc(&dib, (POINT){0, 0}, 0, 0); assert(dc);
    SelectObject(dc, i ? struck : plain);
    TEXTMETRICA tm; assert(GetTextMetricsA(dc, &tm) && !!tm.tmStruckOut == !!i);
    SetTextColor(dc, 0xffffff); SetBkMode(dc, TRANSPARENT); SetTextAlign(dc, TA_BASELINE);
    SIZE size; assert(GetTextExtentPoint32W(dc, run, 3, &size));
    if (!i) extent = size;
    else assert(size.cx == extent.cx && size.cy == extent.cy);
    assert(TextOutW(dc, 4, 40, run, 3));
    assert(DeleteDC(dc));
  }
  assert(extent.cx > 40 && extent.cx < 100);
  unsigned changed = 0;
  for (unsigned y = 0; y < 64; y++) {
    for (unsigned x = 0; x < 128; x++) {
      unsigned at = y * 128 + x;
      uint32_t expected = pixels[0][at];
      if (y == 35 && x >= 4 && x < 4 + (unsigned)extent.cx) expected = 0xffffff;
      assert(pixels[1][at] == expected);
      changed += pixels[1][at] != pixels[0][at];
    }
  }
  assert(changed > 20);
  assert(DeleteObject(plain) && DeleteObject(struck));
  puts("PASS Wingdings legacy outline metrics, installable embedding and strikeout rendering");
}
#include "cxrtstnw.h"
int main(int argc, char **argv) {
  assert(argc == 2); native(argv[1]); native_symbols(argv[1]);
  char system[1024], path[2048];
  snprintf(system, sizeof(system), "%s/system", argv[1]);
  snprintf(install, sizeof(install), "%s/installed", argv[1]);
  assert(w32_gdi_font_store(system, system, install, install));
  assert(w32_gdi_set_face_backend(w32_gdi_native_backend()));
  uint32_t pixels[128 * 64] = {0}; struct w32_dib dib = test_dib(pixels, 128, 64, 32, 0, 1);
  HDC dc = w32_gdi_surface_dc(&dib, (POINT){0, 0}, 0, 0); assert(dc);
  HFONT original = (HFONT)GetCurrentObject(dc, 6); assert(original);
  chain("LiberationSerif-Regular.ttf,Liberation Serif", "DejaVuSans.ttf,DejaVu Sans");
  HFONT first = font("Arial", -16, 400, 0, ANSI_CHARSET); assert(SelectObject(dc, first));
  WCHAR alpha = 0x3b1; uint16_t index;
  assert(GetGlyphIndicesW(dc, &alpha, 1, &index, GGI_MARK_NONEXISTING_GLYPHS) == 1 && index == 0xffff);
  TEXTMETRICA before, after; assert(GetTextMetricsA(dc, &before));
  GLYPHMETRICS first_gm, second_gm, direct_gm, missing_gm; DWORD first_n, second_n, direct_n;
  MAT2 identity = {{0, 1}, {0, 0}, {0, 0}, {0, 1}};
  assert(GetGlyphOutlineW(dc, 0, GGO_METRICS | GGO_GLYPH_INDEX, &missing_gm, 0, 0, &identity) != GDI_ERROR);
  uint8_t *first_ink = outline(dc, alpha, &first_gm, &first_n);
  assert(first_gm.gmCellIncX == missing_gm.gmCellIncX);
  SetTextColor(dc, 0xffffff); SetBkMode(dc, TRANSPARENT);
  assert(TextOutW(dc, 2, 2, &alpha, 1));
  unsigned ink = 0; for (unsigned i = 0; i < 128 * 64; i++) ink += !!pixels[i]; assert(ink > 10);
  assert(GetTextMetricsA(dc, &after) && !memcmp(&before, &after, sizeof(before)));
  HFONT direct = font("Liberation Serif", -16, 400, 0, ANSI_CHARSET); SelectObject(dc, direct);
  uint8_t *direct_ink = outline(dc, alpha, &direct_gm, &direct_n);
  assert(first_n == direct_n && !memcmp(first_ink, direct_ink, direct_n)); free(direct_ink);
  chain("DejaVuSans.ttf,DejaVu Sans", "LiberationSerif-Regular.ttf,Liberation Serif");
  HFONT second = font("Arial", -16, 400, 0, ANSI_CHARSET); SelectObject(dc, second);
  uint8_t *second_ink = outline(dc, alpha, &second_gm, &second_n);
  assert(first_n != second_n || memcmp(first_ink, second_ink, first_n));
  assert(second_gm.gmCellIncX == missing_gm.gmCellIncX);
  free(first_ink); free(second_ink);
  SelectObject(dc, original); DeleteObject(first); DeleteObject(second); DeleteObject(direct);
  /* which 2: fx-bc-acc1 FT-6, the OFL Webdings replacement (N4384 annex mapping, symbol charset). */
  for (unsigned which = 0; which < 3; which++) {
    HFONT sym = font(which == 2 ? "Webdings" : which ? "Wingdings" : "Symbol", -20, 400, 0, SYMBOL_CHARSET); SelectObject(dc, sym);
    assert(GetTextCharset(dc) == SYMBOL_CHARSET);
    if (which == 2) { char face[LF_FACESIZE]; assert(GetTextFaceA(dc, sizeof(face), face) && !strcmp(face, "Webdings")); }
    unsigned supported = 0;
    for (unsigned c = 0; c <= 0xff; c++) {
      WCHAR pair[2] = {(WCHAR)c, (WCHAR)(0xf000 + c)}; uint16_t mapped[2];
      assert(GetGlyphIndicesW(dc, pair, 2, mapped, 1) == 2 && mapped[0] == mapped[1]);
      int expected = which == 2 ? !!webdings_unicode[c] : which ? !!wingdings_unicode[c] :
          ((c >= 0x20 && c <= 0x7e) || (c >= 0xa1 && c <= 0xfe));
      assert((mapped[0] != 0xffff) == expected);
      supported += expected;
      char byte = (char)c; uint16_t ansi;
      assert(GetGlyphIndicesA(dc, &byte, 1, &ansi, 1) == 1 && ansi == mapped[0]);
      if (!expected) {
        assert(GetGlyphIndicesW(dc, pair, 2, mapped, 0) == 2 && !mapped[0] && !mapped[1]);
      }
    }
    assert(supported == (which == 2 ? 223u : which ? 222u : 189u));
    WCHAR absent = 0x3b1;
    assert(GetGlyphIndicesW(dc, &absent, 1, &index, 1) == 1 && index == 0xffff);
    WCHAR codes[] = {which ? 0x6c : 0x41, which ? 0xf06c : 0xf041}; uint16_t ids[2];
    assert(GetGlyphIndicesW(dc, codes, 2, ids, 1) == 2 && ids[0] != 0xffff && ids[0] == ids[1]);
    char byte = (char)codes[0]; assert(GetGlyphIndicesA(dc, &byte, 1, &index, 1) == 1 && index == ids[0]);
    uint8_t *one = outline(dc, codes[0], &first_gm, &first_n), *two = outline(dc, codes[1], &second_gm, &second_n);
    assert(first_n == second_n && !memcmp(one, two, first_n)); free(one); free(two);
    assert(TextOutW(dc, 40, 2, codes, 2));
    SelectObject(dc, original); assert(DeleteObject(sym));
  }
  symbol_document(dc, original, argv[1]);
  symbol_strikeout();
  /* Discovered before any AddFontResource call: real Fixedsys beats the alias. */
  HFONT found = font("Fixedsys", -7, 400, 0, ANSI_CHARSET); SelectObject(dc, found);
  assert(GetTextMetricsA(dc, &after) && after.tmHeight == 8 && !(after.tmPitchAndFamily & TMPF_TRUETYPE));
  SelectObject(dc, original); DeleteObject(found);
  HFONT extreme = font("Fixedsys", INT32_MIN, 400, 0, ANSI_CHARSET);
  SelectObject(dc, extreme); assert(GetTextMetricsA(dc, &after) && after.tmHeight == 8);
  SelectObject(dc, original); DeleteObject(extreme);
  snprintf(path, sizeof(path), "%s/external/one.fnt", argv[1]); assert(AddFontResourceA(path) == 1);
  HFONT raster = font("MS Sans Serif", -7, 400, 0, ANSI_CHARSET); SelectObject(dc, raster);
  assert(GetTextMetricsA(dc, &after) && after.tmHeight == 8 && after.tmAscent == 6 && after.tmInternalLeading == 1);
  WCHAR a_code = 'A';
  assert(GetGlyphIndicesW(dc, &a_code, 1, &index, 1) == 1 && index == 65);
  first_ink = outline(dc, 'A', &first_gm, &first_n);
  assert(first_gm.gmBlackBoxX == 3 && first_gm.gmBlackBoxY == 8 && first_gm.gmCellIncX == 3);
  for (unsigned y = 0; y < 8; y++) for (unsigned x = 0; x < 3; x++)
    assert(first_ink[y * 4 + x] == (x == 0 || y == 0 ? 64 : 0));
  free(first_ink);
  HFONT bold = font("MS Sans Serif", -7, 700, 0, ANSI_CHARSET); SelectObject(dc, bold);
  first_ink = outline(dc, 'A', &first_gm, &first_n);
  assert(first_gm.gmBlackBoxX == 4 && first_gm.gmCellIncX == 4); free(first_ink);
  HFONT italic = font("MS Sans Serif", -7, 400, 1, ANSI_CHARSET); SelectObject(dc, italic);
  first_ink = outline(dc, 'A', &first_gm, &first_n); assert(first_gm.gmBlackBoxX > 3); free(first_ink);
  assert(RemoveFontResourceA(path)); /* Deferred while realized. */
  assert(AddFontResourceA(path) == 1); /* Re-adding cancels deferred removal. */
  assert(RemoveFontResourceA(path));
  SelectObject(dc, original); DeleteObject(raster); DeleteObject(bold); DeleteObject(italic);
  snprintf(path, sizeof(path), "%s/external/two.fon", argv[1]); assert(AddFontResourceA(path) == 2);
  for (int height = 8; height <= 12; height += 4) {
    HFONT f = font("RasterTest", height, 400, 0, ANSI_CHARSET); SelectObject(dc, f);
    assert(GetTextMetricsA(dc, &after) && after.tmHeight == height);
    first_ink = outline(dc, 'A', &first_gm, &first_n);
    unsigned width = height == 12 ? 9 : 3, stride = (width + 3) & ~3u;
    assert(first_gm.gmBlackBoxY == (unsigned)height && first_gm.gmBlackBoxX == width);
    for (unsigned y = 0; y < (unsigned)height; y++) for (unsigned x = 0; x < width; x++)
      assert(first_ink[y * stride + x] == (x == 0 || y == 0 ? 64 : 0));
    free(first_ink);
    SelectObject(dc, original); DeleteObject(f);
  }
  assert(RemoveFontResourceA(path));
  snprintf(path, sizeof(path), "%s/external/bad.fnt", argv[1]); assert(!AddFontResourceA(path) && last_error == 13);
  snprintf(path, sizeof(path), "%s/external/bad.fon", argv[1]); assert(!AddFontResourceA(path) && last_error == 13);
  struct w32_gdi_font_stats stats; w32_gdi_font_statistics(&stats); assert(stats.total_peak <= stats.budget);
  printf("FONT_FALLBACK_STATS total_peak=%u budget=%u glyph_peak=%u\n", stats.total_peak, stats.budget, stats.glyph_peak);
  DeleteDC(dc); test_cxrt_fonts(argv[1]); test_reset();
  puts("PASS fallback native GDI symbols raster order cleanup");
  fflush(stdout);
  return 0;
}
