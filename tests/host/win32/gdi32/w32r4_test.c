/* fx-gap61 w32r4: the Windows 98 GDI32 exports ported from Wine 10.0
 * (sdk/win32/gdi32/w32r4.c, metafile.c, upper.c), checked against the
 * behaviour Wine 10.0's conformance tests require (dlls/gdi32/tests/font.c
 * GetCharABCWidthsFloatW, GetKerningPairsW, GetCharacterPlacementA;
 * icm.c SetICMMode, EnumICMProfilesA/W; metafile.c EnumEnhMetaFile,
 * PlayEnhMetaFileRecord, GetEnhMetaFileDescription, palette entries) and
 * against their ANSI or Pt siblings. Before w32r4 these names were typed W21
 * stubs (FALSE/0, ERROR_CALL_NOT_IMPLEMENTED) and this program did not link.
 * argv[1]: the Liberation font directory; argv[2]: a scratch directory.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "support.h"
#include "../../../../sdk/win32/gdi32/native_font.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <unistd.h>

BOOL W32API CombineTransform(uint32_t *, const uint32_t *, const uint32_t *);
BOOL W32API GetCharWidthFloatW(HDC, unsigned, unsigned, float *);
BOOL W32API GetCharABCWidthsFloatW(HDC, unsigned, unsigned, float *);
DWORD W32API GetKerningPairsW(HDC, DWORD, KERNINGPAIR *);
unsigned W32API GetOutlineTextMetricsW(HDC, unsigned, void *);
int W32API AddFontResourceW(const WCHAR *);
BOOL W32API RemoveFontResourceW(const WCHAR *);
BOOL W32API CreateScalableFontResourceW(DWORD, const WCHAR *, const WCHAR *, const WCHAR *);
typedef struct {
  unsigned lStructSize;
  char *lpOutString;
  unsigned *lpOrder;
  int *lpDx, *lpCaretPos;
  char *lpClass;
  WCHAR *lpGlyphs;
  unsigned nGlyphs;
  int nMaxFit;
} GCPA;
typedef struct {
  unsigned lStructSize;
  WCHAR *lpOutString;
  unsigned *lpOrder;
  int *lpDx, *lpCaretPos;
  char *lpClass;
  WCHAR *lpGlyphs;
  unsigned nGlyphs;
  int nMaxFit;
} GCPW;
DWORD W32API GetCharacterPlacementA(HDC, const char *, int, int, GCPA *, DWORD);
DWORD W32API GetCharacterPlacementW(HDC, const WCHAR *, int, int, GCPW *, DWORD);
typedef struct {
  int x, y;
  unsigned n;
  const char *lpstr;
  unsigned uiFlags;
  RECT rcl;
  const int *pdx;
} PTA;
typedef struct {
  int x, y;
  unsigned n;
  const WCHAR *lpstr;
  unsigned uiFlags;
  RECT rcl;
  const int *pdx;
} PTW;
BOOL W32API PolyTextOutA(HDC, const PTA *, int);
BOOL W32API PolyTextOutW(HDC, const PTW *, int);
BOOL W32API GetRasterizerCaps(int16_t *, unsigned);
int W32API SetICMMode(HDC, int);
int W32API EnumICMProfilesA(HDC, int(W32API *)(char *, intptr_t), intptr_t);
int W32API EnumICMProfilesW(HDC, int(W32API *)(WCHAR *, intptr_t), intptr_t);
BOOL W32API GetICMProfileA(HDC, DWORD *, char *);
HBRUSH W32API CreateDIBPatternBrush(void *, unsigned);
DWORD W32API GdiGetBatchLimit(void);
HDC W32API CreateMetaFileA(const char *);
HGDIOBJ W32API CloseMetaFile(HDC);
DWORD W32API GetMetaFileBitsEx(HGDIOBJ, DWORD, void *);
HGDIOBJ W32API GetMetaFileA(const char *);
HGDIOBJ W32API GetMetaFileW(const WCHAR *);
BOOL W32API DeleteMetaFile(HGDIOBJ);
BOOL W32API PlayEnhMetaFile(HDC, HGDIOBJ, const RECT *);
HGDIOBJ W32API SetEnhMetaFileBits(DWORD, const uint8_t *);
BOOL W32API DeleteEnhMetaFile(HGDIOBJ);
DWORD W32API GetEnhMetaFileHeader(HGDIOBJ, DWORD, void *);
BOOL W32API EnumEnhMetaFile(HDC, HGDIOBJ, int(W32API *)(HDC, HGDIOBJ *, const void *, int, intptr_t),
                            void *, const RECT *);
BOOL W32API PlayEnhMetaFileRecord(HDC, HGDIOBJ *, const void *, unsigned);
unsigned W32API GetEnhMetaFileDescriptionA(HGDIOBJ, unsigned, char *);
unsigned W32API GetEnhMetaFileDescriptionW(HGDIOBJ, unsigned, WCHAR *);
unsigned W32API GetEnhMetaFilePaletteEntries(HGDIOBJ, unsigned, PALETTEENTRY *);
int W32API EnumFontsW(HDC, const WCHAR *, int(W32API *)(const LOGFONTW *, const TEXTMETRICW *, DWORD, intptr_t),
                      intptr_t);

/* HGLOBAL model for CreateDIBPatternBrush: a handle names one block. */
static void *global_block;
static int global_locks;
void *W32API GlobalLock(void *h) {
  if (h != (void *)0x6100)
    return 0;
  global_locks++;
  return global_block;
}
BOOL W32API GlobalUnlock(void *h) {
  assert(h == (void *)0x6100 && global_locks > 0);
  global_locks--;
  return global_locks != 0;
}

