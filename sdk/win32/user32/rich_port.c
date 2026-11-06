/* SPDX-License-Identifier: MIT */
#include "internal.h"
#include <stdarg.h>
void *u32_rich_realloc(void *p, size_t n) {
  if (!n) {
    u32_free(p);
    return 0;
  }
  if (n > UINT32_MAX)
    return 0;
  /* u32_alloc's existing header owns the size and quota. */
  size_t old = p ? ((DWORD *)p)[-2] : 0;
  if (n <= old)
    return p;
  void *q = u32_alloc((DWORD)n);
  if (q) {
    if (p)
      w32_copy(q, p, old);
    u32_free(p);
  }
  return q;
}
void *u32_rich_calloc(size_t n, size_t s) {
  if (s && n > UINT32_MAX / s)
    return 0;
  void *p = u32_rich_realloc(0, n * s);
  if (p)
    w32_fill(p, 0, n * s);
  return p;
}
int u32_rich_vsnprintf(char *out, size_t cap, const char *f, va_list ap) {
  size_t n = 0;
#define PUT(c)                                                                 \
  do {                                                                         \
    char value = (char)(c);                                                    \
    if (n + 1 < cap)                                                           \
      out[n] = value;                                                          \
    n++;                                                                       \
  } while (0)
  while (*f) {
    if (*f != '%') {
      PUT(*f++);
      continue;
    }
    f++;
    unsigned width = 0;
    char pad = ' ';
    if (*f == '0') {
      pad = '0';
      f++;
    }
    while (*f >= '0' && *f <= '9')
      width = width * 10 + (unsigned)(*f++ - '0');
    if (*f == 's') {
      const char *s = va_arg(ap, const char *);
      if (!s)
        s = "";
      while (*s) {
        PUT(*s);
        s++;
      }
    } else if (*f == 'd' || *f == 'u' || *f == 'x') {
      unsigned v;
      BOOL neg = 0;
      if (*f == 'd') {
        int x = va_arg(ap, int);
        neg = x < 0;
        v = neg ? 0u - (unsigned)x : (unsigned)x;
      } else
        v = va_arg(ap, unsigned);
      unsigned base = *f == 'x' ? 16 : 10, k = 0;
      char tmp[32];
      do {
        tmp[k++] = "0123456789abcdef"[v % base];
        v /= base;
      } while (v);
      if (neg)
        PUT('-');
      while (width > k + (unsigned)neg) {
        PUT(pad);
        width--;
      }
      while (k) {
        PUT(tmp[k - 1]);
        k--;
      }
    } else if (*f == '%')
      PUT('%');
    else
      return -1;
    if (*f)
      f++;
  }
  if (cap)
    out[n < cap ? n : cap - 1] = 0;
#undef PUT
  return (int)n;
}
