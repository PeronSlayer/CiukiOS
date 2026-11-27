/* fx-gap61 w32r4: custom MMIO I/O procedures, mmioSetBuffer, mmioSendMessage
 * and mmioRename on the production mmio.c (included) over host files with
 * small integer handles (MMIOINFO.adwInfo[0] holds a 32-bit file handle).
 * Checks follow Wine 10.0 dlls/winmm/tests/mmio.c (test_mmioSetBuffer,
 * test_mmioOpen_fourcc, test_riff_write) and dlls/winmm/mmio.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/audio/mmio.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c);              \
      failures++;                                                              \
    }                                                                          \
  } while (0)
static long live;
void *wa_alloc(uint32_t n) {
  void *p = calloc(1, n);
  if (p)
    live++;
  return p;
}
void wa_free(void *p) {
  if (p)
    live--;
  free(p);
}
/* ---- host files: handle = slot + 1 ---- */
static FILE *files[32];
static FILE *file_of(HANDLE h) {
  uintptr_t i = (uintptr_t)h;
  return i && i <= 32 ? files[i - 1] : 0;
}
HANDLE wa_file_open_mode(const void *name, int wide, uint32_t access, uint32_t disposition) {
  (void)wide;
  FILE *f = fopen(name, disposition == 2 ? "w+b" : (access & 0x40000000u) ? "r+b" : "rb");
  if (!f)
    return K32_INVALID;
  for (unsigned i = 0; i < 32; i++)
    if (!files[i]) {
      files[i] = f;
      return (HANDLE)(uintptr_t)(i + 1);
    }
  fclose(f);
  return K32_INVALID;
}
HANDLE wa_file_open(const void *name, int wide) { return wa_file_open_mode(name, wide, 0x80000000u, 3); }
DWORD W32API SetFilePointer(HANDLE h, LONG off, LONG *high, DWORD how) {
  (void)high;
  FILE *f = file_of(h);
  if (!f || fseek(f, off, how == 0 ? SEEK_SET : how == 1 ? SEEK_CUR : SEEK_END))
    return ~0u;
  return (DWORD)ftell(f);
}
BOOL W32API ReadFile(HANDLE h, void *p, DWORD n, DWORD *done, OVERLAPPED *o) {
  (void)o;
  FILE *f = file_of(h);
  *done = f ? (DWORD)fread(p, 1, n, f) : 0;
  return f && !ferror(f);
}
BOOL W32API WriteFile(HANDLE h, const void *p, DWORD n, DWORD *done, OVERLAPPED *o) {
  (void)o;
  FILE *f = file_of(h);
  *done = f ? (DWORD)fwrite(p, 1, n, f) : 0;
  if (f)
    fflush(f);
  return f && *done == n;
}
DWORD W32API GetFileSize(HANDLE h, DWORD *high) {
  FILE *f = file_of(h);
  if (high)
    *high = 0;
  long at = ftell(f);
  fseek(f, 0, SEEK_END);
  long end = ftell(f);
  fseek(f, at, SEEK_SET);
  return (DWORD)end;
}
BOOL W32API CloseHandle(HANDLE h) {
  FILE *f = file_of(h);
  if (!f)
    return 0;
  files[(uintptr_t)h - 1] = 0;
  return fclose(f) == 0;
}
BOOL W32API MoveFileA(const char *from, const char *to) { return rename(from, to) == 0; }

#define FOURCC(a, b, c, d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)
#define FOURCC_XYZ FOURCC('X', 'Y', 'Z', ' ')
#define FOURCC_TST FOURCC('T', 'S', 'T', ' ')
static char dir[512];
static void path(char *out, const char *name) { snprintf(out, 600, "%s/%s", dir, name); }