static uint32_t fbits(float f) {
  uint32_t v;
  memcpy(&v, &f, 4);
  return v;
}
static float bitsf(uint32_t v) {
  float f;
  memcpy(&f, &v, 4);
  return f;
}
/* x87 reference: Wine's expression in extended precision, stored to float. */
static uint32_t reference(float a, float b, float c, float d, const float *e) {
  long double r = (long double)a * b + (long double)c * d;
  if (e)
    r += *e;
  return fbits((float)r);
}
static uint32_t rng = 0x12345678u;
static uint32_t next(void) {
  rng ^= rng << 13;
  rng ^= rng >> 17;
  rng ^= rng << 5;
  return rng;
}
static void combine_transform(void) {
  const float scale[6] = {2, 0, 0, 3, 0, 0}, move[6] = {1, 0, 0, 1, 10, 20};
  uint32_t a[6], b[6], r[6];
  for (int i = 0; i < 6; i++)
    a[i] = fbits(scale[i]), b[i] = fbits(move[i]);
  assert(CombineTransform(r, a, b));
  const float sm[6] = {2, 0, 0, 3, 10, 20};
  for (int i = 0; i < 6; i++)
    assert(r[i] == fbits(sm[i]));
  assert(CombineTransform(r, b, a));
  const float ms[6] = {2, 0, 0, 3, 20, 60};
  for (int i = 0; i < 6; i++)
    assert(r[i] == fbits(ms[i]));
  /* 90 degree rotation twice is a half turn; the result may alias an operand. */
  const float rot[6] = {0, 1, -1, 0, 0, 0};
  for (int i = 0; i < 6; i++)
    r[i] = fbits(rot[i]);
  assert(CombineTransform(r, r, r));
  assert(bitsf(r[0]) == -1 && bitsf(r[1]) == 0 && bitsf(r[2]) == 0 && bitsf(r[3]) == -1);
  assert(!CombineTransform(0, a, b) && !CombineTransform(r, 0, b) && !CombineTransform(r, a, 0));
  /* Rounding against the x87 evaluation, including signed zeros, subnormals
   * and overflow to infinity. */
  unsigned checked = 0, mismatches = 0;
  for (unsigned n = 0; n < 400000; n++) {
    uint32_t x1[6], x2[6];
    for (int i = 0; i < 6; i++) {
      uint32_t v = next();
      unsigned kind = next() % 16;
      if (kind < 10) /* ordinary magnitudes */
        v = (v & 0x807fffffu) | ((uint32_t)(112 + next() % 32) << 23);
      else if (kind == 10)
        v &= 0x80000000u; /* signed zero */
      else if (kind == 11)
        v &= 0x807fffffu; /* subnormal */
      else if (kind == 12)
        v = (v & 0x807fffffu) | ((uint32_t)(240 + next() % 14) << 23); /* near overflow */
      else if (kind == 13)
        v = (v & 0x807fffffu) | ((uint32_t)(1 + next() % 20) << 23); /* near underflow */
      if ((v & 0x7f800000u) == 0x7f800000u)
        v &= ~0x00800000u;
      x1[i] = v;
      x2[i] = next();
      if ((x2[i] & 0x7f800000u) == 0x7f800000u)
        x2[i] ^= 0x00800000u;
    }
    assert(CombineTransform(r, x1, x2));
    float f1[6], f2[6];
    for (int i = 0; i < 6; i++)
      f1[i] = bitsf(x1[i]), f2[i] = bitsf(x2[i]);
    uint32_t e[6] = {reference(f1[0], f2[0], f1[1], f2[2], 0), reference(f1[0], f2[1], f1[1], f2[3], 0),
                     reference(f1[2], f2[0], f1[3], f2[2], 0), reference(f1[2], f2[1], f1[3], f2[3], 0),
                     reference(f1[4], f2[0], f1[5], f2[2], &f2[4]),
                     reference(f1[4], f2[1], f1[5], f2[3], &f2[5])};
    /* The x87 evaluation rounds the sum twice (64-bit significand, then
     * single); CombineTransform rounds the exact value once. Every term that
     * differs, and every 64th term, goes to the exact rational check of
     * test_gdi32.py ("XF a b c d [e] result"). */
    const uint32_t ops[6][5] = {{x1[0], x2[0], x1[1], x2[2], 0}, {x1[0], x2[1], x1[1], x2[3], 0},
                                {x1[2], x2[0], x1[3], x2[2], 0}, {x1[2], x2[1], x1[3], x2[3], 0},
                                {x1[4], x2[0], x1[5], x2[2], x2[4]}, {x1[4], x2[1], x1[5], x2[3], x2[5]}};
    for (int i = 0; i < 6; i++) {
      int nan = isnan(bitsf(e[i]));
      int differs = nan ? !isnan(bitsf(r[i])) : r[i] != e[i];
      if (differs) {
        assert(!nan && !isnan(bitsf(r[i])));
        uint32_t gap = r[i] > e[i] ? r[i] - e[i] : e[i] - r[i];
        assert(gap == 1 && (r[i] >> 31) == (e[i] >> 31)); /* one unit in the last place */
        mismatches++;
      }
      if ((differs || !(checked % 64)) && !nan)
        printf("XF %08x %08x %08x %08x %d %08x %08x\n", ops[i][0], ops[i][1], ops[i][2], ops[i][3], i >= 4,
               ops[i][4], r[i]);
      checked++;
    }
  }
  assert(mismatches * 10000 < checked);
  /* IEEE special values: inf * 0 and inf - inf are NaN, inf * x is inf. */
  const uint32_t inf = 0x7f800000u, zero = 0, one = 0x3f800000u;
  uint32_t s1[6] = {inf, zero, zero, one, 0, 0}, s2[6] = {zero, one, one, zero, 0, 0};
  assert(CombineTransform(r, s1, s2));
  assert(isnan(bitsf(r[0])) && r[1] == inf && r[2] == one && r[3] == 0);
  uint32_t s3[6] = {inf, inf, one, one, 0, 0}, s4[6] = {one, one, 0xbf800000u, one, inf, 0};
  assert(CombineTransform(r, s3, s4) && isnan(bitsf(r[0])) && r[1] == inf);
  puts("PASS w32r4 CombineTransform: products and sums against x87 evaluation");
  printf("TRACE w32r4 CombineTransform %u terms, %u differ from the x87 double rounding by one ulp\n", checked,
         mismatches);
}

