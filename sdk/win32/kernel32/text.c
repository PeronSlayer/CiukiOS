/* Single-byte CP437/850/1252 conversion; a short buffer is filled before the
 * error, as Windows does (fx-bc-w32q round 4).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "codepages.inc"
#include <w32/kernel32.h>
#include "../../libciuki/regional_model.h"
#include "regional_io.h"
DWORD W32API GetOEMCP(void) { return k32_ui_language(1) ? 850 : 437; }
static const WCHAR *page(DWORD cp) {
  if (cp==0 || cp==3) cp=ciuki_system_ansi_page();
  if (cp==1) cp=GetOEMCP();
  return cp == 1252                     ? cp1252
         : cp == 1 || cp == 437           ? cp437
         : cp == 850                      ? cp850
                                          : 0;
}
DWORD W32API GetACP(void) { return ciuki_system_ansi_page(); }
BOOL W32API IsValidCodePage(DWORD cp) {
  return cp == 437 || cp == 850 || cp == 1252 || cp == 65001 || cp == 65000;
}
BOOL W32API IsDBCSLeadByte(uint8_t ch) {
  (void)ch;
  return 0;
}
/* This query tests byte ranges only; it does not promise that the conversion
 * routines implement the corresponding multibyte encoding. */
BOOL W32API IsDBCSLeadByteEx(DWORD cp, uint8_t ch) {
  if (cp == 932)
    return (ch >= 0x81 && ch <= 0x9f) || (ch >= 0xe0 && ch <= 0xfc);
  if (cp == 936 || cp == 949 || cp == 950)
    return ch >= 0x81 && ch <= 0xfe;
  if (cp == 1361)
    return (ch >= 0x84 && ch <= 0xd3) || (ch >= 0xd8 && ch <= 0xde) ||
           (ch >= 0xe0 && ch <= 0xf9);
  if (page(cp) || cp == 65001 || cp == 65000)
    return 0;
  SetLastError(87);
  return 0;
}
BOOL W32API GetCPInfo(DWORD cp, void *out) {
  if ((!page(cp) && cp != 65001 && cp != 65000) || !out) {
    SetLastError(87);
    return 0;
  }
  uint8_t data[20] = {0};
  /* MaxCharSize: UTF-8 4, UTF-7 5 (Wine 10.0 kernelbase/locale.c utf8_cpinfo, utf7_cpinfo). */
  w32_put32(data, cp == 65001 ? 4 : cp == 65000 ? 5 : 1);
  data[4] = '?';
  w32_copy(out, data, 20);
  return 1;
}
/* fx-bc-w32q round 3: CP_UTF8 (65001), which Windows 98 converts in
 * MultiByteToWideChar/WideCharToMultiByte (Microsoft Learn,
 * MultiByteToWideChar, CP_UTF8). Copied from Wine 10.0
 * dlls/ntdll/locale_private.h (decode_utf8_char, utf8_mbstowcs,
 * utf8_wcstombs, get_utf16) and dlls/kernelbase/locale.c (mbstowcs_utf8,
 * wcstombs_utf8): invalid input becomes U+FFFD, or error 1113 with
 * MB_ERR_INVALID_CHARS / WC_ERR_INVALID_CHARS; a short buffer is error 122. */
static unsigned int utf8_decode(unsigned char ch, const char **str, const char *strend) {
  static const char utf8_length[128] = {
      0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
      0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
      0,0,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
      2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2, 3,3,3,3,3,0,0,0,0,0,0,0,0,0,0,0};
  static const unsigned char utf8_mask[4] = {0x7f, 0x1f, 0x0f, 0x07};
  unsigned int len = (unsigned int)utf8_length[ch - 0x80];
  unsigned int res = ch & utf8_mask[len];
  const char *end = *str + len;
  if (end > strend) {
    *str = end;
    return ~0u;
  }
  switch (len) {
  case 3:
    if ((ch = (unsigned char)(end[-3] ^ 0x80)) >= 0x40) break;
    res = (res << 6) | ch;
    (*str)++;
    if (res < 0x10) break;
    /* fall through */
  case 2:
    if ((ch = (unsigned char)(end[-2] ^ 0x80)) >= 0x40) break;
    res = (res << 6) | ch;
    if (res >= 0x110000 >> 6) break;
    (*str)++;
    if (res < 0x20) break;
    if (res >= 0xd800 >> 6 && res <= 0xdfff >> 6) break;
    /* fall through */
  case 1:
    if ((ch = (unsigned char)(end[-1] ^ 0x80)) >= 0x40) break;
    res = (res << 6) | ch;
    (*str)++;
    if (res < 0x80) break;
    return res;
  }
  return ~0u;
}
/* Returns the UTF-16 length; *bad when a sequence was invalid, *overflow
 * when OUT (CAP characters, none when !out) was too small. */
