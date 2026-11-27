/* SPDX-License-Identifier: MIT */
#include "../../../apps/files/object_summary.h"
#include "object_summary_fixtures.h"
#include <assert.h>
static unsigned char *source;
static size_t source_bytes, position;
static int changed, closed;
static int fs_stat(void *ctx, const char *path, struct fm_meta *meta) {
  (void)ctx;
  assert(!strcmp(path, "/doc.doc"));
  *meta = (struct fm_meta){.type = FM_FILE,
                           .size = source_bytes,
                           .dev = 1,
                           .ino = 2,
                           .modified = changed && closed ? 8 : 7};
  return 0;
}
static int fs_open(void *ctx, const char *path, int write) {
  (void)ctx;
  assert(!strcmp(path, "/doc.doc") && !write);
  position = 0;
  closed = 0;
  return 3;
}
static int fs_read(void *ctx, int fd, void *out, unsigned n) {
  (void)ctx;
  assert(fd == 3);
  if (n > 37)
    n = 37;
  if (n > source_bytes - position)
    n = (unsigned)(source_bytes - position);
  memcpy(out, source + position, n);
  position += n;
  return (int)n;
}
static int fs_close(void *ctx, int fd) {
  (void)ctx;
  assert(fd == 3);
  closed = 1;
  return 0;
}
int main(void) {
  char text[256];
  for (int mini = 0; mini < 2; mini++) {
    size_t bytes;
    unsigned char *data = office_fixture(mini, &bytes);
    fm_summary_decode(data, bytes, text);
    assert(!strcmp(text, "Author: Tést; Subject: Retro OS"));
    struct fm_summary_job job = {.fs = {.stat_path = fs_stat,
                                        .open = fs_open,
                                        .read = fs_read,
                                        .close = fs_close},
                                 .path = "/doc.doc"};
    source = data;
    source_bytes = bytes;
    closed = changed = 0;
    assert(!fs_stat(NULL, job.path, &job.meta));
    fm_summary_read(&job);
    assert(!strcmp(job.text, text) && closed);
    changed = 1;
    closed = 0;
    fm_summary_read(&job);
    assert(!job.text[0] && closed);
    changed = 0;
    if (mini)
      office_put32(data + 1536 + 4, 0);
    else
      office_put32(data + 512 + 9 * 4, 2);
    fm_summary_decode(data, bytes, text);
    assert(!text[0]);
    free(data);
  }
  size_t bytes;
  unsigned char *data = office_fixture(0, &bytes);
  for (unsigned i = 0; i < 512; i++) {
    unsigned char before = data[i];
    data[i] ^= 0xff;
    fm_summary_decode(data, bytes, text);
    data[i] = before;
  }
  fm_summary_decode(data, 511, text);
  assert(!text[0]);
  free(data);
  puts("PASS fx-gaps-a Office SummaryInformation: FAT/mini FAT, CP1252 "
       "Unicode, short reads, changed identity, cycles and malformed headers");
}