static HDC surface(uint32_t *pixels, unsigned w, unsigned h, struct w32_dib *dib) {
  *dib = test_dib(pixels, w, h, 32, 0, 1);
  HDC dc = w32_gdi_surface_dc(dib, (POINT){0, 0}, 0, 0);
  assert(dc);
  return dc;
}
static int W32API count_faces(const LOGFONTA *lf, const TEXTMETRICA *tm, DWORD type, intptr_t data) {
  (void)tm, (void)type;
  char *names = (char *)data;
  size_t used = strlen(names);
  if (used + strlen(lf->lfFaceName) + 2 < 8192) {
    strcat(names, lf->lfFaceName);
    strcat(names, "|");
  }
  return 1;
}
static int W32API count_faces_w(const LOGFONTW *lf, const TEXTMETRICW *tm, DWORD type, intptr_t data) {
  (void)type;
  char *names = (char *)data;
  char face[LF_FACESIZE];
  unsigned i = 0;
  for (; lf->lfFaceName[i]; i++)
    face[i] = (char)lf->lfFaceName[i];
  face[i] = 0;
  assert(tm->tmHeight > 0);
  size_t used = strlen(names);
  if (used + strlen(face) + 2 < 8192) {
    strcat(names, face);
    strcat(names, "|");
  }
  return 1;
}
static int W32API stop_first(const LOGFONTW *lf, const TEXTMETRICW *tm, DWORD type, intptr_t data) {
  (void)lf, (void)tm, (void)type;
  ++*(int *)data;
  return 0;
}
static void fonts(const char *font_dir, const char *scratch) {
  /* The store opens "<Win32 dir>\\<file>" through CreateFileA, which the host
   * support maps to an absolute path: "<scratch>/w\\<file>" links to each face. */
  char win32_dir[1024], link_path[2048], target[2048];
  snprintf(win32_dir, sizeof(win32_dir), "%s/w", scratch);
  DIR *dir = opendir(font_dir);
  assert(dir);
  for (struct dirent *entry; (entry = readdir(dir));) {
    size_t len = strlen(entry->d_name);
    if (len < 5 || strcmp(entry->d_name + len - 4, ".ttf"))
      continue;
    snprintf(link_path, sizeof(link_path), "%s\\%s", win32_dir, entry->d_name);
    snprintf(target, sizeof(target), "%s/%s", font_dir, entry->d_name);
    unlink(link_path);
    assert(!symlink(target, link_path));
  }
  closedir(dir);
  assert(w32_gdi_font_store(win32_dir, font_dir, win32_dir, font_dir));
  assert(w32_gdi_set_face_backend(w32_gdi_native_backend()));
  static uint32_t pixels[2][200 * 60];
  struct w32_dib dib[2];
  HDC dc = surface(pixels[0], 200, 60, &dib[0]), other = surface(pixels[1], 200, 60, &dib[1]);
  HFONT font = CreateFontA(-16, 0, 0, 0, 400, 0, 0, 0, ANSI_CHARSET, 0, 0, 0, 0, "Liberation Sans");
  assert(font && SelectObject(dc, font) && SelectObject(other, font));

  /* Wine font.c test_GetCharABCWidths: NULL DC and NULL buffer fail. */
  float wf[96], af[96], abcf[3 * 96];
  int wi[96];
  ABC abc[96];
  assert(!GetCharABCWidthsFloatW(0, 'a', 'a', abcf));
  assert(!GetCharABCWidthsFloatW(dc, 'a', 'a', 0));
  assert(!GetCharWidthFloatW(0, 'a', 'a', wf) && !GetCharWidthFloatW(dc, 'a', 'a', 0));
  assert(GetCharWidthFloatW(dc, 32, 127, wf) && GetCharWidthFloatA(dc, 32, 127, af));
  assert(GetCharWidth32W(dc, 32, 127, wi) && GetCharABCWidthsW(dc, 32, 127, abc));
  assert(GetCharABCWidthsFloatW(dc, 32, 127, abcf));
  for (int i = 0; i < 96; i++) {
    assert(wf[i] == af[i] && wf[i] == (float)wi[i] && wi[i] > 0);
    assert(abcf[3 * i] == (float)abc[i].abcA && abcf[3 * i + 1] == (float)abc[i].abcB &&
           abcf[3 * i + 2] == (float)abc[i].abcC);
    assert(abcf[3 * i] + abcf[3 * i + 1] + abcf[3 * i + 2] == wf[i]);
  }
  float euro_w, euro_a;
  assert(GetCharWidthFloatW(dc, 0x20ac, 0x20ac, &euro_w) && GetCharWidthFloatA(dc, 0x80, 0x80, &euro_a));
  assert(euro_w == euro_a && euro_w > 0);

  /* Wine font.c test_GetKerningPairs (Windows XP column): no buffer -> the
   * count, a zero count with a buffer -> 0, at most n pairs; Unicode pairs. */
  DWORD total = GetKerningPairsW(dc, 0, 0);
  assert(total == GetKerningPairsA(dc, 0, 0));
  KERNINGPAIR *kw = calloc(total + 1, sizeof(*kw)), *ka = calloc(total + 1, sizeof(*ka));
  assert(kw && ka);
  assert(GetKerningPairsW(dc, 0, kw) == 0 && GetKerningPairsW(dc, 100, 0) == total);
  assert(GetKerningPairsW(dc, total / 2, kw) == total / 2);
  assert(GetKerningPairsW(dc, total, kw) == total && GetKerningPairsA(dc, total, ka) == total);
  for (DWORD i = 0; i < total; i++) {
    assert(kw[i].iKernAmount == ka[i].iKernAmount);
    assert(kw[i].wFirst == (ka[i].wFirst < 0x80 ? ka[i].wFirst : kw[i].wFirst));
  }
  free(kw), free(ka);

  /* GetOutlineTextMetricsW: TEXTMETRICW, PANOSE and metrics of the ANSI call,
   * UTF-16 names at their offsets; a short buffer gets its first bytes. */
  unsigned na = GetOutlineTextMetricsA(dc, 0, 0), nw = GetOutlineTextMetricsW(dc, 0, 0);
  assert(na >= sizeof(OUTLINETEXTMETRICA) && nw == 216 + 2 * (na - 212));
  OUTLINETEXTMETRICA *oa = calloc(1, na);
  uint8_t *ow = calloc(1, nw), *partial = calloc(1, nw);
  assert(oa && ow && partial && GetOutlineTextMetricsA(dc, na, oa) == na && GetOutlineTextMetricsW(dc, nw, ow) == nw);
  TEXTMETRICW tmw;
  assert(GetTextMetricsW(dc, &tmw));
  uint32_t wsize;
  memcpy(&wsize, ow, 4);
  assert(wsize == nw && !memcmp(ow + 4, &tmw, sizeof(tmw)));
  assert(!memcmp(ow + 64, &oa->otmFiller, 11));
  assert(!memcmp(ow + 76, &oa->otmfsSelection, 212 - 16 - 72));
  for (int k = 0; k < 4; k++) {
    uint32_t wo, ao;
    memcpy(&wo, ow + 200 + 4 * k, 4);
    memcpy(&ao, (uint8_t *)oa + 196 + 4 * k, 4);
    const char *a = (const char *)oa + ao;
    const WCHAR *w = (const WCHAR *)(ow + wo);
    size_t len = strlen(a);
    assert(len && wo + 2 * (len + 1) <= nw);
    for (size_t i = 0; i <= len; i++)
      assert(w[i] == (uint8_t)a[i]);
  }
  memset(partial, 0xcc, nw);
  assert(GetOutlineTextMetricsW(dc, 100, partial) == 100 && !memcmp(partial, ow, 100) && partial[100] == 0xcc);
  free(oa), free(ow), free(partial);

  /* Wine font.c test_GetCharacterPlacement. */
  unsigned pos[20], order[20];
  WCHAR glyphs[20];
  int dx[20], wdx[20];
  char out[20];
  GCPA r;
  memset(&r, 0, sizeof(r));
  r.lStructSize = sizeof(r);
  r.lpCaretPos = (int *)pos;
  r.lpGlyphs = glyphs;
  r.lpDx = dx;
  r.lpOutString = out;
  r.lpOrder = order;
  r.nGlyphs = 20;
  pos[0] = (unsigned)-1;
  glyphs[0] = '!';
  DWORD size = GetCharacterPlacementA(dc, "Wine Test", 9, 0, &r, 0);
  assert(size && r.nGlyphs == 9 && glyphs[0] == 'W' && pos[0] == 0 && !memcmp(out, "Wine Test", 9));
  pos[0] = (unsigned)-1;
  glyphs[0] = '!';
  r.nGlyphs = 20;
  assert(!GetCharacterPlacementA(dc, "Wine Test", 0, 0, &r, 0));
  assert(r.nGlyphs == 20 && glyphs[0] == '!' && pos[0] == (unsigned)-1);
  assert(GetCharacterPlacementA(dc, "Wine Test", 9, 0, 0, 0) == size);
  assert(GetCharacterPlacementA(dc, "Wine Test", 9, 1024, 0, 2 /* GCP_REORDER */) == size);
  GCPW rw;
  memset(&rw, 0, sizeof(rw));
  rw.lStructSize = sizeof(rw);
  rw.lpDx = wdx;
  rw.nGlyphs = 20;
  const WCHAR wine[] = {'W', 'i', 'n', 'e', ' ', 'T', 'e', 's', 't'};
  assert(GetCharacterPlacementW(dc, wine, 9, 0, &rw, 0) == size && !memcmp(dx, wdx, 9 * sizeof(int)));
  r.nGlyphs = 20;
  assert(GetCharacterPlacementA(dc, "\x80\xe9", 2, 0, &r, 0) && r.nGlyphs == 2 && glyphs[0] == 0x20ac &&
         glyphs[1] == 0xe9 && (uint8_t)out[0] == 0x80 && (uint8_t)out[1] == 0xe9);

  /* PolyTextOutA/W: the pixels of the same ExtTextOut calls. */
  int spacing[5] = {9, 9, 9, 9, 9};
  PTA pa[2] = {{4, 4, 5, "Ciuki", 0, {0, 0, 0, 0}, 0}, {10, 30, 5, "woof!", 0, {0, 0, 0, 0}, spacing}};
  const WCHAR ciuki[] = {'C', 'i', 'u', 'k', 'i'}, woof[] = {'w', 'o', 'o', 'f', '!'};
  PTW pw[2] = {{4, 4, 5, ciuki, 0, {0, 0, 0, 0}, 0}, {10, 30, 5, woof, 0, {0, 0, 0, 0}, spacing}};
  SetTextColor(dc, RGB(255, 255, 255));
  SetTextColor(other, RGB(255, 255, 255));
  SetBkMode(dc, TRANSPARENT);
  SetBkMode(other, TRANSPARENT);
  assert(PolyTextOutA(dc, pa, 2));
  assert(ExtTextOutA(other, 4, 4, 0, 0, "Ciuki", 5, 0) && ExtTextOutA(other, 10, 30, 0, 0, "woof!", 5, spacing));
  assert(!memcmp(pixels[0], pixels[1], sizeof(pixels[0])));
  unsigned ink = 0;
  for (unsigned i = 0; i < 200 * 60; i++)
    ink += pixels[0][i] != 0;
  assert(ink > 50);
  memset(pixels, 0, sizeof(pixels));
  assert(PolyTextOutW(dc, pw, 2));
  assert(ExtTextOutW(other, 4, 4, 0, 0, ciuki, 5, 0) && ExtTextOutW(other, 10, 30, 0, 0, woof, 5, spacing));
  assert(!memcmp(pixels[0], pixels[1], sizeof(pixels[0])));
  assert(PolyTextOutA(dc, pa, 0) && !PolyTextOutA(0x7777, pa, 1) && !PolyTextOutW(0x7777, pw, 1));

  /* EnumFontsW: the faces of EnumFontsA, in Unicode; a zero answer stops. */
  char *names_a = calloc(1, 8192), *names_w = calloc(1, 8192);
  assert(names_a && names_w);
  int ra = EnumFontsA(dc, 0, count_faces, (intptr_t)names_a);
  int rw2 = EnumFontsW(dc, 0, count_faces_w, (intptr_t)names_w);
  assert(ra == rw2 && names_a[0] && !strcmp(names_a, names_w) && strstr(names_w, "Liberation Sans|"));
  names_a[0] = names_w[0] = 0;
  const WCHAR family[] = {'L', 'i', 'b', 'e', 'r', 'a', 't', 'i', 'o', 'n', ' ', 'S', 'a', 'n', 's', 0};
  EnumFontsA(dc, "Liberation Sans", count_faces, (intptr_t)names_a);
  EnumFontsW(dc, family, count_faces_w, (intptr_t)names_w);
  assert(names_a[0] && !strcmp(names_a, names_w));
  int calls = 0;
  assert(EnumFontsW(dc, 0, stop_first, (intptr_t)&calls) == 0 && calls == 1);
  free(names_a), free(names_w);

  /* Font resources: the Unicode calls answer as the ANSI calls. */
  const WCHAR file[] = {'L', 'i', 'b', 'e', 'r', 'a', 't', 'i', 'o', 'n', 'S', 'a', 'n', 's', '-', 'R', 'e', 'g', 'u',
                        'l', 'a', 'r', '.', 't', 't', 'f', 0};
  const WCHAR missing[] = {'n', 'o', 'n', 'e', '.', 't', 't', 'f', 0};
  int added_a = AddFontResourceA("LiberationSans-Regular.ttf"), added_w = AddFontResourceW(file);
  assert(added_a > 0 && added_w == added_a);
  assert(RemoveFontResourceW(file) == RemoveFontResourceA("LiberationSans-Regular.ttf"));
  assert(!AddFontResourceW(0) && !AddFontResourceW(missing) && !RemoveFontResourceW(missing));
  assert(!CreateScalableFontResourceW(0, 0, file, 0) && !CreateScalableFontResourceW(0, missing, 0, 0));

  /* Wine font.c / Windows: a TrueType rasterizer is present and enabled. */
  int16_t status[3] = {0, 0, -1};
  assert(GetRasterizerCaps(status, sizeof(status)) && status[0] == 6 && status[1] == 3 && status[2] == 0);
  assert(!GetRasterizerCaps(0, 6));
  SelectObject(dc, GetStockObject(13));
  SelectObject(other, GetStockObject(13));
  DeleteObject(font);
  DeleteDC(dc);
  DeleteDC(other);
  puts("PASS w32r4 fonts: float widths, kerning, outline metrics, placement, PolyTextOut, EnumFontsW, resources, rasterizer");
}

