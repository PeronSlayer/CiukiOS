/* SPDX-License-Identifier: MIT
 * Read-only Office 97 SummaryInformation, MS-CFB and MS-OLEPS.
 * Workers only. The metadata budget is bounded; other files keep generic tips.
 */
#ifndef CIUKI_OBJECT_SUMMARY_H
#define CIUKI_OBJECT_SUMMARY_H
#include "../desktop/input_text.h"
#include "../desktop/numeric_alt.h"
#include "model.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define FM_SUMMARY_BUDGET (16u * 1024u * 1024u)
struct fm_summary_job {
  struct fm_vfs fs;
  char path[FM_PATH], text[256];
  struct fm_meta meta;
};
static inline unsigned fs_sum16(const unsigned char *p) {
  return p[0] | (unsigned)p[1] << 8;
}
static inline uint32_t fs_sum32(const unsigned char *p) {
  return fs_sum16(p) | (uint32_t)fs_sum16(p + 2) << 16;
}
static inline int fm_summary_equal(const struct fm_meta *a,
                                   const struct fm_meta *b) {
  return a->dev == b->dev && a->ino == b->ino && a->size == b->size &&
         a->modified == b->modified && a->type == b->type;
}
struct fs_cfb {
  const unsigned char *data;
  size_t bytes, sector, sectors;
  uint32_t *fat;
  size_t fats;
};
static inline const unsigned char *fs_cfb_sector(const struct fs_cfb *c,
                                                 uint32_t sector) {
  return sector < c->sectors ? c->data + ((size_t)sector + 1) * c->sector
                             : NULL;
}
static inline uint32_t fs_cfb_next(const struct fs_cfb *c, uint32_t sector) {
  size_t per = c->sector / 4, part = sector / per;
  const unsigned char *p =
      part < c->fats ? fs_cfb_sector(c, c->fat[part]) : NULL;
  return p ? fs_sum32(p + 4 * (sector % per)) : UINT32_MAX;
}
static inline unsigned char *fs_cfb_stream(const struct fs_cfb *c,
                                           uint32_t sector, size_t bytes) {
  if (!bytes || bytes > c->bytes)
    return NULL;
  unsigned char *out = malloc(bytes);
  if (!out)
    return NULL;
  size_t at = 0;
  while (at < bytes) {
    const unsigned char *p = fs_cfb_sector(c, sector);
    if (!p) {
      free(out);
      return NULL;
    }
    size_t n = bytes - at;
    if (n > c->sector)
      n = c->sector;
    memcpy(out + at, p, n);
    at += n;
    sector = fs_cfb_next(c, sector);
  }
  if (sector != 0xfffffffeu) {
    free(out);
    return NULL;
  } /* cycles, overlong chains */
  return out;
}
static inline size_t fs_sum_string(const unsigned char *data, size_t bytes,
                                   unsigned codepage, char *out, size_t cap) {
  if (bytes < 8 || !cap)
    return 0;
  unsigned type = fs_sum32(data), count = fs_sum32(data + 4);
  data += 8;
  bytes -= 8;
  int wide = type == 31 || (type == 30 && codepage == 1200);
  if (type != 30 && type != 31)
    return 0;
  if (type == 31) {
    if (count > bytes / 2)
      return 0;
    bytes = (size_t)count * 2;
  } else {
    if (count > bytes)
      return 0;
    bytes = count;
  }
  if (!wide && codepage != 1252 && codepage != 65001)
    return 0;
  size_t at = 0;
  if (codepage == 65001 && !wide) {
    while (at + 1 < cap && at < bytes && data[at]) {
      out[at] = (char)data[at];
      at++;
    }
    while (at && at < bytes && (data[at] & 0xc0) == 0x80)
      at--;
  } else
    for (size_t k = 0; k < bytes;) {
      unsigned ch = data[k++];
      if (wide) {
        if (k >= bytes)
          break;
        ch |= (unsigned)data[k++] << 8;
        if (ch >= 0xd800 && ch <= 0xdbff && k + 1 < bytes) {
          unsigned low = fs_sum16(data + k);
          if (low < 0xdc00 || low > 0xdfff)
            break;
          ch = 0x10000 + ((ch - 0xd800) << 10) + (low - 0xdc00);
          k += 2;
        }
      } else if (ch >= 128)
        ch = ciuki_alt_cp1252[ch - 128];
      if (!ch)
        break;
      if (ch < 32)
        ch = ' ';
      char encoded[5];
      unsigned n = ciuki_input_utf8(ch, encoded);
      if (!n || at + n >= cap)
        break;
      memcpy(out + at, encoded, n);
      at += n;
    }
  out[at] = 0;
  return at;
}
static inline void fs_sum_properties(const unsigned char *data, size_t bytes,
                                     char out[256]) {
  static const unsigned char format[] = {0xe0, 0x85, 0x9f, 0xf2, 0xf9, 0x4f,
                                         0x68, 0x10, 0xab, 0x91, 8,    0,
                                         0x2b, 0x27, 0xb3, 0xd9};
  if (bytes < 48 || fs_sum16(data) != 0xfffe)
    return;
  unsigned sections = fs_sum32(data + 24);
  if (!sections || sections > (bytes - 28) / 20)
    return;
  for (unsigned s = 0; s < sections; s++) {
    const unsigned char *record = data + 28 + 20 * s;
    if (memcmp(record, format, 16))
      continue;
    size_t off = fs_sum32(record + 16);
    if (off > bytes || bytes - off < 8)
      continue;
    const unsigned char *p = data + off;
    size_t size = fs_sum32(p);
    unsigned count = fs_sum32(p + 4);
    if (size < 8 || size > bytes - off || count > (size - 8) / 8)
      continue;
    unsigned cp = 1252;
    for (unsigned k = 0; k < count; k++)
      if (fs_sum32(p + 8 + 8 * k) == 1) {
        size_t v = fs_sum32(p + 12 + 8 * k);
        if (v <= size && size - v >= 6 && fs_sum32(p + v) == 2)
          cp = fs_sum16(p + v + 4);
      }
    char author[112] = {0}, subject[112] = {0};
    for (unsigned k = 0; k < count; k++) {
      unsigned id = fs_sum32(p + 8 + 8 * k);
      size_t v = fs_sum32(p + 12 + 8 * k);
      if (v > size || size - v < 8)
        continue;
      if (id == 3)
        fs_sum_string(p + v, size - v, cp, subject, sizeof(subject));
      if (id == 4)
        fs_sum_string(p + v, size - v, cp, author, sizeof(author));
    }
    if (author[0] || subject[0])
      snprintf(out, 256, "%s%s%s%s%s", author[0] ? "Author: " : "", author,
               author[0] && subject[0] ? "; " : "",
               subject[0] ? "Subject: " : "", subject);
    return;
  }
}
static inline void fm_summary_decode(const unsigned char *data, size_t bytes,
                                     char out[256]) {
  static const unsigned char magic[] = {0xd0, 0xcf, 0x11, 0xe0,
                                        0xa1, 0xb1, 0x1a, 0xe1};
  out[0] = 0;
  if (bytes < 512 || memcmp(data, magic, 8) || fs_sum16(data + 28) != 0xfffe ||
      fs_sum16(data + 32) != 6)
    return;
  unsigned shift = fs_sum16(data + 30), version = fs_sum16(data + 26);
  if (!((version == 3 && shift == 9) || (version == 4 && shift == 12)))
    return;
  struct fs_cfb c = {.data = data,
                     .bytes = bytes,
                     .sector = (size_t)1 << shift,
                     .fats = fs_sum32(data + 44)};
  if (bytes < c.sector || bytes % c.sector)
    return;
  c.sectors = bytes / c.sector - 1;
  if (!c.fats || c.fats > c.sectors || fs_sum32(data + 56) != 4096)
    return;
  c.fat = calloc(c.fats, sizeof(*c.fat));
  if (!c.fat)
    return;
  size_t used = 0;
  for (unsigned k = 0; k < 109 && used < c.fats; k++)
    c.fat[used++] = fs_sum32(data + 76 + 4 * k);
  uint32_t difat = fs_sum32(data + 68);
  for (size_t hops = 0; used < c.fats && hops < c.sectors; hops++) {
    const unsigned char *p = fs_cfb_sector(&c, difat);
    if (!p)
      break;
    for (size_t k = 0; k < c.sector / 4 - 1 && used < c.fats; k++)
      c.fat[used++] = fs_sum32(p + 4 * k);
    difat = fs_sum32(p + c.sector - 4);
  }
  if (used != c.fats) {
    free(c.fat);
    return;
  }
  uint32_t dir = fs_sum32(data + 48), scan = dir;
  size_t blocks = 0;
  while (scan != 0xfffffffeu && blocks < c.sectors && fs_cfb_sector(&c, scan)) {
    blocks++;
    scan = fs_cfb_next(&c, scan);
  }
  unsigned char *directory =
      scan == 0xfffffffeu ? fs_cfb_stream(&c, dir, blocks * c.sector) : NULL;
  unsigned char *summary = NULL, *mini = NULL, *minifat = NULL;
  if (!directory || directory[66] != 5)
    goto done;
  size_t entries = blocks * c.sector / 128;
  uint32_t *stack = malloc(entries * sizeof(*stack));
  if (!stack)
    goto done;
  size_t depth = 0, hops = 0;
  stack[depth++] = fs_sum32(directory + 76);
  while (depth && hops++ < entries) {
    uint32_t i = stack[--depth];
    if (i == UINT32_MAX)
      continue;
    if (i >= entries)
      break;
    const unsigned char *e = directory + (size_t)i * 128;
    uint32_t left = fs_sum32(e + 68), right = fs_sum32(e + 72);
    if (left != UINT32_MAX && depth < entries)
      stack[depth++] = left;
    if (right != UINT32_MAX && depth < entries)
      stack[depth++] = right;
    static const char name[] = "\005SummaryInformation";
    int match = e[66] == 2 && fs_sum16(e + 64) == sizeof(name) * 2;
    for (size_t k = 0; match && k < sizeof(name); k++)
      if (fs_sum16(e + 2 * k) != (unsigned char)name[k])
        match = 0;
    if (!match)
      continue;
    size_t size = fs_sum32(e + 120);
    uint32_t start = fs_sum32(e + 116);
    if (fs_sum32(e + 124) || size < 48 || size > 65536)
      break;
    if (size >= 4096)
      summary = fs_cfb_stream(&c, start, size);
    else {
      size_t mini_size = fs_sum32(directory + 120),
             fat_size = (size_t)fs_sum32(data + 64) * c.sector;
      if (fs_sum32(directory + 124) || mini_size > bytes || fat_size > bytes)
        break;
      mini = fs_cfb_stream(&c, fs_sum32(directory + 116), mini_size);
      minifat = fs_cfb_stream(&c, fs_sum32(data + 60), fat_size);
      summary = malloc(size);
      if (!mini || !minifat || !summary)
        break;
      size_t at = 0;
      while (at < size) {
        if (start >= mini_size / 64 || start >= fat_size / 4) {
          free(summary);
          summary = NULL;
          break;
        }
        size_t n = size - at;
        if (n > 64)
          n = 64;
        memcpy(summary + at, mini + (size_t)start * 64, n);
        at += n;
        start = fs_sum32(minifat + (size_t)start * 4);
      }
      if (start != 0xfffffffeu) {
        free(summary);
        summary = NULL;
      }
    }
    if (summary)
      fs_sum_properties(summary, size, out);
    break;
  }
  free(stack);
done:
  free(summary);
  free(mini);
  free(minifat);
  free(directory);
  free(c.fat);
}
static inline void fm_summary_read(struct fm_summary_job *job) {
  const struct fm_vfs *fs = &job->fs;
  struct fm_meta before, after;
  job->text[0] = 0;
  if (!fs->stat_path || !fs->open || !fs->read || !fs->close ||
      fs->stat_path(fs->ctx, job->path, &before) ||
      !fm_summary_equal(&job->meta, &before) || before.size < 512 ||
      before.size > FM_SUMMARY_BUDGET)
    return;
  int fd = fs->open(fs->ctx, job->path, 0);
  if (fd < 0)
    return;
  unsigned char *data = malloc((size_t)before.size);
  size_t at = 0;
  while (data && at < before.size) {
    unsigned n = (unsigned)(before.size - at);
    if (n > 65536)
      n = 65536;
    int r = fs->read(fs->ctx, fd, data + at, n);
    if (r <= 0 || (unsigned)r > n)
      break;
    at += (unsigned)r;
  }
  fs->close(fs->ctx, fd);
  if (data && at == before.size && !fs->stat_path(fs->ctx, job->path, &after) &&
      fm_summary_equal(&before, &after))
    fm_summary_decode(data, at, job->text);
  free(data);
}
#endif