/* ---- Wine test_mmioSetBuffer ---- */
static void set_buffer(const char *file) {
  char buf[256];
  struct mmioinfo m = {0};
  m.fourcc = file ? FOURCC_DOS : FOURCC_MEM;
  m.buffer_bytes = sizeof(buf);
  m.buffer = buf;
  memset(buf, 0, sizeof(buf));
  uintptr_t h = mmioOpenA((char *)file, &m, 0);
  CHECK(h);
  memset(&m, 0, sizeof(m));
  CHECK(!mmioGetInfo(h, &m, 0));
  CHECK(m.flags == 0 && m.error == 0 && m.fourcc == (file ? FOURCC_DOS : FOURCC_MEM));
  CHECK(m.buffer_bytes == sizeof(buf) && m.buffer == buf && m.next == buf && m.write_end == buf + sizeof(buf));
  if (!file)
    CHECK(m.read_end == buf + sizeof(buf));
  CHECK(mmioSeek(h, 0, 1) == 0);
  CHECK(mmioSetBuffer(h, 0, 0, 0) == 0);
  memset(&m, 0, sizeof(m));
  CHECK(!mmioGetInfo(h, &m, 0));
  CHECK(m.flags == 0 && m.buffer_bytes == 0 && !m.buffer && m.next == m.buffer && m.read_end == m.buffer &&
        m.write_end == m.buffer && m.buffer_offset == 0 && m.disk_offset == 0);
  CHECK(mmioSeek(h, 0, 1) == 0);
  CHECK(mmioSetBuffer(h, 0, 0, 0x10000u /* MMIO_ALLOCBUF */) == 0);
  memset(&m, 0, sizeof(m));
  CHECK(!mmioGetInfo(h, &m, 0));
  CHECK(m.flags == 0 && m.buffer_bytes == 0 && !m.buffer);
  CHECK(mmioSetBuffer(h, buf, 0, 0x10000u) == 0);
  memset(&m, 0, sizeof(m));
  CHECK(!mmioGetInfo(h, &m, 0));
  CHECK(m.flags == 0 && m.buffer_bytes == 0 && m.buffer == buf && m.next == buf && m.read_end == buf &&
        m.write_end == buf);
  CHECK(mmioSetBuffer(h, 0, 256, 1u | 0x10000u /* MMIO_WRITE|MMIO_ALLOCBUF: uFlags are ignored */) == 0);
  memset(&m, 0, sizeof(m));
  CHECK(!mmioGetInfo(h, &m, 0));
  CHECK(m.flags == 0x10000u && m.buffer_bytes == 256 && m.buffer && m.buffer != buf && m.next == m.buffer &&
        m.write_end == m.buffer + 256 && m.buffer_offset == 0);
  if (!file)
    CHECK(m.read_end == m.buffer);
  CHECK(mmioSeek(h, 0, 1) == 0);
  if (file) { /* the new window reads the file through the caller's buffer */
    char got[4] = {0};
    CHECK(mmioRead(h, got, 4) == 4 && !memcmp(got, "RIFF", 4));
    CHECK(mmioSetBuffer(h, 0, 0, 0) == 0 && mmioRead(h, got, 4) == 4 && mmioSeek(h, 0, 1) == 8);
  }
  CHECK(mmioClose(h, 0) == 0);
  CHECK(mmioSetBuffer(h, 0, 0, 0) == 5);
}