static int W32API profile_a(char *name, intptr_t data) {
  strcpy((char *)data, name);
  return 7;
}
static int W32API profile_w(WCHAR *name, intptr_t data) {
  char *out = (char *)data;
  unsigned i = 0;
  for (; name[i]; i++)
    out[i] = (char)name[i];
  out[i] = 0;
  return 9;
}
static void colour(void) {
  uint32_t pixels[16 * 16];
  struct w32_dib dib;
  HDC dc = surface(pixels, 16, 16, &dib);
  /* Wine icm.c test_SetICMMode and test_EnumICMProfilesA/W. */
  assert(!SetICMMode(0, 0) && !SetICMMode(dc, -1));
  assert(SetICMMode(dc, 3 /* ICM_QUERY */) == 1 /* ICM_OFF */);
  assert(SetICMMode(dc, 1) == 1 && !SetICMMode(dc, 2 /* ICM_ON: no colour transform */));
  assert(SetICMMode(dc, 3) == 1);
  char expected[300], got[300], gotw[300];
  DWORD size = sizeof(expected);
  assert(GetICMProfileA(dc, &size, expected));
  assert(EnumICMProfilesA(0, 0, 0) == -1 && EnumICMProfilesA(dc, 0, 0) == -1);
  assert(EnumICMProfilesW(0, 0, 0) == -1 && EnumICMProfilesW(dc, 0, 0) == -1);
  assert(EnumICMProfilesA(dc, profile_a, (intptr_t)got) == 7 && !strcmp(got, expected));
  assert(EnumICMProfilesW(dc, profile_w, (intptr_t)gotw) == 9 && !strcmp(gotw, expected));
  assert(EnumICMProfilesA(0, profile_a, (intptr_t)got) == -1);
  assert(GdiGetBatchLimit() == 1);

  /* CreateDIBPatternBrush: the packed DIB of a global memory object, the
   * same brush as CreateDIBPatternBrushPt; the block is unlocked again. */
  struct {
    BITMAPINFOHEADER h;
    uint32_t colours[2];
    uint32_t rows[8];
  } packed;
  memset(&packed, 0, sizeof(packed));
  packed.h.biSize = 40;
  packed.h.biWidth = 8;
  packed.h.biHeight = 8;
  packed.h.biPlanes = 1;
  packed.h.biBitCount = 1;
  packed.colours[0] = 0x000000;
  packed.colours[1] = 0x30c060;
  for (int y = 0; y < 8; y++)
    packed.rows[y] = (uint32_t)(0x81u >> (y & 1)) | (uint32_t)(y << 2);
  global_block = &packed;
  HBRUSH g = CreateDIBPatternBrush((void *)0x6100, 0), pt = CreateDIBPatternBrushPt(&packed, 0);
  assert(g && pt && !global_locks);
  assert(!CreateDIBPatternBrush((void *)0x6200, 0) && !CreateDIBPatternBrush(0, 0));
  uint32_t second[16 * 16];
  struct w32_dib dib2;
  HDC dc2 = surface(second, 16, 16, &dib2);
  memset(pixels, 0, sizeof(pixels));
  memset(second, 0, sizeof(second));
  RECT all = {0, 0, 16, 16};
  assert(FillRect(dc, &all, g) && FillRect(dc2, &all, pt));
  assert(!memcmp(pixels, second, sizeof(pixels)));
  unsigned lit = 0;
  for (int i = 0; i < 256; i++)
    lit += pixels[i] != 0;
  assert(lit > 0 && lit < 256);
  DeleteObject(g), DeleteObject(pt);
  DeleteDC(dc), DeleteDC(dc2);
  puts("PASS w32r4 colour management, batch limit and global DIB pattern brush");
}

