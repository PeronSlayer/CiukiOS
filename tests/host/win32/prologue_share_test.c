/* fx-safedisc round 7: ntdll's export prologue share (sdk/win32/ntdll/prologue.c).
 *   prologue_share_test lengths FILE   one hex byte sequence a line: "LENGTH KIND"
 *   prologue_share_test dll FILE       a PE32 DLL mapped by RVA: one line an export,
 *                                      then the totals
 *   prologue_share_test record         the loader record in a traced, an
 *                                      untraced and an unconfigured process
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _GNU_SOURCE
#include <w32/ldr.h>
#include <ciuki/abi.h>
#include "../../../sdk/win32/ntdll/prologue.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "prologue line %u: %s\n", __LINE__, #c); abort(); } } while (0)
_Thread_local struct w32_teb *w32_model_teb;

/* ---- the kernel's answer to the protect records ---- */
static uint32_t answer;
static unsigned calls;
static char payloads[8][209];
int32_t w32_ciuki_call(void *record, uint32_t n) {
  struct ciuki_w32_diagnostic *a = record;
  CHECK(n == sizeof(*a) && a->header.operation == W32_DIAGNOSTIC && a->kind == 1);
  CHECK(calls < 8);
  memcpy(payloads[calls], a->payload, sizeof(a->payload));
  payloads[calls][208] = 0;
  calls++;
  a->status = answer;
  return 0;
}

