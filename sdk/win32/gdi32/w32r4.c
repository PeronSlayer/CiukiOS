/* fx-gap61 w32r4: Windows 98 GDI32 exports that were typed W21 stubs, ported
 * from Wine 10.0 (dlls/gdi32 and dlls/win32u; file and function cited at each
 * entry point) onto the CiukiOS scalar GDI. Wine computes CombineTransform in
 * floating point; this GDI is built without the x87 FPU (-mno-80387, audited
 * by scripts/win32/gdi32.py), so the IEEE single values are multiplied and
 * added here by their bits, in an extended format (62-bit significand with a
 * sticky bit), and rounded once to nearest-even, as the x87 evaluates Wine's
 * expression in extended precision before the store to FLOAT.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#if defined(_WIN32) && !defined(W32_HOST_MODEL)
__declspec(dllimport) void *W32API GlobalLock(void *);
__declspec(dllimport) BOOL W32API GlobalUnlock(void *);
#define W32R4_GLOBAL 1
#else
/* Host harnesses that do not model HGLOBAL leave these unresolved. */
extern void *W32API GlobalLock(void *) __attribute__((weak));
extern BOOL W32API GlobalUnlock(void *) __attribute__((weak));
#define W32R4_GLOBAL (GlobalLock && GlobalUnlock)
#endif
DWORD W32API GetCharacterPlacementW(HDC, const WCHAR *, int, int, void *, DWORD);
BOOL W32API GetICMProfileA(HDC, DWORD *, char *);
BOOL W32API GetICMProfileW(HDC, DWORD *, WCHAR *);
BOOL W32API CreateScalableFontResourceA(DWORD, const char *, const char *, const char *);
HBRUSH W32API CreateDIBPatternBrushPt(const void *, unsigned);

/* ---- IEEE single arithmetic without the FPU ------------------------------- */
/* value = m * 2^e with m normalised to bit 61 (two bits of carry headroom);
 * bit 0 is sticky. kind: 0 zero, 1 finite, 2 infinity, 3 NaN. */
struct xf {
  int kind, sign, e;
  uint64_t m;
};
#define XF_TOP 61
static void xf_normalise(struct xf *x) {
  if (!x->m) {
    x->kind = 0;
    x->sign = 0;
    return;
  }
  while (x->m >> (XF_TOP + 1)) {
    x->m = (x->m >> 1) | (x->m & 1);
    x->e++;
  }
  while (!(x->m >> XF_TOP)) {
    x->m <<= 1;
    x->e--;
  }
}
static struct xf xf_from(uint32_t bits) {
  struct xf x = {1, (int)(bits >> 31), 0, 0};
  unsigned exponent = (bits >> 23) & 255;
  uint32_t fraction = bits & 0x7fffffu;
  if (exponent == 255) {
    x.kind = fraction ? 3 : 2;
    return x;
  }
  if (!exponent && !fraction) {
    x.kind = 0;
    return x;
  }
  x.m = exponent ? fraction | 0x800000u : fraction;
  x.e = (exponent ? (int)exponent : 1) - 150;
  xf_normalise(&x);
  x.sign = (int)(bits >> 31);
  return x;
}
/* Product of two values that came from singles: each significand has at most
 * 24 significant bits, so their product (48 bits) is exact. */