/* fx-gap61 w32r4 round 2: SetMetaRgn/GetMetaRgn (Wine 10.0 dlls/gdi32/tests/clipping.c
 * test_GetRandomRgn sequence, plus pixels, SaveDC/RestoreDC and the clip reset). */
int W32API SetMetaRgn(HDC);
int W32API GetMetaRgn(HDC, HRGN);
int W32API GetRandomRgn(HDC, HRGN, int);
int W32API GetClipBox(HDC, RECT *);
int W32API SelectClipRgn(HDC, HRGN);
static int rgn_is(HRGN r, int l, int t, int rr, int b) {
  RECT box;
  return GetRgnBox(r, &box) != 0 && box.left == l && box.top == t && box.right == rr && box.bottom == b;
}
static unsigned painted(const uint32_t *pixels, unsigned n, RECT *box) {
  unsigned count = 0;
  *box = (RECT){1000, 1000, -1, -1};
  for (unsigned i = 0; i < n * n; i++)
    if (pixels[i]) {
      int x = (int)(i % n), y = (int)(i / n);
      count++;
      if (x < box->left) box->left = x;
      if (y < box->top) box->top = y;
      if (x + 1 > box->right) box->right = x + 1;
      if (y + 1 > box->bottom) box->bottom = y + 1;
    }
  return count;
}
static void meta_region(void) {
  static uint32_t pixels[100 * 100];
  struct w32_dib dib;
  HDC dc = surface(pixels, 100, 100, &dib);
  HRGN r = CreateRectRgn(0, 0, 0, 0);
  HBRUSH white = CreateSolidBrush(0xffffff);
  RECT all = {0, 0, 100, 100}, box;
  assert(GetRandomRgn(dc, r, 1) == 0 && GetRandomRgn(dc, r, 2) == 0 && GetRandomRgn(dc, r, 3) == 0);
  assert(GetMetaRgn(dc, r) == 0);
  assert(SetMetaRgn(dc) == 0 /* ERROR: no meta region */ && GetMetaRgn(dc, r) == 0);
  IntersectClipRect(dc, 20, 20, 80, 80);
  assert(GetRandomRgn(dc, r, 1) == 1 && rgn_is(r, 20, 20, 80, 80));
  assert(GetRandomRgn(dc, r, 2) == 0);
  assert(GetRandomRgn(dc, r, 3) == 1 && rgn_is(r, 20, 20, 80, 80));
  assert(SetMetaRgn(dc) == SIMPLEREGION); /* the clip moves to the meta region */
  assert(GetRandomRgn(dc, r, 1) == 0);
  assert(GetMetaRgn(dc, r) == 1 && rgn_is(r, 20, 20, 80, 80));
  assert(GetRandomRgn(dc, r, 3) == 1 && rgn_is(r, 20, 20, 80, 80));
  IntersectClipRect(dc, 10, 30, 70, 90); /* a new clip, the meta region stays */
  assert(GetRandomRgn(dc, r, 1) == 1 && rgn_is(r, 10, 30, 70, 90));
  assert(GetMetaRgn(dc, r) == 1 && rgn_is(r, 20, 20, 80, 80));
  assert(GetRandomRgn(dc, r, 3) == 1 && rgn_is(r, 20, 30, 70, 80));
  assert(GetClipBox(dc, &box) == SIMPLEREGION && box.left == 20 && box.top == 30 && box.right == 70 && box.bottom == 80);
  memset(pixels, 0, sizeof(pixels));
  assert(FillRect(dc, &all, white));
  assert(painted(pixels, 100, &box) == 50 * 50 && box.left == 20 && box.top == 30 && box.right == 70 && box.bottom == 80);
  /* SelectClipRgn(NULL) resets the clip region only; the meta region still clips. */
  assert(SelectClipRgn(dc, 0) != 0 && GetRandomRgn(dc, r, 1) == 0 && GetMetaRgn(dc, r) == 1);
  memset(pixels, 0, sizeof(pixels));
  assert(FillRect(dc, &all, white));
  assert(painted(pixels, 100, &box) == 60 * 60 && box.left == 20 && box.top == 20 && box.right == 80 && box.bottom == 80);
  /* A second SetMetaRgn intersects; SaveDC/RestoreDC keep the meta region. */
  int level = SaveDC(dc);
  assert(level);
  IntersectClipRect(dc, 50, 0, 100, 100);
  assert(SetMetaRgn(dc) == SIMPLEREGION && GetMetaRgn(dc, r) == 1 && rgn_is(r, 50, 20, 80, 80));
  assert(RestoreDC(dc, level) && GetMetaRgn(dc, r) == 1 && rgn_is(r, 20, 20, 80, 80));
  assert(GetRandomRgn(dc, r, 1) == 0);
  assert(SetMetaRgn(0) == 0 && GetMetaRgn(0, r) == -1);
  DeleteObject(r), DeleteObject(white);
  DeleteDC(dc);
  puts("PASS w32r4 meta region: SetMetaRgn, GetMetaRgn, GetRandomRgn 1/2/3, clipping, SaveDC/RestoreDC");
}

