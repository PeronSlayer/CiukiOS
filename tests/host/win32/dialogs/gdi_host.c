/* Host services for the production gdi32 sources inside the dialogs
 * harness: allocator, locks, views and the native FreeType face backend.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/gdi32/native_font.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/mman.h>
#include <unistd.h>
#include <w32/services.h>
#include "../user32/gdi_test_hooks.h"
long gdi_host_allocations, gdi_host_bytes;
static void *allocate(void *opaque, uint32_t bytes) {
  (void)opaque;
  /* The shared resident fixture uses PE32 service records with DWORD
   * addresses. DIB allocations must fit them, like the USER GDI host. */
  size_t length = ((size_t)(bytes ? bytes : 1) + 4095) & ~(size_t)4095;
  void *p = mmap(0, length, PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
  if (p == MAP_FAILED) return 0;
  if (p) {
    gdi_host_allocations++;
    gdi_host_bytes += bytes;
  }
  return p;
}
static void release(void *opaque, void *p, uint32_t bytes) {
  (void)opaque;
  if (p) {
    gdi_host_allocations--;
    gdi_host_bytes -= bytes;
    size_t length = ((size_t)(bytes ? bytes : 1) + 4095) & ~(size_t)4095;
    munmap(p, length);
  }
}
static uint32_t tid(void *opaque) {
  (void)opaque;
  return host_gdi_thread_id ? host_gdi_thread_id() : 1;
}
static void wait_word(void *opaque, volatile uint32_t *p, uint32_t value) {
  (void)opaque, (void)p, (void)value;
  if (host_gdi_wait_word) host_gdi_wait_word();
}
static void wake_word(void *opaque, volatile uint32_t *p) {
  (void)opaque, (void)p;
}
static const struct w32_services services = {.alloc = allocate,
                                             .free = release,
                                             .thread_id = tid,
                                             .wait_word = wait_word,
                                             .wake_word = wake_word};
const struct w32_services *w32_get_services(void) { return &services; }
void *W32API MapViewOfFile(void *h, DWORD access, DWORD high, DWORD offset,
                           DWORD bytes) {
  (void)access, (void)high, (void)bytes;
  return (uint8_t *)h + offset;
}
BOOL W32API UnmapViewOfFile(const void *p) {
  (void)p;
  return 1;
}
int w32_stricmp(const char *a, const char *b) {
  while (*a && *b) {
    unsigned x = (unsigned char)*a++, y = (unsigned char)*b++;
    if (x >= 'a' && x <= 'z')
      x -= 32;
    if (y >= 'a' && y <= 'z')
      y -= 32;
    if (x != y)
      return x < y ? -1 : 1;
  }
  return (unsigned char)*a - (unsigned char)*b;
}
/* The font store view: system faces read-only from the pinned assets, the
 * writable install directory mapped by the harness file service. */
int gdi_host_fonts(const char *system_native, const char *install_native) {
  return w32_gdi_font_store("C:\\WINDOWS\\FONTS", system_native,
                            "C:\\WINDOWS\\FONTS", install_native) &&
         w32_gdi_set_face_backend(w32_gdi_native_backend());
}
int gdi_host_backend(void) {
  return w32_gdi_set_face_backend(w32_gdi_native_backend());
}
/* f5-10C2: the production PE-to-native bridge client over the harness's
 * packet transport, or the direct native backend for comparison. */
int gdi_host_bridge(w32_gdi_bridge_exchange exchange) {
  w32_gdi_bridge_transport(exchange);
  return w32_gdi_set_face_backend(exchange ? w32_gdi_bridge_backend() : 0);
}
/* Draws text white on black into a 32-bpp buffer: each channel equals the
 * glyph coverage (fg*a + bg*(255-a) + 127)/255 = a, so identical pixels mean
 * identical coverage and placement. Returns the text extent width. */
static void ignore_damage(void *o, const RECT *r) { (void)o, (void)r; }
int gdi_host_render(const char *face, int height, int weight, int italic,
                    const char *text, uint32_t *pixels, unsigned w,
                    unsigned h) {
  LOGFONTA lf = {.lfHeight = height, .lfWeight = weight,
                 .lfItalic = (uint8_t)italic};
  strncpy(lf.lfFaceName, face, sizeof(lf.lfFaceName) - 1);
  struct w32_dib s = {(uint8_t *)pixels, w, h, w * 4, w * h * 4, 32, 1,
                      {0, 0, 0}, {0}, 0};
  memset(pixels, 0, (size_t)w * h * 4);
  HFONT f = CreateFontIndirectA(&lf);
  HDC dc = w32_gdi_surface_dc(&s, (POINT){0, 0}, ignore_damage, 0);
  if (!f || !dc)
    return -1;
  HGDIOBJ old = SelectObject(dc, f);
  SetTextColor(dc, RGB(255, 255, 255));
  SetBkMode(dc, TRANSPARENT);
  SIZE size = {0};
  int ok = TextOutA(dc, 2, 2, text, (int)strlen(text)) &&
           GetTextExtentPoint32A(dc, text, (int)strlen(text), &size);
  SelectObject(dc, old);
  DeleteDC(dc);
  DeleteObject(f);
  return ok ? size.cx : -1;
}
