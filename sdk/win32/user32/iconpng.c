/* SPDX-License-Identifier: LGPL-2.1-or-later
 * PNG-compressed icon and cursor images (Windows Vista format extension of
 * ICO/CUR/RT_ICON) for USER, decoded by the same stb_image 2.30 PNG reader
 * and the same area filter as the native shell (apps/libdeskui/iconpng.inc),
 * with USER's private allocator. Wine 10.0 dlls/user32/cursoricon.c accepts
 * PNG images in icon resources the same way. */
#include "internal.h"
#include "../../../apps/libdeskui/iconx.h"
#define STBI_NO_LIBC
#define ICONPNG_EXTERNAL_ALLOC
#define memcpy(d, s, n) w32_copy((d), (s), (n))
#define memset(d, v, n) w32_fill((d), (v), (n))
static void *icon_png_malloc(size_t n) { return n <= (1u << 20) ? u32_alloc(n) : (void *)0; }
static void icon_png_free(void *p) { u32_free(p); }
static void *icon_png_realloc(void *p, size_t n) {
  if (!p) return icon_png_malloc(n);
  DWORD old = ((DWORD *)p)[-2];
  void *q = icon_png_malloc(n);
  if (!q) return 0;
  w32_copy(q, p, old < n ? old : n);
  u32_free(p);
  return q;
}
#include "../../../apps/libdeskui/iconpng.inc"
int u32_icon_png(struct iconx *x, uint32_t at, uint32_t bytes, unsigned size, uint32_t *out) {
  return du_iconx_png(x, at, bytes, size, out);
}
