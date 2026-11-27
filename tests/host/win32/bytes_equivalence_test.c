/* fx-q3cpu: services/bytes.c w32_copy/w32_fill move words, and must give the
 * byte loops' result for every alignment, length and overlap (forward copy
 * semantics included, which callers of the old loops may rely on).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/base.h>
#include <stdio.h>
#include <string.h>
static void ref_copy(uint8_t *p, const uint8_t *q, uint32_t n) { for (uint32_t i = 0; i < n; i++) p[i] = q[i]; }
static void ref_fill(uint8_t *p, uint8_t c, uint32_t n) { while (n--) *p++ = c; }
int main(void) {
  static uint8_t a[512], b[512];
  unsigned cases = 0;
  for (unsigned d = 0; d < 24; d++)
    for (unsigned s = 0; s < 24; s++)
      for (unsigned n = 0; n < 200; n++) {
        /* Disjoint buffers. */
        for (unsigned i = 0; i < 512; i++) a[i] = b[i] = (uint8_t)(i * 7 + 1);
        uint8_t src[256];
        for (unsigned i = 0; i < 256; i++) src[i] = (uint8_t)(i * 13 + 5);
        if (w32_copy(a + d, src + s, n) != a + d) { puts("FAIL return"); return 1; }
        ref_copy(b + d, src + s, n);
        if (memcmp(a, b, sizeof a)) { printf("FAIL copy d=%u s=%u n=%u\n", d, s, n); return 1; }
        /* Overlap inside one buffer, both directions. */
        for (unsigned i = 0; i < 512; i++) a[i] = b[i] = (uint8_t)(i * 7 + 1);
        w32_copy(a + 100 + d, a + 100 + s, n);
        ref_copy(b + 100 + d, b + 100 + s, n);
        if (memcmp(a, b, sizeof a)) { printf("FAIL overlap d=%u s=%u n=%u\n", d, s, n); return 1; }
        if (!s) {
          for (unsigned i = 0; i < 512; i++) a[i] = b[i] = (uint8_t)i;
          if (w32_fill(a + d, (uint8_t)(n * 3 + 0x80), n) != a + d) { puts("FAIL fill return"); return 1; }
          ref_fill(b + d, (uint8_t)(n * 3 + 0x80), n);
          if (memcmp(a, b, sizeof a)) { printf("FAIL fill d=%u n=%u\n", d, n); return 1; }
        }
        cases++;
      }
  printf("PASS fx-q3cpu w32_copy/w32_fill equal the byte loops (%u cases)\n", cases);
  return 0;
}