static struct xf xf_mul(struct xf a, struct xf b) {
  struct xf r = {1, a.sign ^ b.sign, 0, 0};
  if (a.kind == 3 || b.kind == 3 || (a.kind == 2 && !b.kind) || (!a.kind && b.kind == 2)) {
    r.kind = 3;
    return r;
  }
  if (a.kind == 2 || b.kind == 2) {
    r.kind = 2;
    return r;
  }
  if (!a.kind || !b.kind) {
    r.kind = 0;
    return r;
  }
  r.m = (uint64_t)(uint32_t)(a.m >> (XF_TOP - 23)) * (uint32_t)(b.m >> (XF_TOP - 23));
  r.e = a.e + b.e + 2 * (XF_TOP - 23);
  xf_normalise(&r);
  r.sign = a.sign ^ b.sign;
  return r;
}
static struct xf xf_add(struct xf a, struct xf b) {
  if (a.kind == 3 || b.kind == 3 || (a.kind == 2 && b.kind == 2 && a.sign != b.sign)) {
    struct xf nan = {3, 0, 0, 0};
    return nan;
  }
  if (a.kind == 2)
    return a;
  if (b.kind == 2)
    return b;
  if (!a.kind)
    return b.kind ? b : (struct xf){0, a.sign & b.sign, 0, 0};
  if (!b.kind)
    return a;
  if (a.e < b.e || (a.e == b.e && a.m < b.m)) {
    struct xf t = a;
    a = b;
    b = t;
  }
  unsigned d = (unsigned)(a.e - b.e);
  uint64_t small = d > 63 ? (b.m != 0) : (b.m >> d) | ((b.m & ((1ULL << d) - 1)) != 0);
  struct xf r = {1, a.sign, a.e, a.sign == b.sign ? a.m + small : a.m - small};
  xf_normalise(&r);
  return r;
}
/* Round to nearest, ties to even, with gradual underflow and overflow to
 * infinity (IEEE 754 binary32). */
static uint32_t xf_bits(struct xf x) {
  uint32_t sign = (uint32_t)x.sign << 31;
  if (x.kind == 3)
    return 0x7fc00000u;
  if (x.kind == 2)
    return sign | 0x7f800000u;
  if (!x.kind)
    return sign;
  int exponent = x.e + XF_TOP + 127; /* biased exponent of bit 61 */
  unsigned shift = XF_TOP - 23;      /* bits dropped below the 24-bit significand */
  if (exponent <= 0) {
    /* Bit 61 is worth 2^(-126-extra); below half the smallest subnormal
     * (extra > 24) the value rounds to zero. At extra == 24 shift is 62. */
    unsigned extra = (unsigned)(1 - exponent);
    if (extra > 24)
      return sign;
    shift += extra;
    exponent = 0;
  }
  uint64_t kept = x.m >> shift, rest = x.m & ((1ULL << shift) - 1), half = 1ULL << (shift - 1);
  if (rest > half || (rest == half && (kept & 1)))
    kept++;
  if (!exponent) {
    /* Subnormal: kept holds the 23-bit fraction; a carry into bit 23 is
     * the smallest normal number, which the same encoding expresses. */
    return sign | (uint32_t)kept;
  }
  if (kept >> 24) {
    kept >>= 1;
    exponent++;
  }
  if (exponent >= 255)
    return sign | 0x7f800000u;
  return sign | (uint32_t)exponent << 23 | ((uint32_t)kept & 0x7fffffu);
}
/* a*b + c*d (+ e): Wine's CombineTransform terms. */
static uint32_t xf_term(uint32_t a, uint32_t b, uint32_t c, uint32_t d, const uint32_t *e) {
  struct xf r = xf_add(xf_mul(xf_from(a), xf_from(b)), xf_mul(xf_from(c), xf_from(d)));
  if (e)
    r = xf_add(r, xf_from(*e));
  return xf_bits(r);
}
/* Wine 10.0 dlls/gdi32/objects.c CombineTransform: result = xform1 * xform2,
 * through a temporary (the result may alias either operand). XFORM is
 * eM11, eM12, eM21, eM22, eDx, eDy. */
BOOL W32API CombineTransform(uint32_t *result, const uint32_t *x1, const uint32_t *x2) {
  if (!result || !x1 || !x2)
    return 0;
  uint32_t t[6];
  t[0] = xf_term(x1[0], x2[0], x1[1], x2[2], 0);
  t[1] = xf_term(x1[0], x2[1], x1[1], x2[3], 0);
  t[2] = xf_term(x1[2], x2[0], x1[3], x2[2], 0);
  t[3] = xf_term(x1[2], x2[1], x1[3], x2[3], 0);
  t[4] = xf_term(x1[4], x2[0], x1[5], x2[2], &x2[4]);
  t[5] = xf_term(x1[4], x2[1], x1[5], x2[3], &x2[5]);
  for (int i = 0; i < 6; i++)
    result[i] = t[i];
  return 1;
}