static void spit(const char *path, const void *p, size_t n) {
  FILE *f = fopen(path, "wb");
  assert(f && fwrite(p, 1, n, f) == n);
  fclose(f);
}
struct walk {
  HGDIOBJ meta;
  unsigned records, stop_at, handles;
  DWORD first, last;
  int play;
};
static int W32API walker(HDC dc, HGDIOBJ *table, const void *record, int handles, intptr_t data) {
  struct walk *w = (struct walk *)data;
  DWORD type;
  memcpy(&type, record, 4);
  assert(table[0] == w->meta);
  w->handles = (unsigned)handles;
  if (!w->records)
    w->first = type;
  w->last = type;
  w->records++;
  if (w->play)
    assert(PlayEnhMetaFileRecord(dc, table, record, (unsigned)handles));
  return w->records != w->stop_at;
}
static void metafiles(const char *scratch) {
  /* GetMetaFileA/W: a Windows metafile file becomes a memory metafile. */
  HDC rec = CreateMetaFileA(0);
  assert(rec && Rectangle(rec, 1, 2, 30, 40) && MoveToEx(rec, 3, 3, 0) && LineTo(rec, 20, 9));
  HGDIOBJ wmf = CloseMetaFile(rec);
  assert(wmf);
  DWORD n = GetMetaFileBitsEx(wmf, 0, 0);
  uint8_t *bits = malloc(n);
  assert(bits && GetMetaFileBitsEx(wmf, n, bits) == n);
  char path[1024];
  snprintf(path, sizeof(path), "%s/w32r4.wmf", scratch);
  bits[0] = 2; /* METAFILE_DISK */
  spit(path, bits, n);
  bits[0] = 1;
  HGDIOBJ loaded = GetMetaFileA(path);
  assert(loaded && GetMetaFileBitsEx(loaded, 0, 0) == n);
  uint8_t *again = malloc(n);
  assert(again && GetMetaFileBitsEx(loaded, n, again) == n && !memcmp(again, bits, n));
  WCHAR wide[1024];
  unsigned i = 0;
  for (; path[i]; i++)
    wide[i] = (uint8_t)path[i];
  wide[i] = 0;
  HGDIOBJ loaded_w = GetMetaFileW(wide);
  assert(loaded_w && GetMetaFileBitsEx(loaded_w, n, again) == n && !memcmp(again, bits, n));
  assert(!GetMetaFileA(0) && !GetMetaFileW(0));
  snprintf(path, sizeof(path), "%s/w32r4-missing.wmf", scratch);
  assert(!GetMetaFileA(path));
  /* A placeable (Aldus) header is not a METAHEADER. */
  uint8_t *aldus = calloc(1, n + 22);
  assert(aldus);
  uint32_t key = 0x9ac6cdd7u;
  memcpy(aldus, &key, 4);
  memcpy(aldus + 22, bits, n);
  snprintf(path, sizeof(path), "%s/w32r4-aldus.wmf", scratch);
  spit(path, aldus, n + 22);
  assert(!GetMetaFileA(path));
  free(aldus), free(again), free(bits);
  DeleteMetaFile(wmf), DeleteMetaFile(loaded), DeleteMetaFile(loaded_w);

  /* An enhanced metafile with a description, objects and drawing. */
  RECT frame = {0, 0, 2000, 1000};
  HDC emf_dc = CreateEnhMetaFileA(0, 0, &frame, "CiukiOS\0w32r4 test\0");
  assert(emf_dc);
  HPEN pen = CreatePen(0, 1, RGB(255, 0, 0));
  HBRUSH brush = CreateSolidBrush(RGB(0, 0, 255));
  SelectObject(emf_dc, pen);
  SelectObject(emf_dc, brush);
  assert(Rectangle(emf_dc, 2, 2, 40, 20) && MoveToEx(emf_dc, 0, 30, 0) && LineTo(emf_dc, 60, 5));
  HGDIOBJ emf = CloseEnhMetaFile(emf_dc);
  DeleteObject(pen), DeleteObject(brush);
  assert(emf);
  /* Wine enhmetafile.c GetEnhMetaFileDescriptionA/W. */
  const char text[] = "CiukiOS\0w32r4 test\0";
  unsigned chars = GetEnhMetaFileDescriptionW(emf, 0, 0);
  assert(chars == sizeof(text));
  WCHAR dw[64];
  char da[64];
  assert(GetEnhMetaFileDescriptionW(emf, 64, dw) == chars && GetEnhMetaFileDescriptionA(emf, 0, 0) == chars);
  assert(GetEnhMetaFileDescriptionA(emf, 64, da) == chars && !memcmp(da, text, chars));
  for (unsigned k = 0; k < chars; k++)
    assert(dw[k] == (uint8_t)text[k]);
  assert(GetEnhMetaFileDescriptionA(emf, 4, da) == 4 && GetEnhMetaFileDescriptionW(emf, 3, dw) == 3);
  assert(GetEnhMetaFilePaletteEntries(emf, 0, 0) == 0);

  /* Wine metafile.c test_EnumEnhMetaFile: every record (header to EOF),
   * table slot 0 is the metafile, a zero answer stops with FALSE; records
   * played through PlayEnhMetaFileRecord draw what PlayEnhMetaFile draws. */
  uint8_t header[88];
  assert(GetEnhMetaFileHeader(emf, sizeof(header), header) == 88);
  DWORD records, handle_count = 0;
  memcpy(&records, header + 52, 4);
  memcpy(&handle_count, header + 56, 2);
  struct walk w = {.meta = emf};
  RECT target = {0, 0, 64, 32};
  assert(EnumEnhMetaFile(0, emf, walker, &w, 0));
  assert(w.records == records && w.first == 1 && w.last == 14 && w.handles == (handle_count ? handle_count : 1));
  memset(&w, 0, sizeof(w));
  w.meta = emf;
  w.stop_at = 2;
  assert(!EnumEnhMetaFile(0, emf, walker, &w, 0) && w.records == 2);
  uint32_t a[64 * 32], b[64 * 32];
  struct w32_dib da_dib, db_dib;
  HDC pa = surface(a, 64, 32, &da_dib), pb = surface(b, 64, 32, &db_dib);
  memset(a, 0, sizeof(a));
  memset(b, 0, sizeof(b));
  assert(!EnumEnhMetaFile(pa, emf, walker, &w, 0)); /* a DC needs a rectangle */
  memset(&w, 0, sizeof(w));
  w.meta = emf;
  w.play = 1;
  HGDIOBJ before = GetCurrentObject(pa, 1);
  assert(EnumEnhMetaFile(pa, emf, walker, &w, &target) && w.records == records);
  assert(GetCurrentObject(pa, 1) == before);
  assert(PlayEnhMetaFile(pb, emf, &target));
  assert(!memcmp(a, b, sizeof(a)));
  unsigned drawn = 0;
  for (unsigned k = 0; k < 64 * 32; k++)
    drawn += a[k] != 0;
  assert(drawn > 30);
  assert(!PlayEnhMetaFileRecord(pa, 0, 0, 0));

  /* GetEnhMetaFilePaletteEntries: the EMR_EOF palette (Wine cbEnhPaletteCopy). */
  uint8_t built[88 + 28];
  memset(built, 0, sizeof(built));
  memcpy(built, header, 88);
  DWORD v;
  v = 88;
  memcpy(built + 4, &v, 4);
  v = sizeof(built);
  memcpy(built + 48, &v, 4);
  v = 2;
  memcpy(built + 52, &v, 4);
  memset(built + 60, 0, 8); /* no description */
  memcpy(built + 68, &v, 4); /* two palette entries */
  uint32_t eof[7] = {14, 28, 2, 16, 0x00112233u, 0x00445566u, 28};
  memcpy(built + 88, eof, sizeof(eof));
  HGDIOBJ pal = SetEnhMetaFileBits(sizeof(built), built);
  assert(pal);
  PALETTEENTRY entries[4];
  memset(entries, 0, sizeof(entries));
  assert(GetEnhMetaFilePaletteEntries(pal, 0, 0) == 2);
  assert(GetEnhMetaFilePaletteEntries(pal, 4, entries) == 2 && !memcmp(entries, eof + 4, 8));
  assert(GetEnhMetaFilePaletteEntries(pal, 1, entries) == 1);
  assert(GetEnhMetaFileDescriptionA(pal, 0, 0) == 0);
  DeleteEnhMetaFile(pal);
  DeleteEnhMetaFile(emf);
  DeleteDC(pa), DeleteDC(pb);
  puts("PASS w32r4 metafiles: GetMetaFile, EMF description and palette, EnumEnhMetaFile, PlayEnhMetaFileRecord");
}

