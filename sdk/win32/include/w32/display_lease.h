/* Shared value-only USER/DirectDraw tuple. SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_W32_DISPLAY_LEASE_H
#define CIUKI_W32_DISPLAY_LEASE_H
#include <stdint.h>
struct dd_lease {
  uint32_t active, token, generation, width, height, bpp, pitch;
  /* fx-hlplay round 4: the leased surface's CIUKI_PRESENT_* format (the
   * desktop's lease event); a 16-bit lease is CIUKI_PRESENT_XRGB1555 on a
   * 5:5:5 mode. 0: the depth's default (INDEX8, RGB565, XRGB8888). */
  uint32_t format;
};
/* USER's lock-free pacing snapshot copies the tuple word by word. */
#define DD_LEASE_WORDS (sizeof(struct dd_lease) / sizeof(uint32_t))
_Static_assert(sizeof(struct dd_lease) == 8 * sizeof(uint32_t), "dd_lease words");
/* 1 when a 16-bit lease is x1r5g5b5 (CIUKI_PRESENT_XRGB1555 is 3). */
static inline int dd_lease_555(const struct dd_lease *l) { return l->bpp == 16 && l->format == 3u; }
#endif
