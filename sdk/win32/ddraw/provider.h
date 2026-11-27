/* Private authored/Wine resource boundary. SPDX-License-Identifier: LGPL-2.1-or-later
 * This is not an SDK or kernel ABI. Both DLLs must agree on version and size.
 * Never pass an authored COM interface to the provider's COM implementation. */
#ifndef CIUKI_DDRAW_PROVIDER_H
#define CIUKI_DDRAW_PROVIDER_H
#include <stdint.h>
#ifndef DD_PROVIDER_API
#define DD_PROVIDER_API W32API
#endif
#define DD_PROVIDER_VERSION 3u
#define DD_PROVIDER_SURFACE 2u
#define DD_PROVIDER_PALETTE 3u
#define DD_PROVIDER_CLIPPER 4u
#define DD_PROVIDER_UPLOAD 1u
#define DD_PROVIDER_DOWNLOAD 2u
#define DD_PROVIDER_VIDEO 1u
#define DD_PROVIDER_SYSMEM 2u
struct dd_provider_budget {
  void *context;
  int32_t (DD_PROVIDER_API *account)(void *context, uint32_t kind, uint64_t bytes, uint32_t reserve);
};
struct dd_provider_display {
  uintptr_t window;
  uint32_t cooperative;
  uint32_t width;
  uint32_t height;
  uint32_t bits;
  uint32_t generation;
  uint32_t lease_generation;
  uint32_t lease_token;
  uint32_t active;
};
struct dd_provider_surface {
  uint32_t width;
  uint32_t height;
  uint32_t caps;
  uint32_t pixel_flags;
  uint32_t bits;
  uint32_t red;
  uint32_t green;
  uint32_t blue;
  uint32_t alpha;
  uint32_t generation;
};
/* The authored DIB transport supports these exact single-level colour
 * layouts. Shared by creation and Wine's borrowed-root enumeration. */
static inline int dd_provider_rgb_supported(uint32_t flags, uint32_t bits,
    uint32_t red, uint32_t green, uint32_t blue, uint32_t alpha) {
  if (flags == 0x60u && bits == 8)
    return !red && !green && !blue && !alpha;
  if ((flags != 0x40u && flags != 0x41u) || (blue != 0x1fu && blue != 0xffu && blue != 0xfu))
    return 0;
  if (bits == 16 && blue == 0x1fu) {
    if (red == 0xf800u && green == 0x7e0u) return flags == 0x40u && !alpha;
    if (red == 0x7c00u && green == 0x3e0u)
      return flags == 0x40u ? !alpha : alpha == 0x8000u;
  }
  if (bits == 16 && red == 0xf00u && green == 0xf0u && blue == 0xfu)
    return flags == 0x41u && alpha == 0xf000u;
  if ((bits == 24 || bits == 32) && red == 0xff0000u && green == 0xff00u && blue == 0xffu)
    return flags == 0x40u ? !alpha : bits == 32 && alpha == 0xff000000u;
  return 0;
}
struct dd_provider_palette {
  uint32_t flags;
  uint8_t entries[1024];
};
struct dd_provider_clipper {
  uintptr_t window;
  uint32_t count;
  /* RECT coordinates, four int32_t per rectangle; valid during the call. */
  const int32_t *rectangles;
};
struct dd_provider_ops {
  uint32_t version;
  uint32_t size;
  int32_t (DD_PROVIDER_API *open)(uintptr_t driver, uint32_t modern, const struct dd_provider_budget *budget, void **root);
  void (DD_PROVIDER_API *release)(void *object);
  int32_t (DD_PROVIDER_API *display)(void *root, const struct dd_provider_display *display);
  int32_t (DD_PROVIDER_API *surface)(void *root, const struct dd_provider_surface *desc, void **view);
  int32_t (DD_PROVIDER_API *palette)(void *root, const struct dd_provider_palette *desc, void **view);
  int32_t (DD_PROVIDER_API *clipper)(void *root, const struct dd_provider_clipper *desc, void **view);
  int32_t (DD_PROVIDER_API *transfer)(void *view, uint32_t direction, void *pixels,
                                    int32_t pitch, uint32_t row_bytes, uint32_t height);
  int32_t (DD_PROVIDER_API *attach)(void *view, void *depth, uint32_t add);
  int32_t (DD_PROVIDER_API *bind)(void *view, uint32_t kind, void *object);
  int32_t (DD_PROVIDER_API *query)(void *view, const void *iid, void **out);
  int32_t (DD_PROVIDER_API *activate)(void *root);
  int32_t (DD_PROVIDER_API *keys)(void *view, uint32_t flags, const uint32_t *ranges);
  int32_t (DD_PROVIDER_API *bound_texture)(void *device, uint32_t generation, uint32_t stage, void **out);
  int32_t (DD_PROVIDER_API *drawable)(void *root, void *front, void *back);
  int32_t (DD_PROVIDER_API *flip)(void *root, void *front, void *back, uint32_t interval);
  int32_t (DD_PROVIDER_API *window)(void *root, void *source, uintptr_t window, const int32_t *dest, const int32_t *src);
};
typedef const struct dd_provider_ops *(DD_PROVIDER_API *dd_provider_get_ops)(uint32_t version, uint32_t size);
#endif