/* ---- Wine test_mmioOpen_fourcc ---- */
static unsigned seeks_seen, opens;
static intptr_t W32API test_proc(struct mmioinfo *info, uint32_t message, intptr_t p1, intptr_t p2) {
  (void)p1, (void)p2;
  switch (message) {
  case 3: /* MMIOM_OPEN */
    opens++;
    if (info->fourcc == FOURCC_DOS)
      info->fourcc = FOURCC('F', 'A', 'I', 'L');
    for (unsigned i = 0; i < 3; i++)
      CHECK(info->info[i] == 0);
    return 0;
  case 2: /* MMIOM_SEEK */
    info->info[1]++;
    info->disk_offset = (int32_t)0xdeadbeef;
    seeks_seen++;
    return 0;
  default:
    return 0;
  }
}
static void open_fourcc(void) {
  char name[] = "file+name.xyz+one.two";
  CHECK(mmioStringToFOURCCA("xyz", 0x10) == FOURCC_XYZ); /* padded with spaces */
  CHECK(mmioInstallIOProcA(FOURCC_DOS, (uintptr_t)test_proc, 0x10000u) == (uintptr_t)test_proc);
  CHECK(mmioInstallIOProcA(FOURCC_XYZ, (uintptr_t)test_proc, 0x10000u) == (uintptr_t)test_proc);
  CHECK(mmioInstallIOProcA(FOURCC_XYZ, 0, 0x40000u /* MMIO_FINDPROC */) == (uintptr_t)test_proc);
  struct mmioinfo m = {0};
  uintptr_t h = mmioOpenA(name, &m, 0);
  memset(&m, 0, sizeof(m));
  mmioGetInfo(h, &m, 0);
  CHECK(h && m.fourcc == FOURCC_XYZ && m.proc == (uintptr_t)test_proc && m.info[1] == 0 && m.disk_offset == 0);
  CHECK(mmioInstallIOProcA(FOURCC_XYZ, 0, 0x20000u /* REMOVEPROC */) == 0); /* in use */
  CHECK(mmioClose(h, 0) == 0);
  h = mmioOpenA(name, 0, 0);
  memset(&m, 0, sizeof(m));
  mmioGetInfo(h, &m, 0);
  CHECK(h && m.fourcc == FOURCC_XYZ && m.proc == (uintptr_t)test_proc && m.info[1] == 0 && m.disk_offset == 0);
  CHECK(mmioClose(h, 0) == 0 && seeks_seen == 0 && opens == 2);
  CHECK(mmioInstallIOProcA(FOURCC_XYZ, 0, 0x20000u) == (uintptr_t)test_proc);
  memset(&m, 0, sizeof(m));
  h = mmioOpenA(name, &m, 0);
  CHECK(!h && m.error == 257 /* MMIOERR_FILENOTFOUND */);
  CHECK(mmioClose(h, 0) == 5);
  /* An explicit DOS FOURCC finds the installed DOS procedure, which renames it. */
  memset(&m, 0, sizeof(m));
  m.fourcc = FOURCC_DOS;
  h = mmioOpenA(name, &m, 0);
  memset(&m, 0, sizeof(m));
  mmioGetInfo(h, &m, 0);
  CHECK(h && m.fourcc == FOURCC('F', 'A', 'I', 'L') && seeks_seen == 0);
  CHECK(mmioClose(h, 0) == 0);
  CHECK(mmioInstallIOProcA(FOURCC_DOS, 0, 0x20000u) == (uintptr_t)test_proc);
  /* The built-in procedures stay and are found; they are never removed. */
  uintptr_t dos = mmioInstallIOProcA(FOURCC_DOS, 0, 0x40000u), mem = mmioInstallIOProcW(FOURCC_MEM, 0, 0x40000u);
  CHECK(dos && mem && dos != mem && dos != (uintptr_t)test_proc);
  CHECK(mmioInstallIOProcA(FOURCC_DOS, 0, 0x20000u) == 0 && mmioInstallIOProcA(FOURCC_DOS, 0, 0x40000u) == dos);
  CHECK(mmioInstallIOProcA(FOURCC_TST, 0, 0x40000u) == 0 && mmioInstallIOProcA(FOURCC_TST, 0, 0x10000u) == 0);
  CHECK(mmioInstallIOProcA(FOURCC_TST, 0, 0) == 0);
}

