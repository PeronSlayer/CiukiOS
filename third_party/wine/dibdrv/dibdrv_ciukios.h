/* CiukiOS compatibility header for the vendored Wine 10.0 DIB engine
 * (dlls/win32u/dibdrv: primitives.c, dc.c, objects.c, bitblt.c, dibdrv.h).
 *
 * It stands in for the win32u private headers the upstream files include
 * (<assert.h>, "ntgdi_private.h", "wine/debug.h", wine/gdi_driver.h types):
 * the plain Win32 types and constants, copied from Wine 10.0 include/windef.h,
 * include/wingdi.h, include/wine/gdi_driver.h and dlls/win32u/ntgdi_private.h
 * (the parts the DIB engine uses), and the C runtime calls mapped onto
 * gdi32's own allocator. The upstream sources include it in place of those
 * headers (third_party/wine/dibdrv/0001-dibdrv-ciukios.patch). Only
 * sdk/win32/gdi32/wine_dibdrv.c includes the result; nothing of these types
 * reaches the rest of gdi32, which talks to it through wine_dib.h.
 *
 * Copyright Wine contributors (the copied definitions); CiukiOS (the rest).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef DIBDRV_CIUKIOS_H
#define DIBDRV_CIUKIOS_H
#include <stddef.h>
#include <stdint.h>

/* malloc and free are gdi32's allocator (wine_dibdrv.c). Object-like, so
 * that gdi_image_bits' "free" member is renamed consistently too. */
void *wine_dibdrv_malloc(size_t);
void wine_dibdrv_free(void *);
#define malloc wine_dibdrv_malloc
#define free wine_dibdrv_free

/* The engine's global names stay private to gdi32 (other Wine code may be
 * linked beside it in host tests). */
#define clip_rect_to_dib wine_dibdrv_clip_rect_to_dib
#define copy_dib_color_info wine_dibdrv_copy_dib_color_info
#define fill_with_pixel wine_dibdrv_fill_with_pixel
#define free_dib_info wine_dibdrv_free_dib_info
#define free_heap_bits wine_dibdrv_free_heap_bits
#define free_pattern_brush wine_dibdrv_free_pattern_brush
#define funcs_1 wine_dibdrv_funcs_1
#define funcs_16 wine_dibdrv_funcs_16
#define funcs_24 wine_dibdrv_funcs_24
#define funcs_32 wine_dibdrv_funcs_32
#define funcs_4 wine_dibdrv_funcs_4
#define funcs_555 wine_dibdrv_funcs_555
#define funcs_8 wine_dibdrv_funcs_8
#define funcs_8888 wine_dibdrv_funcs_8888
#define funcs_null wine_dibdrv_funcs_null
#define get_default_color_table wine_dibdrv_get_default_color_table
#define get_dib_rect wine_dibdrv_get_dib_rect
#define get_rop_codes wine_dibdrv_get_rop_codes
#define init_dib_info_from_bitmapinfo wine_dibdrv_init_dib_info_from_bitmapinfo

/* ---- include/windef.h, include/winnt.h ------------------------------- */
typedef unsigned char BYTE;
typedef uint16_t WORD;
typedef uint16_t USHORT;
typedef uint16_t COLOR16;
typedef uint32_t DWORD;
typedef uint32_t ULONG;
typedef int32_t LONG;
typedef int INT;
typedef unsigned int UINT;
typedef int BOOL;
typedef char CHAR;
typedef uint16_t WCHAR;
typedef const WCHAR *LPCWSTR;
typedef DWORD COLORREF;
typedef void *HANDLE;
typedef HANDLE HRGN, HDC, HBRUSH, HPEN, HFONT, HBITMAP, HGDIOBJ;
typedef intptr_t INT_PTR;
typedef int64_t INT64;
typedef uint64_t UINT64;
typedef int64_t LONGLONG;
typedef uint64_t ULONGLONG;
typedef uintptr_t ULONG_PTR;
typedef INT_PTR (*PROC)(void);
#define TRUE 1
#define FALSE 0
#ifndef NULL
#define NULL ((void *)0)
#endif
typedef struct tagRECT { LONG left, top, right, bottom; } RECT;
typedef struct tagPOINT { LONG x, y; } POINT;
typedef struct tagSIZE { LONG cx, cy; } SIZE;
#define FIELD_OFFSET(type, field) ((LONG)offsetof(type, field))
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#ifndef min
#define min(a, b) (((a) < (b)) ? (a) : (b))
#endif
#ifndef max
#define max(a, b) (((a) > (b)) ? (a) : (b))
#endif
#define LOBYTE(w) ((BYTE)((ULONG_PTR)(w) & 0xff))
#define HIBYTE(w) ((BYTE)((ULONG_PTR)(w) >> 8))
#define LOWORD(l) ((WORD)((ULONG_PTR)(l) & 0xffff))
#define HIWORD(l) ((WORD)((ULONG_PTR)(l) >> 16))
#define ERROR_SUCCESS 0
#define ERROR_OUTOFMEMORY 14
#define ERROR_BAD_FORMAT 11
#define ERROR_INVALID_PARAMETER 87
#define ERROR_TRANSFORM_NOT_SUPPORTED 2004