static int hexval(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static int lengths(const char *path) {
  FILE *f = fopen(path, "r");
  CHECK(f);
  char line[256];
  while (fgets(line, sizeof(line), f)) {
    uint8_t bytes[64];
    unsigned n = 0;
    for (char *p = line; p[0] && p[1] && n < sizeof(bytes);) {
      int h = hexval(p[0]), l = hexval(p[1]);
      if (h < 0 || l < 0) { p++; continue; }
      bytes[n++] = (uint8_t)(h << 4 | l);
      p += 2;
    }
    unsigned kind = 99, length = w32_x86_length(bytes, n, &kind);
    printf("%u %u\n", length, kind);
  }
  fclose(f);
  return 0;
}

static uint32_t u16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t u32(const uint8_t *p) { return u16(p) | u16(p + 2) << 16; }
/* Map FILE as the loader would: headers and each section at its RVA. */
static int dll(const char *path) {
  FILE *f = fopen(path, "rb");
  CHECK(f);
  CHECK(!fseek(f, 0, SEEK_END));
  long size = ftell(f);
  CHECK(size > 0x200 && size < (64l << 20));
  uint8_t *file = malloc((size_t)size);
  CHECK(file);
  rewind(f);
  CHECK(fread(file, 1, (size_t)size, f) == (size_t)size);
  fclose(f);
  uint32_t pe = u32(file + 60), sections = u16(file + pe + 6), optional = u16(file + pe + 20);
  const uint8_t *opt = file + pe + 24;
  CHECK(u16(opt) == 0x10b);
  static struct pe_image image;
  image.size = u32(opt + 56);
  image.headers = u32(opt + 60);
  image.image = calloc(1, image.size);
  CHECK(image.image && image.headers <= (uint32_t)size);
  memcpy(image.image, file, image.headers);
  for (unsigned d = 0; d < 16; d++) {
    image.dirs[d].rva = u32(opt + 96 + 8 * d);
    image.dirs[d].size = u32(opt + 100 + 8 * d);
  }
  CHECK(sections <= 96);
  image.section_count = (uint16_t)sections;
  for (unsigned k = 0; k < sections; k++) {
    const uint8_t *s = file + pe + 24 + optional + 40 * k;
    uint32_t vs = u32(s + 8), rva = u32(s + 12), raw = u32(s + 16), at = u32(s + 20);
    image.sections[k] = (struct pe_section){rva, vs > raw ? vs : raw, raw, at, u32(s + 36)};
    uint32_t copy = raw < vs || !vs ? raw : vs;
    CHECK(rva <= image.size && copy <= image.size - rva && at <= (uint32_t)size && copy <= (uint32_t)size - at);
    memcpy(image.image + rva, file + at, copy);
  }
  /* One line an export: the exports the share counts, with the same tests. */
  const uint8_t *e = image.image + image.dirs[0].rva;
  uint32_t functions = u32(e + 20), names = u32(e + 24), table = u32(e + 28), name_table = u32(e + 32), ordinals = u32(e + 36);
  for (uint32_t n = 0; n < names; n++) {
    uint32_t index = u16(image.image + ordinals + 2 * n);
    if (index >= functions) continue;
    uint32_t rva = u32(image.image + table + 4 * index);
    if (rva >= image.dirs[0].rva && rva - image.dirs[0].rva < image.dirs[0].size) continue;
    struct pe_image one = image;
    /* The same export alone: a one-name directory view of the image. */
    uint8_t *copy = malloc(image.size);
    CHECK(copy);
    memcpy(copy, image.image, image.size);
    uint8_t *ce = copy + image.dirs[0].rva;
    ce[24] = 1; ce[25] = ce[26] = ce[27] = 0;
    memcpy(copy + ordinals, image.image + ordinals + 2 * n, 2);
    one.image = copy;
    struct w32_prologue_share s;
    CHECK(w32_prologue_share(&one, &s) && s.exports == 1);
    printf("EXPORT %s %08x analysed=%u call=%u before=%u undecoded=%u\n", (const char *)image.image + u32(image.image + name_table + 4 * n),
           rva, s.analysed, s.call, s.before_stop, s.undecoded);
    free(copy);
  }
  struct w32_prologue_share s;
  CHECK(w32_prologue_share(&image, &s));
  printf("TOTAL exports=%u analysed=%u call=%u before=%u undecoded=%u\n", s.exports, s.analysed, s.call, s.before_stop, s.undecoded);
  free(image.image);
  free(file);
  return 0;
}

/* A synthetic image: an export directory and five named exports. */
static uint8_t synthetic[0x3000];
static struct pe_image synthetic_image(void) {
  memset(synthetic, 0, sizeof(synthetic));
  struct pe_image im = {0};
  im.image = synthetic;
  im.size = sizeof(synthetic);
  im.section_count = 2;
  im.sections[0] = (struct pe_section){0x1000, 0x1000, 0x1000, 0x400, 0x60000020u}; /* .text */
  im.sections[1] = (struct pe_section){0x2000, 0x1000, 0x1000, 0x1400, 0x40000040u}; /* .rdata */
  im.dirs[0] = (struct pe_directory){0x2000, 0x100};
  uint8_t *e = synthetic + 0x2000;
  const uint32_t functions = 6, names = 6;
  e[20] = functions; e[24] = names;
  e[28] = 0x40; e[29] = 0x20; /* AddressOfFunctions 0x2040 */
  e[32] = 0x80; e[33] = 0x20; /* AddressOfNames 0x2080 */
  e[36] = 0xc0; e[37] = 0x20; /* AddressOfNameOrdinals 0x20c0 */
  /* 0: a call as the third instruction (push ebp; mov ebp,esp; call rel32) */
  static const uint8_t c0[] = {0x55, 0x89, 0xe5, 0xe8, 0, 0, 0, 0, 0x5d, 0xc3};
  /* 1: ret first, then a call (decoded linearly: call yes, before a stop no) */
  static const uint8_t c1[] = {0xc3, 0xe8, 0, 0, 0, 0};
  /* 2: eight instructions without a call, then one (push ebp; mov ebp,esp;
   * push esi; push edi; push ebx; sub esp,10h; mov ecx,fs:[24h]; xor eax,eax;
   * call [0]) */
  static const uint8_t c2[] = {0x55, 0x89, 0xe5, 0x56, 0x57, 0x53, 0x83, 0xec, 0x10, 0x64, 0x8b, 0x0d, 0x24, 0, 0, 0, 0x31, 0xc0, 0xff, 0x15, 0, 0, 0, 0};
  /* 3: an indirect call through the import table, FF /2 with a 32-bit displacement */
  static const uint8_t c3[] = {0x6a, 0x00, 0xff, 0x15, 0x34, 0x12, 0, 0};
  /* 5: an undefined opcode (0F 0B is UD2, defined; 0F 04 is not) */
  static const uint8_t c5[] = {0x55, 0x0f, 0x04};
  const uint32_t at[6] = {0x1000, 0x1100, 0x1200, 0x1300, 0x2800 /* data in .rdata */, 0x1400};
  memcpy(synthetic + 0x1000, c0, sizeof(c0));
  memcpy(synthetic + 0x1100, c1, sizeof(c1));
  memcpy(synthetic + 0x1200, c2, sizeof(c2));
  memcpy(synthetic + 0x1300, c3, sizeof(c3));
  memcpy(synthetic + 0x1400, c5, sizeof(c5));
  for (unsigned k = 0; k < 6; k++) {
    uint32_t v = at[k];
    memcpy(synthetic + 0x2040 + 4 * k, &v, 4);
    uint32_t name = 0x20d0 + 8 * k;
    memcpy(synthetic + 0x2080 + 4 * k, &name, 4);
    synthetic[name] = (uint8_t)('a' + k);
    synthetic[0x20c0 + 2 * k] = (uint8_t)k;
  }
  return im;
}
static int record(void) {
  struct pe_image im = synthetic_image();
  struct w32_prologue_share s;
  CHECK(w32_prologue_share(&im, &s));
  CHECK(s.exports == 6 && s.analysed == 5 && s.call == 3 && s.before_stop == 2 && s.undecoded == 1);
  /* A forwarder: export 4's RVA moved inside the directory. */
  uint32_t forward = 0x2010;
  memcpy(synthetic + 0x2040 + 16, &forward, 4);
  CHECK(w32_prologue_share(&im, &s) && s.exports == 5 && s.analysed == 5);
  im = synthetic_image();
  /* Bounds: a directory past the image, and function counts past it. */
  struct pe_image bad = im;
  bad.dirs[0].rva = sizeof(synthetic) - 8;
  CHECK(!w32_prologue_share(&bad, &s) && !s.exports);
  synthetic[0x2000 + 20] = 0xff; synthetic[0x2000 + 21] = 0xff; synthetic[0x2000 + 22] = 0x7f;
  CHECK(!w32_prologue_share(&im, &s));
  im = synthetic_image();
  /* Unconfigured (answer 0): asked again at the next load, nothing measured. */
  answer = 0;
  w32_prologue_note(&im, "C:\\WINDOWS\\SYSTEM\\KERNEL32.DLL");
  CHECK(calls == 1 && !strcmp(payloads[0], "protect check=query module=ntdll.dll"));
  /* Traced: the query, then the record of this DLL; later DLLs only the record. */
  answer = CIUKI_W32_DIAG_PROTECT_TRACED;
  w32_prologue_note(&im, "user32.dll");
  CHECK(calls == 3 && !strcmp(payloads[1], "protect check=query module=ntdll.dll"));
  CHECK(!strcmp(payloads[2], "protect check=prologue-share:dll-user32.dll:exports-6:analysed-5:call-3:beforestop-2:undecoded-1:percent-60 module=ntdll.dll"));
  w32_prologue_note(&im, "advapi32.dll");   /* not a measured DLL */
  w32_prologue_note(&im, "Gdi32.dll");
  CHECK(calls == 4 && !strcmp(payloads[3], "protect check=prologue-share:dll-gdi32.dll:exports-6:analysed-5:call-3:beforestop-2:undecoded-1:percent-60 module=ntdll.dll"));
  struct pe_image none = im;
  none.dirs[0].rva = 0;
  w32_prologue_note(&none, "kernel32.dll");
  CHECK(calls == 5 && !strcmp(payloads[4], "protect check=prologue-share:dll-kernel32.dll:exports-none module=ntdll.dll"));
  /* Every payload is a kernel token line: "protect check=TOKEN module=ntdll.dll". */
  for (unsigned k = 0; k < calls; k++) {
    const char *t = payloads[k] + 14, *m = strstr(payloads[k], " module=ntdll.dll");
    CHECK(m && !m[17] && m - t <= 127);
    for (const char *p = t; p < m; p++)
      CHECK((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr("._-@?$:#", *p));
  }
  puts("PASS fx-safedisc round 7 prologue share: counts, forwarders, data exports, bounds, traced record and query");
  return 0;
}
static int untraced(void) {
  struct pe_image im = synthetic_image();
  answer = CIUKI_W32_DIAG_PROTECT_UNTRACED;
  w32_prologue_note(&im, "kernel32.dll");
  w32_prologue_note(&im, "user32.dll");
  w32_prologue_note(&im, "gdi32.dll");
  CHECK(calls == 1 && !strcmp(payloads[0], "protect check=query module=ntdll.dll"));
  puts("PASS fx-safedisc round 7 prologue share untraced: one query, no measurement");
  return 0;
}
int main(int argc, char **argv) {
  if (argc == 3 && !strcmp(argv[1], "lengths")) return lengths(argv[2]);
  if (argc == 3 && !strcmp(argv[1], "dll")) return dll(argv[2]);
  if (argc == 2 && !strcmp(argv[1], "record")) return record();
  if (argc == 2 && !strcmp(argv[1], "untraced")) return untraced();
  fprintf(stderr, "usage\n");
  return 2;
}