static int utf8_to_wide(const char *src, int n, WCHAR *out, int cap, BOOL *bad, BOOL *overflow) {
  const char *end = src + n;
  int len = 0;
  *bad = *overflow = 0;
  while (src < end) {
    unsigned char ch = (unsigned char)*src++;
    unsigned int res = ch < 0x80 ? ch : utf8_decode(ch, &src, end);
    WCHAR unit[2];
    int units = 1;
    if (res <= 0xffff)
      unit[0] = (WCHAR)res;
    else if (res <= 0x10ffff) {
      res -= 0x10000;
      unit[0] = (WCHAR)(0xd800 | (res >> 10));
      unit[1] = (WCHAR)(0xdc00 | (res & 0x3ff));
      units = 2;
    } else {
      unit[0] = 0xfffd;
      *bad = 1;
    }
    for (int i = 0; i < units; i++) {
      if (out) {
        if (len >= cap) {
          *overflow = 1;
          return len;
        }
        out[len] = unit[i];
      }
      len++;
    }
  }
  return len;
}
static int wide_to_utf8(const WCHAR *src, int n, char *out, int cap, BOOL *bad, BOOL *overflow) {
  int len = 0;
  *bad = *overflow = 0;
  for (int i = 0; i < n; i++) {
    unsigned int val = src[i];
    if (val >= 0xd800 && val <= 0xdbff) {
      if (i + 1 < n && src[i + 1] >= 0xdc00 && src[i + 1] <= 0xdfff) {
        val = 0x10000 + ((val & 0x3ff) << 10) + (src[i + 1] & 0x3ff);
        i++;
      } else {
        val = 0xfffd;
        *bad = 1;
      }
    } else if (val >= 0xdc00 && val <= 0xdfff) {
      val = 0xfffd;
      *bad = 1;
    }
    char b[4];
    int k = val < 0x80 ? 1 : val < 0x800 ? 2 : val < 0x10000 ? 3 : 4;
    if (k == 1)
      b[0] = (char)val;
    else {
      for (int j = k - 1; j > 0; j--) {
        b[j] = (char)(0x80 | (val & 0x3f));
        val >>= 6;
      }
      b[0] = (char)((k == 2 ? 0xc0 : k == 3 ? 0xe0 : 0xf0) | val);
    }
    if (out) {
      if (len + k > cap) {
        *overflow = 1;
        return len;
      }
      for (int j = 0; j < k; j++)
        out[len + j] = b[j];
    }
    len += k;
  }
  return len;
}
/* fx-bc-w32q round 4: CP_UTF7 (65000, RFC 2152), which Windows 98 converts
 * in MultiByteToWideChar/WideCharToMultiByte (Microsoft Learn,
 * MultiByteToWideChar: CP_UTF7; flags must be 0). Copied from Wine 10.0
 * dlls/kernelbase/locale.c mbstowcs_utf7 and wcstombs_utf7, including the
 * Windows quirks Wine records: a base64 run always ends with '-', an
 * unfinished byte pair is dropped at '-' or a non-base64 character but kept
 * before a byte above 0x7f, no padded sextet without room for the '-', and
 * a default character or "used" pointer is error 87. Returns -1 on a short
 * buffer (error 122). */