/* ---- include/wingdi.h ------------------------------------------------- */
typedef struct tagRGBQUAD { BYTE rgbBlue, rgbGreen, rgbRed, rgbReserved; } RGBQUAD;
typedef struct tagBITMAPINFOHEADER {
  DWORD biSize;
  LONG biWidth, biHeight;
  WORD biPlanes, biBitCount;
  DWORD biCompression, biSizeImage;
  LONG biXPelsPerMeter, biYPelsPerMeter;
  DWORD biClrUsed, biClrImportant;
} BITMAPINFOHEADER;
typedef struct tagBITMAPINFO { BITMAPINFOHEADER bmiHeader; RGBQUAD bmiColors[1]; } BITMAPINFO;
typedef struct _BLENDFUNCTION { BYTE BlendOp, BlendFlags, SourceConstantAlpha, AlphaFormat; } BLENDFUNCTION;
typedef struct _TRIVERTEX { LONG x, y; COLOR16 Red, Green, Blue, Alpha; } TRIVERTEX;
typedef struct _GRADIENT_TRIANGLE { ULONG Vertex1, Vertex2, Vertex3; } GRADIENT_TRIANGLE;
typedef struct _GRADIENT_RECT { ULONG UpperLeft, LowerRight; } GRADIENT_RECT;
typedef struct tagPIXELFORMATDESCRIPTOR PIXELFORMATDESCRIPTOR;
#define BI_RGB 0
#define BI_RLE8 1
#define BI_RLE4 2
#define BI_BITFIELDS 3
#define DIB_RGB_COLORS 0
#define DIB_PAL_COLORS 1
#define AC_SRC_OVER 0x00
#define AC_SRC_ALPHA 0x01
#define GRADIENT_FILL_RECT_H 0x00
#define GRADIENT_FILL_RECT_V 0x01
#define GRADIENT_FILL_TRIANGLE 0x02
#define BLACKONWHITE 1
#define WHITEONBLACK 2
#define COLORONCOLOR 3
#define HALFTONE 4
#define STRETCH_ANDSCANS BLACKONWHITE
#define STRETCH_ORSCANS WHITEONBLACK
#define STRETCH_DELETESCANS COLORONCOLOR
#define STRETCH_HALFTONE HALFTONE
#define R2_BLACK 1
#define R2_NOTMERGEPEN 2
#define R2_MASKNOTPEN 3
#define R2_NOTCOPYPEN 4
#define R2_MASKPENNOT 5
#define R2_NOT 6
#define R2_XORPEN 7
#define R2_NOTMASKPEN 8
#define R2_MASKPEN 9
#define R2_NOTXORPEN 10
#define R2_NOP 11
#define R2_MERGENOTPEN 12
#define R2_COPYPEN 13
#define R2_MERGEPENNOT 14
#define R2_MERGEPEN 15
#define R2_WHITE 16
#define BS_SOLID 0
#define BS_NULL 1
#define BS_HATCHED 2
#define BS_PATTERN 3
#define BS_DIBPATTERN 5
#define SRCCOPY 0x00cc0020
#define RGB(r, g, b) ((COLORREF)(((BYTE)(r) | ((WORD)((BYTE)(g)) << 8)) | (((DWORD)(BYTE)(b)) << 16)))
#define GetRValue(rgb) ((BYTE)(rgb))
#define GetGValue(rgb) ((BYTE)(((WORD)(rgb)) >> 8))
#define GetBValue(rgb) ((BYTE)((rgb) >> 16))