/* ---- Unicode font measurement ------------------------------------------- */
/* An integer as IEEE single (exact for |n| < 2^24), as utilities.c. */
static uint32_t integer_bits(int64_t n) {
  struct xf x = {n ? 1 : 0, n < 0, 0, n < 0 ? (uint64_t)-n : (uint64_t)n};
  if (x.kind)
    xf_normalise(&x);
  return xf_bits(x);
}
/* Wine 10.0 dlls/gdi32/text.c GetCharWidthFloatW -> win32u NtGdiGetCharWidthW
 * (float buffer): the Unicode widths of the selected font as FLOAT. */
BOOL W32API GetCharWidthFloatW(HDC h, unsigned first, unsigned last, uint32_t *out) {
  if (!out || last < first || last - first > 65535)
    return 0;
  DWORD n = last - first + 1;
  int *width = gdi_alloc(n * sizeof(int));
  if (!width)
    return 0;
  BOOL ok = GetCharWidth32W(h, first, last, width);
  for (DWORD i = 0; ok && i < n; i++)
    out[i] = integer_bits(width[i]);
  gdi_free(width, n * sizeof(int));
  return ok;
}
/* Wine 10.0 dlls/gdi32/text.c GetCharABCWidthsFloatW -> win32u
 * NtGdiGetCharABCWidthsW (ABCFLOAT buffer). */
BOOL W32API GetCharABCWidthsFloatW(HDC h, unsigned first, unsigned last, uint32_t *out) {
  if (!out || last < first || last - first > 65535)
    return 0;
  DWORD n = last - first + 1;
  ABC *abc = gdi_alloc(n * sizeof(ABC));
  if (!abc)
    return 0;
  BOOL ok = GetCharABCWidthsW(h, first, last, abc);
  for (DWORD i = 0; ok && i < n; i++) {
    out[i * 3] = integer_bits(abc[i].abcA);
    out[i * 3 + 1] = integer_bits(abc[i].abcB);
    out[i * 3 + 2] = integer_bits(abc[i].abcC);
  }
  gdi_free(abc, n * sizeof(ABC));
  return ok;
}
/* Wine 10.0 dlls/gdi32/font.c GetKerningPairsW (NtGdiGetKerningPairs): the
 * pairs in Unicode. The face keeps them in the ANSI code page (font.c). */
DWORD W32API GetKerningPairsW(HDC h, DWORD n, KERNINGPAIR *out) {
  DWORD got = GetKerningPairsA(h, n, out);
  for (DWORD i = 0; out && i < got; i++) {
    out[i].wFirst = (uint16_t)gdi_cp1252_unicode(out[i].wFirst);
    out[i].wSecond = (uint16_t)gdi_cp1252_unicode(out[i].wSecond);
  }
  return got;
}
/* OUTLINETEXTMETRICW (216 bytes in PE32): TEXTMETRICW, and the string
 * offsets name UTF-16 strings. */