/* ---- an application procedure over memory: RIFF write/read through it ---- */
static uint8_t store[4096];
static int32_t store_size;
static unsigned user_messages, renames;
static intptr_t last_user[2];
static const char *renamed_from, *renamed_to;
static intptr_t W32API memory_proc(struct mmioinfo *info, uint32_t message, intptr_t p1, intptr_t p2) {
  switch (message) {
  case 3:
    if (info->flags & 0x1000u)
      store_size = 0;
    info->disk_offset = 0;
    return 0;
  case 4:
    return 0;
  case 0: { /* MMIOM_READ */
    int32_t n = (int32_t)p2;
    if (n > store_size - info->disk_offset)
      n = store_size - info->disk_offset;
    if (n < 0)
      n = 0;
    memcpy((void *)p1, store + info->disk_offset, (size_t)n);
    info->disk_offset += n;
    return n;
  }
  case 1:
  case 5: /* MMIOM_WRITE, MMIOM_WRITEFLUSH */
    if (info->disk_offset + p2 > (intptr_t)sizeof(store))
      return -1;
    memcpy(store + info->disk_offset, (const void *)p1, (size_t)p2);
    info->disk_offset += (int32_t)p2;
    if (info->disk_offset > store_size)
      store_size = info->disk_offset;
    return p2;
  case 2: { /* MMIOM_SEEK */
    int32_t to = p2 == 0 ? (int32_t)p1 : p2 == 1 ? info->disk_offset + (int32_t)p1 : store_size - (int32_t)p1;
    if (to < 0)
      return -1;
    return info->disk_offset = to;
  }
  case 6: /* MMIOM_RENAME */
    renames++;
    renamed_from = (const char *)p1, renamed_to = (const char *)p2;
    return 0;
  default:
    if (message >= 0x8000u) {
      user_messages++;
      last_user[0] = p1, last_user[1] = p2;
      return 0x77;
    }
    return 0;
  }
}
static void riff_through_procedure(int buffered) {
  struct mmioinfo m = {0};
  m.fourcc = FOURCC_TST;
  m.proc = (uintptr_t)memory_proc; /* temporary procedure for this handle */
  uintptr_t h = mmioOpenA("ignored", &m, 0x1000u | 1u | (buffered ? 0x10000u : 0)); /* CREATE|WRITE */
  CHECK(h && m.error == 0);
  CHECK(mmioInstallIOProcA(FOURCC_TST, 0, 0x40000u) == (uintptr_t)memory_proc);
  struct mmioinfo got = {0};
  CHECK(!mmioGetInfo(h, &got, 0) && got.buffer_bytes == (buffered ? 8192 : 0) && got.proc == (uintptr_t)memory_proc);
  struct chunk riff = {.type = FOURCC('W', 'A', 'V', 'E')}, data = {.id = FOURCC('d', 'a', 't', 'a')};
  CHECK(mmioCreateChunk(h, &riff, 0x20u) == 0 && riff.id == FOURCC('R', 'I', 'F', 'F') && riff.offset == 8 &&
        riff.flags == 0x10000000u);
  CHECK(mmioCreateChunk(h, &data, 0) == 0 && data.offset == 20);
  CHECK(mmioWrite(h, "abcde", 5) == 5);
  CHECK(mmioAscend(h, &data, 0) == 0 && data.size == 5 && data.flags == 0);
  CHECK(mmioAscend(h, &riff, 0) == 0 && riff.size == 4 + 8 + 6);
  unsigned before = user_messages;
  CHECK(mmioSendMessage(h, 0x8001u, 11, 22) == 0x77 && user_messages == before + 1 && last_user[0] == 11 &&
        last_user[1] == 22);
  CHECK(mmioSendMessage(h, 0x10u, 0, 0) == 11 /* below MMIOM_USER */ && mmioSendMessage(0x9999, 0x8001u, 0, 0) == 5);
  CHECK(mmioFlush(h, 0) == 0);
  CHECK(mmioClose(h, 0) == 0);
  CHECK(mmioInstallIOProcA(FOURCC_TST, 0, 0x40000u) == 0); /* the temporary procedure is gone */
  CHECK(store_size == 8 + 4 + 8 + 6 && !memcmp(store, "RIFF", 4) && store[4] == 18 && !memcmp(store + 8, "WAVEdata", 8) &&
        store[16] == 5 && !memcmp(store + 20, "abcde", 5) && store[25] == 0);
  /* read back through an installed procedure, by FOURCC */
  CHECK(mmioInstallIOProcA(FOURCC_TST, (uintptr_t)memory_proc, 0x10000u) == (uintptr_t)memory_proc);
  memset(&m, 0, sizeof(m));
  m.fourcc = FOURCC_TST;
  h = mmioOpenA("ignored", &m, buffered ? 0x10000u : 0);
  CHECK(h);
  struct chunk find = {.type = FOURCC('W', 'A', 'V', 'E')}, inner = {.id = FOURCC('d', 'a', 't', 'a')};
  CHECK(mmioDescend(h, &find, 0, 0x20u) == 0 && find.size == 18 && find.offset == 8);
  CHECK(mmioDescend(h, &inner, &find, 0x10u) == 0 && inner.size == 5 && inner.offset == 20 && inner.type == 0);
  char text[8] = {0};
  CHECK(mmioRead(h, text, 5) == 5 && !strcmp(text, "abcde"));
  struct chunk none = {.id = FOURCC('z', 'z', 'z', 'z')};
  /* Not found: MMIOERR_CHUNKNOTFOUND at the position after the last chunk tried (Wine dwOldPos). */
  CHECK(mmioSeek(h, 12, 0) == 12 && mmioDescend(h, &none, 0, 0x10u) == 265 && mmioSeek(h, 0, 1) == 26);
  if (buffered) {
    struct mmioinfo direct;
    CHECK(!mmioGetInfo(h, &direct, 0));
    CHECK(mmioAdvance(h, &direct, 0) == 0 && direct.next == direct.buffer);
    CHECK(mmioAdvance(h, &direct, 7) == 11);
  } else {
    struct mmioinfo direct;
    CHECK(!mmioGetInfo(h, &direct, 0) && mmioAdvance(h, &direct, 0) == 266 /* MMIOERR_UNBUFFERED */);
  }
  CHECK(mmioClose(h, 0) == 0);
  CHECK(mmioInstallIOProcA(0, (uintptr_t)memory_proc, 0x20000u) == (uintptr_t)memory_proc); /* by procedure */
}