/* ---- include/wine/gdi_driver.h ---------------------------------------- */
struct gdi_image_bits {
  void *ptr;                               /* pointer to the bits */
  BOOL is_copy;                            /* whether this is a copy of the bits that can be modified */
  void (*free)(struct gdi_image_bits *);   /* callback for freeing the bits */
  void *param;                             /* extra parameter for callback private use */
};
struct bitblt_coords {
  int log_x, log_y, log_width, log_height; /* original position and size, in logical coords */
  int x, y, width, height;                 /* mapped position and size, in device coords */
  RECT visrect;                            /* rectangle clipped to the visible part, in device coords */
  DWORD layout;                            /* DC layout */
};
struct brush_pattern {
  BITMAPINFO *info;                        /* DIB info */
  struct gdi_image_bits bits;              /* DIB bits */
  UINT usage;                              /* color usage for DIB info */
};
struct gdi_physdev { struct gdi_physdev *next; const void *funcs; HDC hdc; };
typedef struct gdi_physdev *PHYSDEV;
/* Opaque here: the DC, bitmap object, OpenGL and font types the DIB engine
 * only names in prototypes CiukiOS does not compile. */
typedef struct tagDC DC;
typedef struct tagBITMAPOBJ BITMAPOBJ;
struct opengl_funcs;
struct wgl_context;
struct font_gamma_ramp { DWORD gamma; DWORD encode[256]; DWORD decode[256]; };

/* ---- dlls/win32u/ntgdi_private.h -------------------------------------- */
static inline BOOL IsRectEmpty(const RECT *rect) {
  return rect->left >= rect->right || rect->top >= rect->bottom;
}
static inline void OffsetRect(RECT *rect, INT x, INT y) {
  rect->left += x; rect->right += x; rect->top += y; rect->bottom += y;
}
static inline BOOL intersect_rect(RECT *dst, const RECT *src1, const RECT *src2) {
  dst->left = max(src1->left, src2->left);
  dst->top = max(src1->top, src2->top);
  dst->right = min(src1->right, src2->right);
  dst->bottom = min(src1->bottom, src2->bottom);
  return !IsRectEmpty(dst);
}
static inline int get_dib_stride(int width, int bpp) { return ((width * bpp + 31) >> 3) & ~3; }
const RGBQUAD *get_default_color_table(int bpp);
void free_heap_bits(struct gdi_image_bits *bits);

/* ---- C runtime --------------------------------------------------------- */
/* Freestanding string helpers. */
/* Row copies are the SRCCOPY hot path: four bytes at a time (x86 allows
 * unaligned 32-bit moves), forwards or backwards as the overlap needs. */
static inline void *wine_dibdrv_memmove(void *d, const void *s, size_t n) {
  unsigned char *dp = d;
  const unsigned char *sp = s;
  if (dp == sp || !n)
    return d;
  if (dp < sp || dp >= sp + n) {
    for (; n >= 4; n -= 4, dp += 4, sp += 4) {
      uint32_t w;
      __builtin_memcpy(&w, sp, 4);
      __builtin_memcpy(dp, &w, 4);
    }
    while (n--) *dp++ = *sp++;
  } else {
    dp += n;
    sp += n;
    for (; n >= 4; n -= 4) {
      uint32_t w;
      dp -= 4;
      sp -= 4;
      __builtin_memcpy(&w, sp, 4);
      __builtin_memcpy(dp, &w, 4);
    }
    while (n--) *--dp = *--sp;
  }
  return d;
}
static inline void *wine_dibdrv_memset(void *d, int c, size_t n) {
  unsigned char *dp = d;
  while (n--) *dp++ = (unsigned char)c;
  return d;
}
static inline int wine_dibdrv_memcmp(const void *a, const void *b, size_t n) {
  const unsigned char *x = a, *y = b;
  for (; n; n--, x++, y++)
    if (*x != *y) return *x - *y;
  return 0;
}
#define memmove(d, s, n) wine_dibdrv_memmove(d, s, n)
#define memcpy(d, s, n) wine_dibdrv_memmove(d, s, n)
#define memset(d, c, n) wine_dibdrv_memset(d, c, n)
#define memcmp(a, b, n) wine_dibdrv_memcmp(a, b, n)
#define abs(v) __builtin_abs(v)
#define assert(e) ((void)0)

/* ---- include/wine/debug.h ---------------------------------------------- */
#define WINE_DEFAULT_DEBUG_CHANNEL(ch) struct wine_dibdrv_unused_##ch
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define ERR(...) ((void)0)
#define TRACE_ON(ch) 0
#define wine_dbgstr_rect(r) ""

#include "dibdrv.h"
#endif