/* fx-pointprint c35: an enhanced metafile references stock objects (EMR_SELECTOBJECT with ENHMETA_STOCK_OBJECT | the
 * GetStockObject index, [MS-EMF] 2.1.31 and 2.3.8.5; Wine 10.0 dlls/gdi32/emfdc.c emfdc_select_brush/_pen/_font): no
 * creation record and no handle-table entry; created objects still get creation records numbered from 1. A Windows
 * metafile has no stock reference: the recorder still creates the object. The EMF plays back with the stock objects. */
DWORD W32API GetEnhMetaFileBits(HGDIOBJ, DWORD, uint8_t *);
static void emf_stock_objects(void) {
  RECT frame = {0, 0, 1693, 846}; /* 64 x 32 pixels at 96 dpi, in .01 mm */
  HDC dc = CreateEnhMetaFileA(0, 0, &frame, 0);
  assert(dc);
  HPEN red = CreatePen(0, 1, RGB(255, 0, 0));
  SelectObject(dc, GetStockObject(2));  /* GRAY_BRUSH */
  SelectObject(dc, GetStockObject(8));  /* NULL_PEN */
  assert(Rectangle(dc, 0, 0, 64, 32));
  SelectObject(dc, red);
  SelectObject(dc, GetStockObject(7));  /* BLACK_PEN */
  SelectObject(dc, red);                /* the same created pen: no second creation */
  SelectObject(dc, GetStockObject(17)); /* DEFAULT_GUI_FONT */
  SelectObject(dc, GetStockObject(13)); /* SYSTEM_FONT */
  SelectObject(dc, GetStockObject(18)); /* DC_BRUSH */
  SelectObject(dc, GetStockObject(19)); /* DC_PEN */
  SelectObject(dc, GetStockObject(0));  /* WHITE_BRUSH */
  HGDIOBJ emf = CloseEnhMetaFile(dc);
  DeleteObject(red);
  assert(emf);
  DWORD n = GetEnhMetaFileBits(emf, 0, 0);
  uint8_t *bits = malloc(n);
  assert(bits && GetEnhMetaFileBits(emf, n, bits) == n);
  static const DWORD want[] = {0x80000002u, 0x80000008u, 1, 0x80000007u, 1, 0x80000011u, 0x8000000du, 0x80000012u,
                               0x80000013u, 0x80000000u};
  unsigned selects = 0, creates = 0, fonts = 0;
  for (DWORD at = 0; at + 8 <= n;) {
    DWORD type, size, index;
    memcpy(&type, bits + at, 4), memcpy(&size, bits + at + 4, 4);
    assert(size >= 8 && size % 4 == 0 && size <= n - at);
    if (type == 37) { /* EMR_SELECTOBJECT */
      memcpy(&index, bits + at + 8, 4);
      assert(selects < sizeof(want) / sizeof(want[0]) && index == want[selects]);
      selects++;
    }
    if (type == 38 || type == 39) { /* EMR_CREATEPEN (ihPen 1), no brush creation */
      memcpy(&index, bits + at + 8, 4);
      assert(type == 38 && index == 1);
      creates++;
    }
    fonts += type == 82; /* EMR_EXTCREATEFONTINDIRECTW */
    if (type == 14)
      break;
    at += size;
  }
  assert(selects == sizeof(want) / sizeof(want[0]) && creates == 1 && !fonts);
  /* Played back: the stock grey brush fills, the stock null pen draws no frame. */
  uint32_t px[64 * 32];
  struct w32_dib dib;
  HDC target = surface(px, 64, 32, &dib);
  memset(px, 0, sizeof(px));
  RECT all = {0, 0, 64, 32};
  assert(PlayEnhMetaFile(target, emf, &all));
  unsigned grey = 0;
  for (unsigned k = 0; k < 64 * 32; k++)
    grey += (px[k] & 0xffffffu) == 0x808080u;
  assert(grey >= 60 * 28 && (px[0] & 0xffffffu) == 0x808080u);
  DeleteDC(target);
  free(bits);
  DeleteEnhMetaFile(emf);
  /* A Windows metafile creates the stock object it selects ([MS-WMF] META_SELECTOBJECT takes an object-table index). */
  HDC rec = CreateMetaFileA(0);
  assert(rec);
  SelectObject(rec, GetStockObject(2));
  HGDIOBJ wmf = CloseMetaFile(rec);
  assert(wmf);
  n = GetMetaFileBitsEx(wmf, 0, 0);
  bits = malloc(n);
  assert(bits && GetMetaFileBitsEx(wmf, n, bits) == n);
  unsigned created = 0, selected = 0;
  for (DWORD at = 18; at + 6 <= n;) {
    DWORD words;
    uint16_t function;
    memcpy(&words, bits + at, 4), memcpy(&function, bits + at + 4, 2);
    if (!function)
      break;
    created += function == 0x02fc; /* META_CREATEBRUSHINDIRECT */
    selected += function == 0x012d;
    at += words * 2;
  }
  assert(created == 1 && selected == 1);
  free(bits);
  DeleteMetaFile(wmf);
  puts("PASS c35 EMF stock-object references");
}

/* fx-pointprint c36: SetDCBrushColor/SetDCPenColor in an enhanced metafile. The expected records are those of Wine's
 * EMF_DCBRUSH_BITS (dlls/gdi32/tests/metafile.c test_emf_DCBrush, the bytes a Windows GDI writes for this call sequence);
 * the sequence below is the test's own. */
