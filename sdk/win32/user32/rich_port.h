/* WordPad's allocation/string boundary inside USER (no second CRT).
 * SPDX-License-Identifier: MIT */
#ifndef U32_RICH_PORT_H
#define U32_RICH_PORT_H
#include "internal.h"
#include "rich_names.h"
#include <stdarg.h>
#define ENOMEM 12
#define EFBIG 27
#define EINVAL 22
#define EILSEQ 84
void *u32_rich_realloc(void *, size_t);
void *u32_rich_calloc(size_t, size_t);
int u32_rich_vsnprintf(char *, size_t, const char *, va_list);
static inline int u32_rich_memcmp(const void *a, const void *b, size_t n) {
  const uint8_t *x = a, *y = b;
  while (n--) {
    if (*x != *y)
      return *x - *y;
    x++;
    y++;
  }
  return 0;
}
static inline void *u32_rich_move(void *a, const void *b, size_t n) {
  uint8_t *x = a;
  const uint8_t *y = b;
  if ((uintptr_t)x > (uintptr_t)y) {
    while (n) {
      n--;
      x[n] = y[n];
    }
  } else
    for (size_t i = 0; i < n; i++)
      x[i] = y[i];
  return a;
}
static inline char *u32_rich_copy(char *a, const char *b) {
  w32_copy(a, b, w32_strlen(b) + 1);
  return a;
}
static inline int u32_rich_compare(const char *a, const char *b, size_t n) {
  while (n--) {
    int d = (uint8_t)*a - (uint8_t)*b;
    if (d || !*a)
      return d;
    a++;
    b++;
  }
  return 0;
}
#define malloc(n) u32_rich_realloc(0, (n))
#define realloc u32_rich_realloc
#define calloc u32_rich_calloc
#define free u32_free
#define memcpy w32_copy
#define memset w32_fill
#define memmove u32_rich_move
#define memcmp u32_rich_memcmp
#define strlen w32_strlen
#define strcpy u32_rich_copy
#define strcmp(a, b) u32_rich_compare((a), (b), UINT32_MAX)
#define strncmp u32_rich_compare
#define vsnprintf u32_rich_vsnprintf
#endif