typedef struct {
  unsigned otmSize;
  TEXTMETRICW otmTextMetrics;
  uint8_t otmFiller;
  PANOSE otmPanoseNumber;
  unsigned otmfsSelection, otmfsType;
  int otmsCharSlopeRise, otmsCharSlopeRun, otmItalicAngle;
  unsigned otmEMSquare;
  int otmAscent, otmDescent;
  unsigned otmLineGap, otmsCapEmHeight, otmsXHeight;
  RECT otmrcFontBox;
  int otmMacAscent, otmMacDescent;
  unsigned otmMacLineGap, otmusMinimumPPEM;
  POINT otmptSubscriptSize, otmptSubscriptOffset, otmptSuperscriptSize, otmptSuperscriptOffset;
  unsigned otmsStrikeoutSize;
  int otmsStrikeoutPosition, otmsUnderscoreSize, otmsUnderscorePosition;
  DWORD otmpFamilyName, otmpFaceName, otmpStyleName, otmpFullName;
} OUTLINETEXTMETRICW_R4;
static void widen_into(uint8_t *base, DWORD *at, DWORD *field, const char *s) {
  WCHAR *w = (WCHAR *)(base + *at);
  DWORD i = 0;
  for (; s[i]; i++)
    w[i] = (WCHAR)gdi_cp1252_unicode((uint8_t)s[i]);
  w[i] = 0;
  *field = *at;
  *at += (i + 1) * sizeof(WCHAR);
}
/* Wine 10.0 dlls/gdi32/text.c GetOutlineTextMetricsW -> win32u
 * NtGdiGetOutlineTextMetricsInternalW: the size with no buffer; a short
 * buffer receives its first cbData bytes and the call returns cbData. The
 * metrics are those of GetOutlineTextMetricsA with TEXTMETRICW and UTF-16
 * names (Wine's A is the conversion of W; here the converse). */
unsigned W32API GetOutlineTextMetricsW(HDC h, unsigned size, void *out) {
  unsigned na = GetOutlineTextMetricsA(h, 0, 0);
  if (na < sizeof(OUTLINETEXTMETRICA))
    return 0;
  OUTLINETEXTMETRICA *a = gdi_alloc(na);
  if (!a)
    return 0;
  unsigned total = 0;
  OUTLINETEXTMETRICW_R4 *w = 0;
  TEXTMETRICW tm;
  if (GetOutlineTextMetricsA(h, na, a) == na && GetTextMetricsW(h, &tm)) {
    const char *base_a = (const char *)a;
    DWORD chars = na - sizeof(OUTLINETEXTMETRICA); /* the four names with their NULs */
    total = sizeof(OUTLINETEXTMETRICW_R4) + chars * sizeof(WCHAR);
    if (out && (w = gdi_alloc(total))) {
      w32_fill(w, 0, total);
      w->otmSize = total;
      w->otmTextMetrics = tm;
      w->otmFiller = a->otmFiller;
      w->otmPanoseNumber = a->otmPanoseNumber;
      w32_copy(&w->otmfsSelection, &a->otmfsSelection,
               (uint32_t)((const uint8_t *)&a->otmpFamilyName - (const uint8_t *)&a->otmfsSelection));
      DWORD at = sizeof(OUTLINETEXTMETRICW_R4);
      widen_into((uint8_t *)w, &at, &w->otmpFamilyName, base_a + a->otmpFamilyName);
      widen_into((uint8_t *)w, &at, &w->otmpFaceName, base_a + a->otmpFaceName);
      widen_into((uint8_t *)w, &at, &w->otmpStyleName, base_a + a->otmpStyleName);
      widen_into((uint8_t *)w, &at, &w->otmpFullName, base_a + a->otmpFullName);
      total = at;
      w->otmSize = total;
      unsigned copy = size < total ? size : total;
      w32_copy(out, w, copy);
      gdi_free(w, sizeof(OUTLINETEXTMETRICW_R4) + chars * sizeof(WCHAR));
      total = copy;
    } else if (out)
      total = 0;
  }
  gdi_free(a, na);
  return total;
}

/* ---- Unicode font resources (code page 1252 names) ------------------------- */
static int narrow_path(const WCHAR *w, char *out, unsigned cap) {
  unsigned i = 0;
  for (; w[i]; i++) {
    int c = gdi_cp1252_ansi(w[i]);
    if (i + 1 >= cap || c <= 0) {
      SetLastError(i + 1 >= cap ? 206u : 123u);
      return 0;
    }
    out[i] = (char)c;
  }
  out[i] = 0;
  return 1;
}
/* Wine 10.0 dlls/gdi32/text.c AddFontResourceW -> AddFontResourceExW(str, 0,
 * NULL): the same font table as AddFontResourceA. */