static void emf_dc_colours(void) {
  RECT frame = {0, 0, 1693, 846};
  HDC dc = CreateEnhMetaFileA(0, 0, &frame, 0);
  assert(dc);
  assert(SelectObject(dc, GetStockObject(18)) && SelectObject(dc, GetStockObject(19)));
  assert(SetDCBrushColor(dc, RGB(0x55, 0x55, 0x55)) == RGB(255, 255, 255)); /* the DC's own colours: white, black */
  assert(SetDCPenColor(dc, RGB(0x33, 0x44, 0x55)) == 0);
  assert(Rectangle(dc, 10, 10, 20, 20));
  assert(SetDCBrushColor(dc, RGB(0x12, 0x34, 0x56)) == RGB(0x55, 0x55, 0x55));
  assert(GetDCBrushColor(dc) == RGB(0x12, 0x34, 0x56) && GetDCPenColor(dc) == RGB(0x33, 0x44, 0x55));
  HGDIOBJ emf = CloseEnhMetaFile(dc);
  assert(emf);
  DWORD n = GetEnhMetaFileBits(emf, 0, 0);
  uint8_t *bits = malloc(n);
  assert(bits && GetEnhMetaFileBits(emf, n, bits) == n);
  /* type, then the record's DWORD parameters */
  static const DWORD want[][6] = {
      {37, 0x80000012u},                    /* SELECTOBJECT DC_BRUSH */
      {37, 0x80000013u},                    /* SELECTOBJECT DC_PEN */
      {39, 1, 0, 0x555555u, 0},             /* CREATEBRUSHINDIRECT 1: BS_SOLID */
      {37, 1},                              /* SELECTOBJECT 1 */
      {38, 2, 0, 0, 0, 0x554433u},          /* CREATEPEN 2: PS_SOLID, width 0 */
      {37, 2},
      {43, 10, 10, 20, 20},                 /* RECTANGLE */
      {40, 1},                              /* DELETEOBJECT 1: the old brush, still selected */
      {39, 1, 0, 0x563412u, 0},             /* index 1 reused */
      {37, 1},
      {40, 1},                              /* CloseEnhMetaFile: the colour objects, brush first */
      {40, 2},
  };
  unsigned seen = 0;
  for (DWORD at = 0; at + 8 <= n;) {
    DWORD type, size;
    memcpy(&type, bits + at, 4), memcpy(&size, bits + at + 4, 4);
    assert(size >= 8 && size % 4 == 0 && size <= n - at);
    if (type == 14) { /* EMR_EOF */
      assert(seen == sizeof(want) / sizeof(want[0]));
      break;
    }
    if (type != 1 && type != 17 && type != 9 && type != 11 && type != 27 && type != 33 && type != 18) {
      assert(seen < sizeof(want) / sizeof(want[0]) && type == want[seen][0]);
      unsigned params = (size - 8) / 4;
      for (unsigned k = 0; k < params && k < 5; k++) {
        DWORD value;
        memcpy(&value, bits + at + 8 + 4 * k, 4);
        if (type == 43 && k >= 4)
          break;
        /* the rectangle's corner values are the recorder's own conversion: only the type is pinned for it */
        if (type != 43)
          assert(value == want[seen][1 + k]);
      }
      seen++;
    }
    at += size;
  }
  assert(seen == sizeof(want) / sizeof(want[0]));
  /* Played back: the first brush colour fills, the first pen colour outlines, the final selection leaves the second
   * brush's colour (never drawn with). */
  uint32_t px[64 * 32];
  struct w32_dib dib;
  HDC target = surface(px, 64, 32, &dib);
  memset(px, 0, sizeof(px));
  RECT all = {0, 0, 64, 32};
  assert(PlayEnhMetaFile(target, emf, &all));
  unsigned fill = 0, line = 0;
  for (unsigned k = 0; k < 64 * 32; k++) {
    fill += (px[k] & 0xffffffu) == 0x555555u;
    line += (px[k] & 0xffffffu) == 0x554433u || (px[k] & 0xffffffu) == 0x334455u;
  }
  assert(fill > 20 && line > 20);
  DeleteDC(target);
  free(bits);
  DeleteEnhMetaFile(emf);

  /* Nothing is recorded while another brush or pen is selected (Wine's GetCurrentObject test), and a created object
   * takes a free handle index after the colour objects are gone: a colour object, a deleted one, then a created pen. */
  dc = CreateEnhMetaFileA(0, 0, &frame, 0);
  assert(dc);
  assert(SetDCBrushColor(dc, RGB(1, 2, 3)) == RGB(255, 255, 255)); /* brush is WHITE_BRUSH: not recorded */
  SelectObject(dc, GetStockObject(18));
  SetDCBrushColor(dc, RGB(9, 9, 9));  /* creation 1 */
  SetDCBrushColor(dc, RGB(8, 8, 8));  /* delete 1, creation 1 again */
  HPEN red = CreatePen(0, 1, RGB(255, 0, 0));
  SelectObject(dc, red);              /* the first free index after the brush's: creation 2 */
  emf = CloseEnhMetaFile(dc);
  DeleteObject(red);
  assert(emf);
  n = GetEnhMetaFileBits(emf, 0, 0);
  bits = malloc(n);
  assert(bits && GetEnhMetaFileBits(emf, n, bits) == n);
  DWORD brushes = 0, pens = 0, deletes = 0, pen_index = 0;
  for (DWORD at = 0; at + 8 <= n;) {
    DWORD type, size;
    memcpy(&type, bits + at, 4), memcpy(&size, bits + at + 4, 4);
    brushes += type == 39;
    deletes += type == 40;
    if (type == 38) {
      pens++;
      memcpy(&pen_index, bits + at + 8, 4);
    }
    if (type == 14)
      break;
    at += size;
  }
  assert(brushes == 2 && deletes == 2 && pens == 1 && pen_index == 2);
  free(bits);
  DeleteEnhMetaFile(emf);

  /* A Windows metafile fails the calls (Wine's test_mf_DCBrush); the recorded stream stays free of colour objects. */
  HDC rec = CreateMetaFileA(0);
  assert(rec);
  SelectObject(rec, GetStockObject(18));
  assert(SetDCBrushColor(rec, RGB(0x55, 0x55, 0x55)) == CLR_INVALID);
  assert(SetDCPenColor(rec, RGB(0x33, 0x44, 0x55)) == CLR_INVALID);
  HGDIOBJ wmf = CloseMetaFile(rec);
  assert(wmf);
  n = GetMetaFileBitsEx(wmf, 0, 0);
  bits = malloc(n);
  assert(bits && GetMetaFileBitsEx(wmf, n, bits) == n);
  unsigned created = 0;
  for (DWORD at = 18; at + 6 <= n;) {
    DWORD words;
    uint16_t function;
    memcpy(&words, bits + at, 4), memcpy(&function, bits + at + 4, 2);
    if (!function)
      break;
    created += function == 0x02fc || function == 0x02fa;
    at += words * 2;
  }
  assert(created == 1); /* only the DC_BRUSH selection's own creation */
  free(bits);
  DeleteMetaFile(wmf);
  /* An ordinary DC keeps its DC colours. */
  uint32_t one[4];
  struct w32_dib odib;
  HDC plain = surface(one, 2, 2, &odib);
  assert(SetDCBrushColor(plain, RGB(4, 5, 6)) == RGB(255, 255, 255) && GetDCBrushColor(plain) == RGB(4, 5, 6));
  DeleteDC(plain);
  puts("PASS c36 SetDCBrushColor/SetDCPenColor in enhanced and Windows metafiles");
}

int main(int argc, char **argv) {
  assert(argc == 3);
  emf_stock_objects();
  emf_dc_colours();
  combine_transform();
  colour();
  meta_region();
  metafiles(argv[2]);
  fonts(argv[1], argv[2]);
  puts("PASS w32r4 GDI32");
  return 0;
}