/* ---- the DOS procedure chained explicitly, and mmioRename ---- */
static void dos_procedure_and_rename(const char *riff_path) {
  uintptr_t dos = mmioInstallIOProcA(FOURCC_DOS, 0, 0x40000u);
  struct mmioinfo m = {0};
  m.fourcc = FOURCC_DOS;
  m.proc = dos;
  uintptr_t h = mmioOpenA((char *)riff_path, &m, 0x10000u);
  CHECK(h && m.error == 0);
  char head[12];
  CHECK(mmioRead(h, head, 12) == 12 && !memcmp(head, "RIFF", 4) && !memcmp(head + 8, "WAVE", 4));
  CHECK(mmioSeek(h, 0, 2) == 48 && mmioSeek(h, 8, 0) == 8 && mmioRead(h, head, 4) == 4 && !memcmp(head, "WAVE", 4));
  CHECK(mmioSendMessage(h, 0x8000u, 0, 0) == 0); /* the DOS procedure answers application messages 0 */
  CHECK(mmioClose(h, 0) == 0);
  /* the open failure of the DOS procedure */
  char missing[600];
  path(missing, "missing.wav");
  memset(&m, 0, sizeof(m));
  m.fourcc = FOURCC_DOS;
  m.proc = dos;
  CHECK(!mmioOpenA(missing, &m, 0) && m.error == 257);
  /* mmioRenameA: through the DOS procedure (MoveFileA), and through an
   * application procedure named by the MMIOINFO. */
  char moved[600];
  path(moved, "moved.wav");
  CHECK(mmioRenameA(riff_path, moved, 0, 0) == 0);
  FILE *f = fopen(moved, "rb");
  CHECK(f);
  if (f)
    fclose(f);
  CHECK(mmioRenameA(riff_path, moved, 0, 0) == 257); /* the old name is gone */
  WCHAR wide_from[600], wide_to[600];
  unsigned i = 0;
  for (; moved[i]; i++)
    wide_from[i] = (WCHAR)(uint8_t)moved[i];
  wide_from[i] = 0;
  for (i = 0; riff_path[i]; i++)
    wide_to[i] = (WCHAR)(uint8_t)riff_path[i];
  wide_to[i] = 0;
  CHECK(mmioRenameW(wide_from, wide_to, 0, 0) == 0);
  memset(&m, 0, sizeof(m));
  m.fourcc = FOURCC_TST;
  m.proc = (uintptr_t)memory_proc;
  CHECK(mmioRenameA("a.tst", "b.tst", &m, 0) == 0 && renames == 1 && !strcmp(renamed_from, "a.tst") &&
        !strcmp(renamed_to, "b.tst"));
  memset(&m, 0, sizeof(m));
  m.fourcc = FOURCC_TST; /* not installed: no procedure */
  CHECK(mmioRenameA("a.tst", "b.tst", &m, 0) == 11 && renames == 1);
  CHECK(mmioInstallIOProcA(FOURCC_TST, (uintptr_t)memory_proc, 0x10000u));
  memset(&m, 0, sizeof(m));
  CHECK(mmioRenameA("a.tst+x", "b.tst", &m, 0) == 0 && renames == 2); /* by the "+element" form */
  CHECK(mmioInstallIOProcA(FOURCC_TST, 0, 0x20000u));
}

int main(void) {
  const char *tmp = getenv("TMPDIR");
  snprintf(dir, sizeof(dir), "%s", tmp ? tmp : ".");
  char riff_path[600];
  path(riff_path, "w32r4-mmio.wav");
  uint8_t bytes[48] = {'R', 'I', 'F', 'F', 40, 0, 0, 0, 'W', 'A', 'V', 'E', 'J', 'U', 'N', 'K', 3, 0, 0, 0, 'a', 'b', 'c', 0,
                       'd', 'a', 't', 'a', 16, 0, 0, 0};
  FILE *f = fopen(riff_path, "wb");
  CHECK(f && fwrite(bytes, 1, sizeof(bytes), f) == sizeof(bytes));
  if (f)
    fclose(f);
  set_buffer(0);
  set_buffer(riff_path);
  puts("TRACE w32r4 mmioSetBuffer: memory and DOS files, caller/allocated/no buffer, MMIO_ALLOCBUF flag");
  open_fourcc();
  puts("TRACE w32r4 mmioInstallIOProc: install/find/remove, \"+element\" and FOURCC selection, built-ins kept");
  riff_through_procedure(0);
  riff_through_procedure(1);
  puts("TRACE w32r4 application procedure: RIFF create/ascend/descend/read unbuffered and buffered, mmioSendMessage");
  dos_procedure_and_rename(riff_path);
  puts("TRACE w32r4 DOS procedure chained explicitly, mmioRenameA/W through DOS and application procedures");
  remove(riff_path);
  if (live) {
    fprintf(stderr, "FAIL %ld allocations live\n", live);
    failures++;
  }
  if (failures)
    return 1;
  puts("PASS fx-gap61 w32r4 MMIO I/O procedures, buffers, messages and renames");
  return 0;
}