static int utf7_to_wide(const char *src, int srclen, WCHAR *dst, int dstlen) {
  static const signed char decode[128] = {
      -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 62, -1, -1, -1, 63,
      52, 53, 54, 55, 56, 57, 58, 59, 60, 61, -1, -1, -1, -1, -1, -1,
      -1, 0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14,
      15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, -1, -1, -1, -1, -1,
      -1, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40,
      41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, -1, -1, -1, -1, -1};
  const char *end = src + srclen;
  int offset = 0, pos = 0;
  DWORD pair = 0;
#define UTF7_OUT(ch)                                                           \
  do {                                                                         \
    if (dstlen > 0) {                                                          \
      if (pos >= dstlen)                                                       \
        return -1;                                                             \
      dst[pos] = (WCHAR)(ch);                                                  \
    }                                                                          \
    pos++;                                                                     \
  } while (0)
  while (src < end) {
    if (*src == '+') {
      src++;
      if (src >= end)
        break;
      if (*src == '-') { /* a plus sign escaped as +- */
        UTF7_OUT('+');
        src++;
        continue;
      }
      do {
        signed char sextet = *src;
        if (sextet == '-') { /* ends the run; an unfinished pair is dropped */
          src++;
          offset = 0;
          break;
        }
        if (sextet < 0) /* a byte above 0x7f: the pair is kept (as Windows) */
          break;
        sextet = decode[(int)sextet];
        if (sextet == -1) { /* not base64: the run ends, the pair is dropped */
          offset = 0;
          break;
        }
        pair = (pair << 6) | (DWORD)sextet;
        offset += 6;
        if (offset >= 16) {
          UTF7_OUT(pair >> (offset - 16));
          offset -= 16;
        }
        src++;
      } while (src < end);
    } else {
      UTF7_OUT((unsigned char)*src);
      src++;
    }
  }
  return pos;
#undef UTF7_OUT
}
static int wide_to_utf7(const WCHAR *src, int srclen, char *dst, int dstlen) {
  static const char direct[123] = {
      1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0, /* 0x00 */
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, /* 0x10 */
      1, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 1, 1, 1, 1, 1, /* 0x20 */
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, /* 0x30 */
      0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, /* 0x40 */
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, /* 0x50 */
      0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, /* 0x60 */
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 /* 0x70 */};
  static const char base64[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
#define UTF7_DIRECT(ch) ((ch) <= 0x7a && direct[(ch)])
#define UTF7_OUT(ch)                                                           \
  do {                                                                         \
    if (dstlen > 0) {                                                          \
      if (pos >= dstlen)                                                       \
        return -1;                                                             \
      dst[pos] = (char)(ch);                                                   \
    }                                                                          \
    pos++;                                                                     \
  } while (0)
  const WCHAR *end = src + srclen;
  int pos = 0;
  while (src < end) {
    if (*src == '+') {
      UTF7_OUT('+');
      UTF7_OUT('-');
      src++;
    } else if (UTF7_DIRECT(*src)) {
      UTF7_OUT(*src);
      src++;
    } else {
      unsigned int offset = 0, pair = 0;
      UTF7_OUT('+');
      while (src < end && !UTF7_DIRECT(*src)) {
        pair = (pair << 16) | *src;
        offset += 16;
        while (offset >= 6) {
          offset -= 6;
          UTF7_OUT(base64[(pair >> offset) & 0x3f]);
        }
        src++;
      }
      if (offset) {
        /* No padded sextet without room for the '-' as well (Windows). */
        if (dstlen > 0 && pos + 1 >= dstlen)
          return -1;
        pair <<= (6 - offset);
        UTF7_OUT(base64[pair & 0x3f]);
      }
      UTF7_OUT('-'); /* Windows always ends the base64 run explicitly */
    }
  }
  return pos;
#undef UTF7_OUT
#undef UTF7_DIRECT
}
int W32API MultiByteToWideChar(DWORD cp, DWORD flags, const char *src, int n,
                               WCHAR *out, int cap) {
  if (cp == 65000) {
    if (!src || !n || cap < 0 || (!out && cap)) {
      SetLastError(87);
      return 0;
    }
    if (flags) {
      SetLastError(1004);
      return 0;
    }
    if (n < 0)
      n = (int)w32_strlen(src) + 1;
    int len = utf7_to_wide(src, n, out, cap);
    if (len < 0) {
      SetLastError(122);
      return 0;
    }
    return len;
  }
  if (cp == 65001) {
    if (!src || !n || cap < 0 || (!out && cap)) {
      SetLastError(87);
      return 0;
    }
    if (flags & ~(1u | 2u | 4u | 8u)) {
      SetLastError(1004);
      return 0;
    }
    if (n < 0)
      n = (int)w32_strlen(src) + 1;
    BOOL bad, overflow;
    int len = utf8_to_wide(src, n, cap ? out : 0, cap, &bad, &overflow);
    if (overflow) { /* Wine: STATUS_BUFFER_TOO_SMALL wins */
      SetLastError(122);
      return 0;
    }
    if (bad && (flags & 8u)) { /* MB_ERR_INVALID_CHARS */
      SetLastError(1113);
      return 0;
    }
    return len;
  }
  const WCHAR *table = page(cp);
  if (!table || !src || !n || cap < 0 || (!out && cap)) {
    SetLastError(87);
    return 0;
  }
  if (flags & ~(1u | 2u | 4u | 8u) || ((flags & 1) && (flags & 2))) {
    SetLastError(1004);
    return 0;
  }
  /* Composite and glyph conversions need multicodepoint mappings. Refuse
   * rather than silently claiming those distinct modes. */
  if (flags & (2u | 4u)) {
    static volatile ULONG once;
    if (!__atomic_exchange_n(&once,1,__ATOMIC_RELAXED))
      w32_diag("stub","kernel32.dll","MultiByteToWideChar composite/glyph flags");
    SetLastError(1004);
    return 0;
  }
  if (n < 0)
    n = (int)w32_strlen(src) + 1;
  if (!cap)
    return n;
  /* fx-bc-w32q round 4: a short buffer is filled up to its size before the
   * error, as Windows does (Wine 10.0 kernelbase/locale.c mbstowcs_sbcs and
   * wcstombs_sbcs: "buffer too small: fill it up to dstlen and return
   * error"); Wine's pager forwards truncated notification text so. */
  int result = n;
  if (cap < n) {
    n = cap;
    result = 0;
  }
  for (int i = 0; i < n; i++) {
    uint8_t c = (uint8_t)src[i];
    out[i] = c < 128 ? c : table[c - 128];
  }
  if (!result)
    SetLastError(122);
  return result;
}
#include "compositions.h"
static WCHAR k32_compose(WCHAR base, WCHAR mark) {
  unsigned lo = 0, hi = sizeof(k32_compositions) / sizeof(k32_compositions[0]);
  uint32_t key = (uint32_t)base << 16 | mark;
  while (lo < hi) {
    unsigned mid = (lo + hi) / 2;
    uint32_t at = (uint32_t)k32_compositions[mid][0] << 16 | k32_compositions[mid][1];
    if (at == key)
      return k32_compositions[mid][2];
    if (at < key)
      lo = mid + 1;
    else
      hi = mid;
  }
  return 0;
}
/* The byte of an SBCS page for a character, -1 when the page has none. */
static int sbcs_byte(const WCHAR *table, WCHAR wch) {
  if (table == ciuki_ansi_1252)
    return ciuki_ansi_byte(ciuki_system_ansi_page(), wch);
  if (wch < 128)
    return wch;
  for (int j = 0; j < 128; j++)
    if (table[j] == wch)
      return j + 128;
  return -1;
}
int W32API WideCharToMultiByte(DWORD cp, DWORD flags, const WCHAR *src, int n,
                               char *out, int cap, const char *def,
                               BOOL *used) {
  if (cp == 65000) {
    if (!src || !n || cap < 0 || (!out && cap) || def || used) {
      SetLastError(87);
      return 0;
    }
    if (flags) {
      SetLastError(1004);
      return 0;
    }
    if (n < 0) {
      n = 0;
      while (src[n])
        n++;
      n++;
    }
    int len = wide_to_utf7(src, n, out, cap);
    if (len < 0) {
      SetLastError(122);
      return 0;
    }
    return len;
  }
  if (cp == 65001) {
    if (!src || !n || cap < 0 || (!out && cap)) {
      SetLastError(87);
      return 0;
    }
    if (flags & ~(0x10u | 0x20u | 0x40u | 0x80u | 0x200u | 0x400u)) {
      SetLastError(1004);
      return 0;
    }
    if (used)
      *used = 0;
    if (n < 0) {
      n = 0;
      while (src[n])
        n++;
      n++;
    }
    BOOL bad, overflow;
    int len = wide_to_utf8(src, n, cap ? out : 0, cap, &bad, &overflow);
    if (overflow) {
      SetLastError(122);
      return 0;
    }
    if (bad && (flags & 0x80u)) { /* WC_ERR_INVALID_CHARS */
      SetLastError(1113);
      return 0;
    }
    if (bad && used)
      *used = 1;
    (void)def;
    return len;
  }
  const WCHAR *table = page(cp);
  if (!table || !src || !n || cap < 0 || (!out && cap)) {
    SetLastError(87);
    return 0;
  }
  /* fx-inst-engines: the flags Wine 10.0 accepts for every code page
   * (kernelbase/locale.c WideCharToMultiByte: WC_DISCARDNS, WC_SEPCHARS,
   * WC_DEFAULTCHAR, WC_ERR_INVALID_CHARS, WC_COMPOSITECHECK,
   * WC_NO_BEST_FIT_CHARS). The statically linked Microsoft C runtime builds
   * its case tables at start-up through __crtLCMapStringA, which ends in
   * WideCharToMultiByte(cp, WC_COMPOSITECHECK | WC_SEPCHARS, ...); refused,
   * its setSBUpLow keeps an uninitialised upper-case vector and _mbsupr
   * turns lower-case letters into stack bytes (Setup Factory 5: MakeUpper
   * cut "%ProgramFiles%" to "%P"). */
  if (flags & ~(0x10u | 0x20u | 0x40u | 0x80u | 0x200u | 0x400u)) {
    SetLastError(1004);
    return 0;
  }
  if (n < 0) {
    n = 0;
    while (src[n])
      n++;
    n++;
  }
  /* A short buffer is filled first (Wine wcstombs_sbcs, wcstombs_sbcs_slow). */
  int pos = 0;
  BOOL replace = 0;
  const char fallback = def ? *def : '?';
  for (int i = 0; i < n; i++) {
    int c = -1, skip = 0;
    /* WC_COMPOSITECHECK (Wine wcstombs_sbcs_slow): a base and a following
     * non-spacing character that compose to a character of the page become
     * that byte; otherwise WC_DEFAULTCHAR gives the default character for
     * both, WC_DISCARDNS drops the non-spacing one, and WC_SEPCHARS (the
     * default) converts them separately. */
    if ((flags & 0x200u) && i + 1 < n) {
      WCHAR composed = k32_compose(src[i], src[i + 1]);
      if (composed) {
        c = sbcs_byte(table, composed);
        if (c >= 0)
          skip = 1;
        else if (flags & 0x40u) {
          c = (uint8_t)fallback;
          replace = 1;
          skip = 1;
        } else if (flags & 0x10u)
          skip = 1;
      }
    }
    if (c < 0) {
      c = sbcs_byte(table, src[i]);
      if (c < 0) {
        c = (uint8_t)fallback;
        replace = 1;
      }
    }
    i += skip;
    if (cap) {
      if (pos == cap) {
        if (used)
          *used = replace;
        SetLastError(122);
        return 0;
      }
      out[pos] = (char)c;
    }
    pos++;
  }
  if (used)
    *used = replace;
  return pos;
}
int k32_path(const char *src, char out[778]) {
  if (!src) {
    SetLastError(87);
    return 0;
  }
  DWORD at = 0, n = 0;
  /* fx-w32files item 4: the \\?\ prefix is not part of the name it
   * passes to the file system (Microsoft Learn "Naming Files, Paths, and
   * Namespaces"); the kernel's own limit applies to what follows. */
  DWORD limit = src[0] == '\\' && src[1] == '\\' && src[2] == '?' && src[3] == '\\' ? 263 : 259;
  for (; src[n]; n++) {
    if (n >= limit || at > 778 - 4) {
      SetLastError(206);
      return 0;
    }
    WCHAR c =
        (uint8_t)src[n] < 128 ? (uint8_t)src[n] : cp1252[(uint8_t)src[n] - 128];
    if (c < 128)
      out[at++] = (char)c;
    else if (c < 2048) {
      out[at++] = (char)(0xc0 | (c >> 6));
      out[at++] = (char)(0x80 | (c & 63));
    } else {
      out[at++] = (char)(0xe0 | (c >> 12));
      out[at++] = (char)(0x80 | ((c >> 6) & 63));
      out[at++] = (char)(0x80 | (c & 63));
    }
  }
  out[at] = 0;
  return 1;
}
int k32_from_utf8(const char *src, char *out, DWORD cap) {
  DWORD n = 0;
  while (*src) {
    DWORD c = (uint8_t)*src++;
    if (c >= 0xc0 && c < 0xe0) {
      DWORD b = (uint8_t)*src++;
      if ((b & 0xc0) != 0x80)
        return 0;
      c = ((c & 31) << 6) | (b & 63);
    } else if (c >= 0xe0 && c < 0xf0) {
      DWORD b = (uint8_t)*src++;
      if ((b & 0xc0) != 0x80)
        return 0;
      DWORD d = (uint8_t)*src++;
      if ((d & 0xc0) != 0x80)
        return 0;
      c = ((c & 15) << 12) | ((b & 63) << 6) | (d & 63);
    } else if (c >= 128)
      return 0;
    int b = c < 128 ? (int)c : -1;
    if (b < 0)
      for (int i = 0; i < 128; i++)
        if (cp1252[i] == c) {
          b = i + 128;
          break;
        }
    if (b < 0 || n + 1 >= cap)
      return 0;
    out[n++] = (char)b;
  }
  if (n >= cap)
    return 0;
  out[n] = 0;
  return 1;
}
/* fx-wormsauto: the lstr family survives a NULL (or null-page) string the
 * way Windows' does: lstrcpy, lstrcat and lstrcpyn trap the fault and return
 * NULL with ERROR_INVALID_PARAMETER, lstrlen answers 0, lstrcmp/lstrcmpi
 * order NULL before any string (Microsoft Learn, lstrcpyA: "lstrcpy uses
 * structured exception handling to avoid access violations"; Wine 10.0
 * kernelbase/string.c lstrcpyA/lstrcatA/lstrcpynA __TRY/__EXCEPT_PAGE_FAULT,
 * kernel32 lstrcmpA). The Worms Armageddon InstallShield 5.76 engine calls
 * lstrcpyA(buffer, NULL) on its folder page and crashed in w32_copy. */
static int bad_text(const void *p) { return (uintptr_t)p < 0x10000u; }
static char *lstr_fault(void) {
  SetLastError(87);
  return 0;
}
int W32API lstrlenA(const char *s) { return bad_text(s) ? 0 : (int)w32_strlen(s); }
char *W32API lstrcpyA(char *d, const char *s) {
  if (bad_text(d) || bad_text(s))
    return lstr_fault();
  w32_copy(d, s, w32_strlen(s) + 1);
  return d;
}
char *W32API lstrcatA(char *d, const char *s) {
  if (bad_text(d) || bad_text(s))
    return lstr_fault();
  w32_copy(d + w32_strlen(d), s, w32_strlen(s) + 1);
  return d;
}
char *W32API lstrcpynA(char *d, const char *s, int n) {
  if (n > 0 && (bad_text(d) || bad_text(s)))
    return lstr_fault();
  if (n > 0) {
    int i = 0;
    while (s[i] && i + 1 < n) {
      d[i] = s[i];
      i++;
    }
    d[i] = 0;
  }
  return d;
}
int W32API lstrcmpA(const char *a, const char *b) {
  if (bad_text(a) || bad_text(b))
    return bad_text(a) && bad_text(b) ? 0 : bad_text(a) ? -1 : 1;
  return w32_strcmp(a, b);
}
int W32API lstrcmpiA(const char *a, const char *b) {
  if (bad_text(a) || bad_text(b))
    return bad_text(a) && bad_text(b) ? 0 : bad_text(a) ? -1 : 1;
  return w32_stricmp(a, b);
}