int W32API AddFontResourceW(const WCHAR *path) {
  char name[260];
  if (!path) {
    SetLastError(87);
    return 0;
  }
  return narrow_path(path, name, sizeof(name)) ? AddFontResourceA(name) : 0;
}
/* Wine 10.0 dlls/gdi32/text.c RemoveFontResourceW -> RemoveFontResourceExW. */
BOOL W32API RemoveFontResourceW(const WCHAR *path) {
  char name[260];
  if (!path)
    return 0;
  return narrow_path(path, name, sizeof(name)) ? RemoveFontResourceA(name) : 0;
}
/* Wine 10.0 dlls/gdi32/text.c CreateScalableFontResourceW: the font-reference
 * file of CreateScalableFontResourceA (font.c) with converted names. */
BOOL W32API CreateScalableFontResourceW(DWORD hidden, const WCHAR *fot, const WCHAR *ttf,
                                        const WCHAR *path) {
  char a[260], b[260], c[260];
  if (!fot || !ttf) {
    SetLastError(87);
    return 0;
  }
  if (!narrow_path(fot, a, sizeof(a)) || !narrow_path(ttf, b, sizeof(b)) ||
      (path && !narrow_path(path, c, sizeof(c))))
    return 0;
  return CreateScalableFontResourceA(hidden, a, b, path ? c : 0);
}

/* ---- text ----------------------------------------------------------------- */
typedef struct {
  unsigned lStructSize;
  char *lpOutString;
  unsigned *lpOrder;
  int *lpDx, *lpCaretPos;
  char *lpClass;
  WCHAR *lpGlyphs;
  unsigned nGlyphs;
  int nMaxFit;
} GCP_RESULTSA_R4;
typedef struct {
  unsigned lStructSize;
  WCHAR *lpOutString;
  unsigned *lpOrder;
  int *lpDx, *lpCaretPos;
  char *lpClass;
  WCHAR *lpGlyphs;
  unsigned nGlyphs;
  int nMaxFit;
} GCP_RESULTSW_R4;
/* Wine 10.0 dlls/gdi32/text.c GetCharacterPlacementA: the string in the
 * font's code page (1252) to UTF-16, GetCharacterPlacementW with the same
 * result structure, the output string converted back. A zero count fails
 * (GetCharacterPlacementW, "if (!count) return 0"). */
DWORD W32API GetCharacterPlacementA(HDC h, const char *s, int count, int maximum,
                                    GCP_RESULTSA_R4 *result, DWORD flags) {
  if (!s || count <= 0)
    return 0;
  WCHAR *wide = gdi_alloc((DWORD)count * sizeof(WCHAR) * 2);
  if (!wide)
    return 0;
  WCHAR *out_wide = wide + count;
  for (int i = 0; i < count; i++)
    wide[i] = (WCHAR)gdi_cp1252_unicode((uint8_t)s[i]);
  DWORD ret;
  if (!result)
    ret = GetCharacterPlacementW(h, wide, count, maximum, 0, flags);
  else {
    GCP_RESULTSW_R4 w;
    w32_copy(&w, result, sizeof(w));
    w.lStructSize = result->lStructSize;
    w.lpOutString = result->lpOutString ? out_wide : 0;
    ret = GetCharacterPlacementW(h, wide, count, maximum, &w, flags);
    result->nGlyphs = w.nGlyphs;
    result->nMaxFit = w.nMaxFit;
    if (result->lpOutString)
      for (unsigned i = 0; i < w.nGlyphs && i < (unsigned)count; i++) {
        int c = gdi_cp1252_ansi(out_wide[i]);
        result->lpOutString[i] = (char)(c < 0 ? '?' : c);
      }
  }
  gdi_free(wide, (DWORD)count * sizeof(WCHAR) * 2);
  return ret;
}
typedef struct {
  int x, y;
  unsigned n;
  const char *lpstr;
  unsigned uiFlags;
  RECT rcl;
  const int *pdx;
} POLYTEXTA_R4;
typedef struct {
  int x, y;
  unsigned n;
  const WCHAR *lpstr;
  unsigned uiFlags;
  RECT rcl;
  const int *pdx;
} POLYTEXTW_R4;
/* Wine 10.0 dlls/gdi32/text.c PolyTextOutA/W: ExtTextOut of each entry,
 * stopping at the first failure. */
