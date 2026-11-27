/* SPDX-License-Identifier: LGPL-2.1-or-later
 * area3d: the Win32 surface the vendored Wine 10.0 codec drivers use
 * (third_party/wine/codecs/<module>/ sources), declared with the i386 layouts of
 * Wine's include/windef.h, wingdi.h, vfw.h and mmsystem.h. Only these
 * vendored files include it, through the forwarding headers windef.h,
 * winbase.h, wingdi.h, winuser.h, commdlg.h, vfw.h, mmsystem.h and
 * wine/debug.h in this directory. Values are copied from Wine 10.0
 * include/vfw.h (ICM_*, ICERR_*), include/mmsystem.h (DRV_*) and
 * include/wingdi.h (BI_*), not invented.
 */
#ifndef CIUKI_WINE_CODEC_COMPAT_H
#define CIUKI_WINE_CODEC_COMPAT_H
#include <stddef.h>
#include <w32/base.h>

#define WINAPI W32API
#define CALLBACK W32API
#ifndef NULL
#define NULL ((void *)0)
#endif
#define TRUE 1
#define FALSE 0
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))

typedef uint8_t BYTE;
typedef uint16_t WORD;
typedef uint32_t DWORD, UINT, COLORREF, FOURCC;
typedef int32_t LONG, INT, BOOL;
typedef uintptr_t DWORD_PTR, WPARAM;
typedef intptr_t LPARAM, LRESULT;
typedef void *LPVOID, *HINSTANCE, *HMODULE, *HDRVR;

typedef struct {
  DWORD biSize;
  LONG biWidth, biHeight;
  WORD biPlanes, biBitCount;
  DWORD biCompression, biSizeImage;
  LONG biXPelsPerMeter, biYPelsPerMeter;
  DWORD biClrUsed, biClrImportant;
} BITMAPINFOHEADER, *LPBITMAPINFOHEADER;
typedef struct {
  BYTE rgbBlue, rgbGreen, rgbRed, rgbReserved;
} RGBQUAD;
typedef struct {
  BITMAPINFOHEADER bmiHeader;
  RGBQUAD bmiColors[1];
} BITMAPINFO, *LPBITMAPINFO;
_Static_assert(sizeof(BITMAPINFOHEADER) == 40, "BITMAPINFOHEADER");
#define BI_RGB 0
#define BI_RLE8 1
#define BI_RLE4 2
#define BI_BITFIELDS 3

/* vfw.h */
typedef struct {
  DWORD dwSize, fccType, fccHandler, dwFlags, dwVersion, dwVersionICM;
  WCHAR szName[16], szDescription[128], szDriver[128];
} ICINFO;
typedef struct {
  DWORD dwFlags;
  LPBITMAPINFOHEADER lpbiInput;
  LPVOID lpInput;
  LPBITMAPINFOHEADER lpbiOutput;
  LPVOID lpOutput;
  DWORD ckid;
} ICDECOMPRESS;
typedef struct {
  DWORD dwFlags;
  LPBITMAPINFOHEADER lpbiSrc;
  LPVOID lpSrc;
  LPBITMAPINFOHEADER lpbiDst;
  LPVOID lpDst;
  INT xDst, yDst, dxDst, dyDst, xSrc, ySrc, dxSrc, dySrc;
} ICDECOMPRESSEX;
#define mmioFOURCC(a, b, c, d)                                                \
  ((DWORD)(BYTE)(a) | ((DWORD)(BYTE)(b) << 8) | ((DWORD)(BYTE)(c) << 16) |  \
   ((DWORD)(BYTE)(d) << 24))
#define ICVERSION 0x0104
#define ICTYPE_VIDEO mmioFOURCC('v', 'i', 'd', 'c')
#define ICERR_OK 0
#define ICERR_UNSUPPORTED (-1)
#define ICERR_BADFORMAT (-2)
#define ICERR_MEMORY (-3)
#define ICERR_INTERNAL (-4)
#define ICERR_BADFLAGS (-5)
#define ICERR_BADPARAM (-6)
#define ICERR_BADSIZE (-7)
#define DRV_LOAD 0x0001
#define DRV_ENABLE 0x0002
#define DRV_OPEN 0x0003
#define DRV_CLOSE 0x0004
#define DRV_DISABLE 0x0005
#define DRV_FREE 0x0006
#define DRV_CONFIGURE 0x0007
#define DRV_QUERYCONFIGURE 0x0008
#define DRV_USER 0x4000
#define ICM_USER (DRV_USER + 0x0000)
#define ICM_RESERVED (DRV_USER + 0x1000)
#define ICM_GETINFO (ICM_RESERVED + 2)
#define ICM_CONFIGURE (ICM_RESERVED + 10)
#define ICM_COMPRESS_QUERY (ICM_USER + 6)
#define ICM_DECOMPRESS_GET_FORMAT (ICM_USER + 10)
#define ICM_DECOMPRESS_QUERY (ICM_USER + 11)
#define ICM_DECOMPRESS_BEGIN (ICM_USER + 12)
#define ICM_DECOMPRESS (ICM_USER + 13)
#define ICM_DECOMPRESS_END (ICM_USER + 14)
#define ICM_DECOMPRESSEX (ICM_USER + 62)
#define DLL_PROCESS_ATTACH 1

/* Runtime: the process heap (as Wine's msvcrt malloc in a 9x process), the
 * module string table of user32 (bound at first use, as drawdib.c binds
 * gdi32), and no per-thread notifications. */
#ifndef W32_HOST_MODEL
__declspec(dllimport)
#endif
void *W32API GetProcessHeap(void);
#ifndef W32_HOST_MODEL
__declspec(dllimport)
#endif
void *W32API HeapAlloc(void *, uint32_t, uint32_t);
#ifndef W32_HOST_MODEL
__declspec(dllimport)
#endif
int W32API HeapFree(void *, uint32_t, void *);
static inline void *cc_wine_malloc(size_t n) {
  return HeapAlloc(GetProcessHeap(), 0, (uint32_t)n);
}
static inline void cc_wine_free(void *p) {
  if (p) HeapFree(GetProcessHeap(), 0, p);
}
static inline void *cc_wine_memcpy(void *to, const void *from, size_t n) {
  uint8_t *d = to;
  const uint8_t *s = from;
  while (n--) *d++ = *s++;
  return to;
}
static inline void *cc_wine_memset(void *to, int v, size_t n) {
  uint8_t *d = to;
  while (n--) *d++ = (uint8_t)v;
  return to;
}
#define malloc(n) cc_wine_malloc(n)
#define free(p) cc_wine_free(p)
#define memcpy(a, b, n) cc_wine_memcpy(a, b, n)
#define memset(a, v, n) cc_wine_memset(a, v, n)
int cc_wine_load_string(HINSTANCE module, UINT id, WCHAR *out, int cap);
#define LoadStringW(m, id, out, cap) cc_wine_load_string(m, id, out, cap)
#define DisableThreadLibraryCalls(m) ((void)(m), TRUE)

/* wine/debug.h: diagnostics compiled out (the Wine build without
 * WINE_DEBUG output does the same at run time). */
#define WINE_DEFAULT_DEBUG_CHANNEL(ch) struct cc_wine_channel_##ch
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define ERR(...) ((void)0)
#define FIXME(...) ((void)0)
#define debugstr_fourcc(c) ((void)(c), "")
#endif