BOOL W32API PolyTextOutA(HDC h, const POLYTEXTA_R4 *pt, int count) {
  for (; count > 0; count--, pt++)
    if (!ExtTextOutA(h, pt->x, pt->y, pt->uiFlags, &pt->rcl, pt->lpstr, pt->n, pt->pdx))
      return 0;
  return 1;
}
BOOL W32API PolyTextOutW(HDC h, const POLYTEXTW_R4 *pt, int count) {
  for (; count > 0; count--, pt++)
    if (!ExtTextOutW(h, pt->x, pt->y, pt->uiFlags, &pt->rcl, pt->lpstr, pt->n, pt->pdx))
      return 0;
  return 1;
}
/* Wine 10.0 dlls/win32u/font.c NtGdiGetRasterizerCaps: RASTERIZER_STATUS
 * {nSize, wFlags, nLanguageID}; TT_AVAILABLE | TT_ENABLED when a TrueType
 * rasterizer is present (the CiukiOS font store renders TrueType faces). */
BOOL W32API GetRasterizerCaps(int16_t *status, unsigned size) {
  (void)size;
  if (!status)
    return 0;
  status[0] = 6;
  status[1] = 1 | 2;
  status[2] = 0;
  return 1;
}

/* ---- colour management (no colour transform on CiukiOS) ------------------ */
/* Wine 10.0 dlls/gdi32/dc.c SetICMMode: ICM is off and cannot be turned on;
 * ICM_OFF (1) and ICM_QUERY (3) answer ICM_OFF, ICM_ON (2) fails. As
 * Windows (Wine dlls/gdi32/tests/icm.c), an invalid DC fails. */
int W32API SetICMMode(HDC h, int mode) {
  {
    GDI_GUARD;
    if (!gdi_dc(h))
      return 0;
  }
  return mode == 1 || mode == 3 ? 1 : 0;
}
struct icm_enum {
  int(W32API *a)(char *, intptr_t);
  intptr_t data;
};
/* Wine 10.0 dlls/gdi32/icm.c EnumICMProfilesW: no callback -> -1; the DC's
 * profile (GetICMProfileW) to the callback, its answer returned. */
int W32API EnumICMProfilesW(HDC h, int(W32API *proc)(WCHAR *, intptr_t), intptr_t data) {
  WCHAR profile[260];
  DWORD size = 260;
  if (!proc || !GetICMProfileW(h, &size, profile))
    return -1;
  return proc(profile, data);
}
/* Wine 10.0 dlls/gdi32/icm.c EnumICMProfilesA: the same profile in the ANSI
 * code page. */
int W32API EnumICMProfilesA(HDC h, int(W32API *proc)(char *, intptr_t), intptr_t data) {
  char profile[260];
  DWORD size = 260;
  if (!proc || !GetICMProfileA(h, &size, profile))
    return -1;
  return proc(profile, data);
}

/* ---- objects and batching ------------------------------------------------- */
/* Wine 10.0 dlls/gdi32/objects.c CreateDIBPatternBrush: the packed DIB in a
 * global memory object, locked for the brush creation (the brush keeps its
 * own copy of the pattern, CreateDIBPatternBrushPt). */
HBRUSH W32API CreateDIBPatternBrush(void *global, unsigned usage) {
  if (!W32R4_GLOBAL || !global)
    return 0;
  void *packed = GlobalLock(global);
  if (!packed)
    return 0;
  HBRUSH brush = CreateDIBPatternBrushPt(packed, usage);
  GlobalUnlock(global);
  return brush;
}
/* Wine 10.0 dlls/gdi32/objects.c GdiGetBatchLimit: GDI calls are not
 * batched; the limit is 1, as GdiSetBatchLimit (compat.c) answers. */
DWORD W32API GdiGetBatchLimit(void) { return 1; }
