/* Bounded RIFF I/O used by WAV/MCI and by applications (mmioOpen/Read/Write,
 * chunk descent, creation and ascent). Writing follows Microsoft Learn
 * "mmioWrite", "mmioCreateChunk" and "mmioAscend" (fx-w32exports: Windows 98
 * WINMM exports; RollerCoaster Tycoon writes its saves through them): data
 * is written through to the file, a created chunk is marked MMIO_DIRTY and
 * its size is patched (and the chunk padded to an even length) on ascent.
 * LGPL-2.1-or-later. */
#include "audio.h"
#include <w32/kernel32.h>
extern HANDLE wa_file_open(const void *, int);
extern HANDLE wa_file_open_mode(const void *, int, uint32_t, uint32_t);
#define MMIO_RWMODE 3u
#define MMIO_CREATE 0x1000u
#define MMIO_CREATERIFF 0x20u
#define MMIO_CREATELIST 0x40u
#define MMIO_DIRTY 0x10000000u
#define MMIOERR_CANNOTWRITE 262u /* MMIOERR_BASE + 6, mmsystem.h */
#define MMIOERR_CANNOTSEEK 263u
/* fx-gap61 w32r4: custom I/O procedures and buffer control (Wine 10.0
 * dlls/winmm/mmio.c), mmsystem.h values. */
#define MMIOERR_FILENOTFOUND 257u
#define MMIOERR_OUTOFMEMORY 258u
#define MMIOERR_CANNOTOPEN 259u
#define MMIOERR_CHUNKNOTFOUND 265u
#define MMIOERR_UNBUFFERED 266u
#define MMIO_ALLOCBUF 0x10000u
#define MMIO_GETTEMP 0x20000u
#define MMIO_FHOPEN 0x10u
#define MMIO_EMPTYBUF 0x10u
#define MMIO_TOUPPER 0x10u
#define MMIO_INSTALLPROC 0x10000u
#define MMIO_REMOVEPROC 0x20000u
#define MMIO_FINDPROC 0x40000u
#define MMIOM_READ 0u
#define MMIOM_WRITE 1u
#define MMIOM_SEEK 2u
#define MMIOM_OPEN 3u
#define MMIOM_CLOSE 4u
#define MMIOM_WRITEFLUSH 5u
#define MMIOM_RENAME 6u
#define MMIOM_USER 0x8000u
#define FOURCC_DOS 0x20534f44u /* "DOS " */
#define FOURCC_MEM 0x204d454du /* "MEM " */
#define MMIO_DEFAULTBUFFER 8192
struct mmioinfo {
  uint32_t flags, fourcc;
  uintptr_t proc;
  uint32_t error;
  void *task;
  int32_t buffer_bytes;
  char *buffer, *next, *read_end, *write_end;
  int32_t buffer_offset, disk_offset;
  uint32_t info[3], reserved[2];
  uintptr_t handle;
};
struct chunk {
  uint32_t id, size, type, offset, flags;
};
typedef intptr_t(W32API *mmio_proc)(struct mmioinfo *, uint32_t, intptr_t, intptr_t);
/* An installed I/O procedure (Wine 10.0 mmio.c struct IOProcList). */
struct ioproc {
  struct ioproc *next;
  uint32_t fourcc;
  mmio_proc proc;
  uint32_t wide, count;
};
struct io {
  struct mmioinfo info;
  uint8_t *data;
  uint32_t size, position, owned;
  HANDLE file;
  uint32_t capacity, buffer_start, buffer_valid, writable;
  /* fx-gap61 w32r4: DATA was allocated here (freed on close and by
   * mmioSetBuffer); NODE is an application I/O procedure: the handle then
   * runs the buffered engine of Wine 10.0 mmio.c over that procedure (TMP:
   * installed by this mmioOpen, LOADED: bBufferLoaded, FILE_SIZE: dwFileSize). */
  uint32_t allocated;
  struct ioproc *node;
  uint32_t tmp, loaded, file_size;
};
static struct io *ios[16];
static struct io *get(uintptr_t h) {
  for (unsigned i = 0; i < 16; i++)
    if ((uintptr_t)ios[i] == h)
      return ios[i];
  return 0;
}
static int read_at(struct io *s, uint32_t offset, void *out, uint32_t n) {
  if (offset > s->size || n > s->size - offset)
    return 0;
  if (!s->owned) {
    w32_copy(out, s->data + offset, n);
    return 1;
  }
  if (SetFilePointer(s->file, (LONG)offset, 0, 0) != offset)
    return 0;
  DWORD done = 0;
  return ReadFile(s->file, out, n, &done, 0) && done == n;
}
static int sync_info(struct io *s) {
  if (!s->owned) {
    s->info.next = s->data ? (void *)(s->data + s->position) : 0;
    return 1;
  }
  if (!s->data) { /* mmioSetBuffer(NULL, 0): unbuffered, every read goes to the file */
    s->buffer_start = s->position;
    s->buffer_valid = 0;
    s->info.next = s->info.read_end = 0;
    s->info.buffer_offset = s->info.disk_offset = (int32_t)s->position;
    return 1;
  }
  if (s->position < s->buffer_start ||
      s->position > s->buffer_start + s->buffer_valid ||
      (s->position == s->buffer_start + s->buffer_valid &&
       s->position < s->size)) {
    uint32_t count = s->size - s->position;
    if (count > s->capacity)
      count = s->capacity;
    if (!read_at(s, s->position, s->data, count))
      return 0;
    s->buffer_start = s->position;
    s->buffer_valid = count;
  }
  s->info.next = (void *)(s->data + s->position - s->buffer_start);
  s->info.read_end = (void *)(s->data + s->buffer_valid);
  s->info.buffer_offset = (int32_t)s->buffer_start;
  s->info.disk_offset = (int32_t)(s->buffer_start + s->buffer_valid);
  return 1;
}
static uintptr_t open_builtin(const void *name, struct mmioinfo *info,
                               uint32_t flags, int wide) {
  uint32_t mode = flags & MMIO_RWMODE;
  if (mode == 3)
    return 0;
  unsigned i;
  for (i = 0; i < 16 && ios[i]; i++) {
  }
  if (i == 16)
    return 0;
  struct io *s = wa_alloc(sizeof(*s));
  if (!s)
    return 0;
  if (info && info->fourcc == 0x204d454d) {
    if (!info->buffer || info->buffer_bytes < 0) {
      wa_free(s);
      return 0;
    }
    s->data = (void *)info->buffer;
    s->size = s->capacity = (uint32_t)info->buffer_bytes;
    s->info = *info;
    s->info.flags = flags;
    s->info.write_end = (void *)(s->data + s->capacity);
    s->info.read_end = (void *)(s->data + s->size);
    s->writable = mode != 0;
  } else {
    s->writable = mode != 0;
    s->file = s->writable ? wa_file_open_mode(name, wide, 0xc0000000u,
                                              (flags & MMIO_CREATE) ? 2u : 3u)
                          : wa_file_open(name, wide);
    if (s->file == K32_INVALID) {
      wa_free(s);
      if (info)
        info->error = MMIOERR_FILENOTFOUND; /* mmioDosIOProc MMIOM_OPEN */
      return 0;
    }
    DWORD high = 0;
    s->size = GetFileSize(s->file, &high);
    if (high || s->size > INT32_MAX) {
      CloseHandle(s->file);
      wa_free(s);
      return 0;
    }
    /* fx-gap61 w32r4: a buffer size in the MMIOINFO sizes the read window,
     * a caller's buffer is used as it (MMIO_Open: MMIO_SetBuffer(pchBuffer,
     * cchBuffer)); otherwise the 8 KiB window of this engine. */
    int given = info && info->buffer_bytes > 0;
    s->capacity = given ? (uint32_t)info->buffer_bytes : 8192;
    s->allocated = !(given && info->buffer);
    s->data = s->allocated ? wa_alloc(s->capacity) : (uint8_t *)info->buffer;
    if (!s->data) {
      CloseHandle(s->file);
      wa_free(s);
      return 0;
    }
    s->owned = 1;
    s->info.buffer_bytes = (int32_t)s->capacity;
    s->info.fourcc = FOURCC_DOS;
    s->info.flags = flags;
  }
  s->info.handle = (uintptr_t)s;
  s->info.buffer = (void *)s->data;
  s->info.write_end = s->owned ? (void *)(s->data + s->capacity) : s->info.write_end;
  if (!sync_info(s)) {
    if (s->owned)
      CloseHandle(s->file);
    if (s->allocated)
      wa_free(s->data);
    wa_free(s);
    return 0;
  }
  ios[i] = s;
  if (info)
    *info = s->info;
  return (uintptr_t)s;
}
/* ---- fx-gap61 w32r4: custom I/O procedures (Wine 10.0 dlls/winmm/mmio.c) ----
 * Windows 98 WINMM lets an application install an I/O procedure for a FOURCC
 * (mmioInstallIOProc), open a file through it (fccIOProc/pIOProc of the
 * MMIOINFO, or the "name.EXT+element" form), send it its own messages
 * (mmioSendMessage) and rename through it (mmioRename). A handle opened
 * through an application procedure runs the buffered engine of Wine 10.0
 * mmio.c (MMIO_Open, MMIO_SetBuffer, MMIO_Flush, MMIO_GrabNextBuffer,
 * mmioRead/Write/Seek/Advance/Descend/Ascend/CreateChunk) over that procedure;
 * DOS and memory files opened without one keep the write-through engine
 * above. The DOS and MEM procedures are ports of mmioDosIOProc and
 * mmioMemIOProc over the CiukiOS file endpoints: mmioInstallIOProc
 * MMIO_FINDPROC returns them and an application may chain to them. */
extern BOOL W32API MoveFileA(const char *, const char *);
int32_t W32API mmioRead(uintptr_t, char *, int32_t);
int32_t W32API mmioWrite(uintptr_t, const char *, int32_t);
int32_t W32API mmioSeek(uintptr_t, int32_t, int32_t);
uint32_t W32API mmioStringToFOURCCA(const char *, uint32_t);
#define MMIO_HFILE_ERROR 0xffffffffu
static intptr_t W32API dos_proc(struct mmioinfo *info, uint32_t message,
                                intptr_t p1, intptr_t p2) {
  HANDLE file = (HANDLE)(uintptr_t)(info ? info->info[0] : 0);
  switch (message) {
  case MMIOM_OPEN:
    if (info->flags & MMIO_GETTEMP)
      return MMIOERR_CANNOTOPEN;
    if (p1) { /* a NULL name keeps the open file handle in adwInfo[0] */
      uint32_t mode = info->flags & MMIO_RWMODE;
      HANDLE h = mode == 3 ? K32_INVALID
                           : mode ? wa_file_open_mode((const void *)p1, 0, 0xc0000000u,
                                                      (info->flags & MMIO_CREATE) ? 2u : 3u)
                                  : wa_file_open((const void *)p1, 0);
      info->info[0] = h == K32_INVALID ? MMIO_HFILE_ERROR : (uint32_t)(uintptr_t)h;
    }
    return info->info[0] == MMIO_HFILE_ERROR ? MMIOERR_FILENOTFOUND : 0;
  case MMIOM_CLOSE:
    if (!((uint32_t)p1 & MMIO_FHOPEN))
      CloseHandle(file);
    return 0;
  case MMIOM_READ: {
    DWORD done = 0;
    if (p2 < 0 || !ReadFile(file, (void *)p1, (DWORD)p2, &done, 0))
      return -1;
    info->disk_offset += (int32_t)done;
    return (intptr_t)done;
  }
  case MMIOM_WRITE:
  case MMIOM_WRITEFLUSH: { /* no internal buffering: WRITEFLUSH is WRITE */
    DWORD done = 0;
    if (p2 < 0 || !WriteFile(file, (const void *)p1, (DWORD)p2, &done, 0))
      return -1;
    info->disk_offset += (int32_t)done;
    return (intptr_t)done;
  }
  case MMIOM_SEEK: {
    DWORD at = SetFilePointer(file, (LONG)(p2 == 2 ? -p1 : p1), 0, (DWORD)p2);
    if (at == 0xffffffffu)
      return -1;
    info->disk_offset = (int32_t)at;
    return (intptr_t)at;
  }
  case MMIOM_RENAME:
    return MoveFileA((const char *)p1, (const char *)p2) ? 0 : MMIOERR_FILENOTFOUND;
  default:
    return 0;
  }
}
static intptr_t W32API mem_proc(struct mmioinfo *info, uint32_t message,
                                intptr_t p1, intptr_t p2) {
  (void)p1, (void)p2;
  switch (message) {
  case MMIOM_OPEN:
    if (!(info->flags & MMIO_CREATE))
      info->read_end = info->write_end;
    info->info[0] = MMIO_HFILE_ERROR;
    return 0;
  case MMIOM_SEEK: /* the memory file is the buffer: nothing to seek */
    return -1;
  default: /* CLOSE, and READ/WRITE never reach a memory file's procedure */
    return 0;
  }
}
static struct ioproc builtin_mem = {0, FOURCC_MEM, mem_proc, 0, 0};
static struct ioproc builtin_dos = {0, FOURCC_DOS, dos_proc, 0, 0};
static struct ioproc *procs; /* installed procedures, most recent first */
static int builtin(const struct ioproc *n) { return n == &builtin_dos || n == &builtin_mem; }
static struct ioproc *find_proc(uint32_t fourcc) {
  for (struct ioproc *n = procs; n; n = n->next)
    if (n->fourcc == fourcc)
      return n;
  return fourcc == FOURCC_DOS ? &builtin_dos : fourcc == FOURCC_MEM ? &builtin_mem : 0;
}
/* MMIO_InstallIOProc. MMIO_GLOBALPROC is accepted and process-local, as in Wine. */
static mmio_proc install_proc(uint32_t fourcc, mmio_proc proc, uint32_t flags, uint32_t wide,
                              struct ioproc **added) {
  switch (flags & (MMIO_INSTALLPROC | MMIO_REMOVEPROC | MMIO_FINDPROC)) {
  case MMIO_INSTALLPROC: {
    struct ioproc *n = proc ? wa_alloc(sizeof(*n)) : 0; /* a NULL procedure is never installed */
    if (!n)
      return 0;
    *n = (struct ioproc){procs, fourcc, proc, wide, 0};
    procs = n;
    if (added)
      *added = n;
    return proc;
  }
  case MMIO_REMOVEPROC: {
    /* By FOURCC when it is not zero, else by procedure; never a procedure
     * in use, never the built-in DOS and MEM procedures. */
    struct ioproc **at = &procs;
    while (*at && (fourcc ? (*at)->fourcc != fourcc : (*at)->proc != proc))
      at = &(*at)->next;
    if (!*at || (*at)->count)
      return 0;
    struct ioproc *n = *at;
    mmio_proc removed = n->proc;
    *at = n->next;
    wa_free(n);
    return removed;
  }
  case MMIO_FINDPROC: {
    struct ioproc *n = find_proc(fourcc);
    return n ? n->proc : 0;
  }
  default:
    return 0;
  }
}
static void remove_node(struct ioproc *node) {
  for (struct ioproc **at = &procs; *at; at = &(*at)->next)
    if (*at == node) {
      *at = node->next;
      wa_free(node);
      return;
    }
}
/* send_message: the A<->W mapping of Wine is not implemented there either;
 * names reach a procedure in the ANSI form mmioOpen/mmioRename give it. */
static intptr_t io_send(struct ioproc *node, struct mmioinfo *info, uint32_t message,
                     intptr_t p1, intptr_t p2) {
  return node ? node->proc(info, message, p1, p2) : 11 /* MMSYSERR_INVALPARAM */;
}
/* MMIO_ParseExtA: "file.ext+element": the extension before the last '+',
 * at most four characters, upper case. */
static uint32_t parse_ext(const char *name) {
  if (!name)
    return 0;
  const char *plus = 0, *dot;
  for (const char *p = name; *p; p++)
    if (*p == '+')
      plus = p;
  if (!plus)
    return 0;
  for (dot = plus - 1; dot >= name && *dot != '.'; dot--) {
  }
  if (dot < name)
    return 0;
  char ext[5] = {0};
  for (unsigned i = 0; i < 4 && dot + 1 + i < plus; i++)
    ext[i] = dot[1 + i];
  return mmioStringToFOURCCA(ext, MMIO_TOUPPER);
}
/* MMIO_Flush */
static uint32_t c_flush(struct io *s, uint32_t flags) {
  if (s->info.buffer_bytes && s->info.fourcc != FOURCC_MEM) {
    if (s->info.flags & MMIO_DIRTY) {
      io_send(s->node, &s->info, MMIOM_SEEK, s->info.buffer_offset, 0);
      io_send(s->node, &s->info, MMIOM_WRITE, (intptr_t)s->info.buffer,
           s->info.next - s->info.buffer);
    }
    if (flags & MMIO_EMPTYBUF)
      s->info.next = s->info.read_end = s->info.buffer;
  }
  s->info.flags &= ~MMIO_DIRTY;
  return 0;
}
/* MMIO_GrabNextBuffer */
static int32_t c_grab(struct io *s, int for_read) {
  int32_t size = s->info.buffer_bytes;
  s->info.buffer_offset = s->info.disk_offset;
  s->info.next = s->info.read_end = s->info.buffer;
  s->info.write_end = s->info.buffer + s->info.buffer_bytes;
  s->loaded = 1;
  if (for_read) {
    size = (int32_t)io_send(s->node, &s->info, MMIOM_READ, (intptr_t)s->info.buffer, size);
    if (size > 0)
      s->info.read_end += size;
    else
      s->loaded = 0;
  }
  return size;
}
/* MMIO_SetBuffer */
static uint32_t c_set_buffer(struct io *s, char *buffer, int32_t bytes) {
  if (c_flush(s, 0))
    return MMIOERR_CANNOTWRITE;
  if (s->info.flags & MMIO_ALLOCBUF) {
    wa_free(s->info.buffer);
    s->info.buffer = 0;
    s->info.flags &= ~MMIO_ALLOCBUF;
  }
  if (buffer)
    s->info.buffer = buffer;
  else if (bytes) {
    if (bytes < 0 || !(s->info.buffer = wa_alloc((uint32_t)bytes)))
      return MMIOERR_OUTOFMEMORY;
    s->info.flags |= MMIO_ALLOCBUF;
  } else
    s->info.buffer = 0;
  s->info.buffer_bytes = bytes;
  s->info.next = s->info.read_end = s->info.buffer;
  s->info.write_end = s->info.buffer ? s->info.buffer + bytes : 0;
  s->info.buffer_offset = s->info.disk_offset;
  s->loaded = s->info.fourcc == FOURCC_MEM;
  return 0;
}
static int32_t c_seek(struct io *s, int32_t offset, int32_t origin);
/* mmioRead */
static int32_t c_read(struct io *s, char *out, int32_t n) {
  if (!s->info.buffer)
    return (int32_t)io_send(s->node, &s->info, MMIOM_READ, (intptr_t)out, n);
  int32_t count;
  if (n && s->info.fourcc != FOURCC_MEM && s->info.next == s->info.read_end)
    c_grab(s, 1);
  if (s->info.next != s->info.read_end) {
    count = (int32_t)(s->info.read_end - s->info.next);
    if (count > n || count < 0)
      count = n;
    w32_copy(out, s->info.next, (uint32_t)count);
    s->info.next += count;
    out += count;
    n -= count;
  } else
    count = 0;
  if (n && s->info.fourcc != FOURCC_MEM) {
    while (n) {
      int32_t size = c_grab(s, 1);
      if (size <= 0)
        break;
      if (size > n)
        size = n;
      w32_copy(out, s->info.buffer, (uint32_t)size);
      s->info.next += size;
      out += size;
      n -= size;
      count += size;
    }
    s->loaded = 0;
    c_seek(s, 0, 1);
  }
  return count;
}
/* mmioWrite */
static int32_t c_write(struct io *s, const char *in, int32_t n) {
  if (!s->info.buffer_bytes) {
    int32_t count = (int32_t)io_send(s->node, &s->info, MMIOM_WRITE, (intptr_t)in, n);
    s->info.buffer_offset = s->info.disk_offset;
    return count;
  }
  int32_t written = 0;
  while (n) {
    if (s->info.next != s->info.write_end) {
      int32_t count = (int32_t)(s->info.write_end - s->info.next);
      if (count > n || count < 0)
        count = n;
      w32_copy(s->info.next, in, (uint32_t)count);
      s->info.next += count;
      in += count;
      n -= count;
      written += count;
      s->info.flags |= MMIO_DIRTY;
    } else if (s->info.fourcc == FOURCC_MEM)
      break; /* Wine: memory file expansion is not implemented */
    if (s->info.next == s->info.write_end) {
      c_flush(s, MMIO_EMPTYBUF);
      c_grab(s, 0);
    } else
      break;
  }
  return written;
}
/* mmioSeek */
static int32_t c_seek(struct io *s, int32_t offset, int32_t origin) {
  if (!s->info.buffer && s->info.fourcc != FOURCC_MEM) {
    intptr_t at = io_send(s->node, &s->info, MMIOM_SEEK, offset, origin);
    if (at != -1)
      s->info.buffer_offset = s->info.disk_offset;
    return (int32_t)at;
  }
  int32_t to;
  switch (origin) {
  case 0:
    to = offset;
    break;
  case 1:
    to = s->info.buffer_offset + (int32_t)(s->info.next - s->info.buffer) + offset;
    break;
  case 2:
    to = s->info.fourcc == FOURCC_MEM   ? s->info.buffer_bytes - offset
         : s->info.fourcc == FOURCC_DOS ? (int32_t)s->file_size - offset
                                        : (int32_t)io_send(s->node, &s->info, MMIOM_SEEK, offset, 2);
    break;
  default:
    return -1;
  }
  if (s->info.buffer_bytes > 0 &&
      (to < s->info.buffer_offset || to > s->info.buffer_offset + s->info.buffer_bytes ||
       (to > (int32_t)s->file_size && s->info.fourcc == FOURCC_DOS) || !s->loaded)) {
    if (s->info.fourcc == FOURCC_MEM || c_flush(s, 0) ||
        io_send(s->node, &s->info, MMIOM_SEEK, to, 0) == -1)
      return -1;
    s->info.buffer_offset = to;
    s->loaded = 0;
    s->info.next = s->info.read_end = s->info.buffer;
  } else if (s->info.buffer)
    s->info.next = s->info.buffer + (to - s->info.buffer_offset);
  return to;
}
static void c_release(struct io *s) {
  for (unsigned i = 0; i < 16; i++)
    if (ios[i] == s)
      ios[i] = 0;
  if (s->info.flags & MMIO_ALLOCBUF)
    wa_free(s->info.buffer);
  s->node->count--;
  if (s->tmp)
    remove_node(s->node);
  wa_free(s);
}
/* mmioClose */
static uint32_t c_close(struct io *s, uint32_t flags) {
  uint32_t r = c_flush(s, 0);
  if (r)
    return r;
  r = (uint32_t)io_send(s->node, &s->info, MMIOM_CLOSE, (intptr_t)flags, 0);
  c_set_buffer(s, 0, 0);
  c_release(s);
  return r;
}
/* mmioAdvance */
static uint32_t c_advance(struct io *s, struct mmioinfo *p, uint32_t flags) {
  if (!s->info.buffer_bytes)
    return MMIOERR_UNBUFFERED;
  if (flags != 0 && flags != 1)
    return 11;
  if (c_flush(s, 0))
    return MMIOERR_CANNOTWRITE;
  if (flags == 1 && p && (p->flags & MMIO_DIRTY)) {
    io_send(s->node, &s->info, MMIOM_SEEK, p->buffer_offset, 0);
    io_send(s->node, &s->info, MMIOM_WRITE, (intptr_t)p->buffer, p->next - p->buffer);
    p->flags &= ~MMIO_DIRTY;
  }
  if (p && p->fourcc == FOURCC_DOS) {
    uint32_t end = (uint32_t)(p->buffer_offset + (int32_t)(p->next - p->buffer));
    if (end > s->file_size)
      s->file_size = end;
  }
  c_grab(s, flags == 0);
  if (p) {
    p->next = p->buffer;
    p->read_end = p->buffer + (s->info.read_end - s->info.buffer);
    p->write_end = p->buffer + (s->info.write_end - s->info.buffer);
    p->disk_offset = s->info.disk_offset;
    p->buffer_offset = s->info.buffer_offset;
  }
  return 0;
}
/* mmioSetInfo: the pointers must lie in the handle's buffer. */
static uint32_t c_set_info(struct io *s, const struct mmioinfo *p) {
  char *b = s->info.buffer, *e = b ? b + s->info.buffer_bytes : b;
  if (!p || p->next < b || p->next > e || p->read_end < b || p->read_end > e ||
      p->write_end < b || p->write_end > e)
    return 11;
  s->info = *p;
  return 0;
}
/* mmioDescend, chunk headers read through the procedure. */
static uint32_t c_descend(uintptr_t h, struct chunk *p, const struct chunk *parent,
                          uint32_t flags) {
  if (!p)
    return 11;
  uint32_t old = (uint32_t)mmioSeek(h, 0, 1);
  if (parent && (old < parent->offset || old >= parent->offset + parent->size))
    return MMIOERR_CHUNKNOTFOUND;
  uint32_t id = 0, type = 0;
  if (flags & 0x10)
    id = p->id;
  if (flags & 0x40)
    id = 0x5453494c, type = p->type;
  if (flags & 0x20)
    id = 0x46464952, type = p->type;
  for (;;) {
    int32_t got = mmioRead(h, (char *)p, 12);
    if (got < 8) {
      mmioSeek(h, (int32_t)old, 0);
      return MMIOERR_CHUNKNOTFOUND;
    }
    p->offset = old + 8;
    if ((!id || id == p->id) && (!type || type == p->type))
      break;
    old = p->offset + ((p->size + 1) & ~1u);
    mmioSeek(h, (int32_t)old, 0);
  }
  p->flags = 0;
  if (p->id == 0x46464952 || p->id == 0x5453494c)
    mmioSeek(h, (int32_t)(p->offset + 4), 0);
  else {
    mmioSeek(h, (int32_t)p->offset, 0);
    p->type = 0;
  }
  return 0;
}
/* mmioAscend */
static uint32_t c_ascend(uintptr_t h, struct chunk *p) {
  if (p->flags & MMIO_DIRTY) {
    uint32_t at = (uint32_t)mmioSeek(h, 0, 1), size = at - p->offset;
    if (size != p->size) {
      p->size = size;
      if (size & 1) {
        char zero = 0;
        mmioWrite(h, &zero, 1);
      }
      mmioSeek(h, (int32_t)(p->offset - 4), 0);
      uint8_t bytes[4];
      w32_put32(bytes, size);
      mmioWrite(h, (const char *)bytes, 4);
    }
    p->flags = 0;
  }
  mmioSeek(h, (int32_t)(p->offset + ((p->size + 1) & ~1u)), 0);
  return 0;
}
/* mmioCreateChunk */
static uint32_t c_create_chunk(uintptr_t h, struct chunk *p, uint32_t flags) {
  uint32_t old = (uint32_t)mmioSeek(h, 0, 1);
  if (flags == MMIO_CREATELIST)
    p->id = 0x5453494c;
  else if (flags == MMIO_CREATERIFF)
    p->id = 0x46464952;
  int32_t size = 8;
  p->offset = old + 8;
  if (p->id == 0x46464952 || p->id == 0x5453494c)
    size += 4;
  p->flags = MMIO_DIRTY;
  uint8_t header[12];
  w32_put32(header, p->id);
  w32_put32(header + 4, p->size);
  w32_put32(header + 8, p->type);
  if (mmioWrite(h, (const char *)header, size) != size) {
    mmioSeek(h, (int32_t)old, 0);
    return MMIOERR_CANNOTWRITE;
  }
  return 0;
}
/* MMIO_Open after the procedure is chosen. */
static uintptr_t open_custom(const char *name, struct mmioinfo *ref, uint32_t flags,
                             struct ioproc *node, uint32_t fourcc, uint32_t tmp) {
  struct mmioinfo local = {0};
  if (!ref)
    ref = &local;
  unsigned i;
  for (i = 0; i < 16 && ios[i]; i++) {
  }
  struct io *s = i < 16 ? wa_alloc(sizeof(*s)) : 0;
  if (!s) {
    if (tmp)
      remove_node(node);
    return 0;
  }
  s->node = node;
  s->tmp = tmp;
  s->info.fourcc = fourcc;
  s->info.handle = (uintptr_t)s;
  node->count++;
  s->info.flags = flags;
  s->info.proc = (uintptr_t)node->proc;
  ref->error = c_set_buffer(s, ref->buffer,
                            (flags & MMIO_ALLOCBUF) && !ref->buffer_bytes ? MMIO_DEFAULTBUFFER
                                                                          : ref->buffer_bytes);
  if (!ref->error) {
    for (unsigned k = 0; k < 3; k++) /* mmioDosIOProc reads an open handle from here */
      s->info.info[k] = ref->info[k];
    ref->error = (uint32_t)io_send(node, &s->info, MMIOM_OPEN, (intptr_t)name, 0);
    if (s->info.fourcc == FOURCC_DOS && io_send(node, &s->info, MMIOM_SEEK, 0, 1) != -1) {
      int32_t at = s->info.buffer_offset = s->info.disk_offset;
      io_send(node, &s->info, MMIOM_SEEK, 0, 2);
      s->file_size = (uint32_t)s->info.disk_offset;
      io_send(node, &s->info, MMIOM_SEEK, at, 0);
    } else
      s->file_size = 0;
    if (!ref->error) {
      ios[i] = s;
      return (uintptr_t)s;
    }
  }
  c_release(s);
  return 0;
}
/* Wine passes the ANSI name to the procedure (mmioOpenW and mmioRenameW
 * narrow with CP_ACP); the Latin-1 range is the CP_ACP result for the names
 * this narrowing has to keep, any other character becomes '?'. */
static int narrow_name(const WCHAR *in, char *out, unsigned cap) {
  unsigned i = 0;
  for (; in[i]; i++) {
    if (i + 1 >= cap)
      return 0;
    out[i] = in[i] < 0x100 ? (char)in[i] : '?';
  }
  out[i] = 0;
  return 1;
}
static uintptr_t open_io(const void *name, struct mmioinfo *info, uint32_t flags, int wide) {
  char narrow[260];
  const char *ansi = name;
  if (wide && name) {
    if (!narrow_name(name, narrow, sizeof(narrow)))
      return 0;
    ansi = narrow;
  }
  if (!info || (!info->fourcc && !info->proc)) {
    /* The name's "+element" form chooses an installed procedure; anything
     * else is a DOS file. */
    uint32_t fourcc = parse_ext(ansi);
    struct ioproc *node = fourcc ? find_proc(fourcc) : 0;
    if (!node || builtin(node))
      return open_builtin(name, info, flags, wide);
    return open_custom(ansi, info, flags, node, fourcc, 0);
  }
  if (!info->proc) {
    struct ioproc *node = find_proc(info->fourcc);
    if (!node)
      return 0;
    if (builtin(node))
      return open_builtin(name, info, flags, wide);
    return open_custom(ansi, info, flags, node, info->fourcc, 0);
  }
  struct ioproc *node = 0;
  if (!install_proc(info->fourcc, (mmio_proc)info->proc, MMIO_INSTALLPROC, (uint32_t)wide, &node))
    return 0;
  return open_custom(ansi, info, flags, node, info->fourcc, 1);
}
uintptr_t W32API mmioOpenA(char *name, struct mmioinfo *p, uint32_t f) {
  return open_io(name, p, f, 0);
}
uintptr_t W32API mmioOpenW(WCHAR *name, struct mmioinfo *p, uint32_t f) {
  return open_io(name, p, f, 1);
}
int32_t W32API mmioRead(uintptr_t h, char *out, int32_t n) {
  struct io *s = get(h);
  if (s && s->node)
    return c_read(s, out, n);
  if (!s || n < 0 || (!out && n))
    return -1;
  uint32_t count = (uint32_t)n;
  if (count > s->size - s->position)
    count = s->size - s->position;
  if (!read_at(s, s->position, out, count))
    return -1;
  s->position += count;
  if (!sync_info(s))
    return -1;
  return (int32_t)count;
}
/* Write-through: the file (or the caller's memory buffer) receives the
 * bytes at the current position; the read buffer is refreshed afterwards. */
static int write_at(struct io *s, uint32_t offset, const void *in, uint32_t n) {
  if (!s->writable)
    return 0;
  if (!s->owned) {
    /* A memory file is writable up to its buffer; the readable extent grows
     * with the writes (Wine 10.0 mmioWrite into pchEndWrite). */
    if (offset > s->capacity || n > s->capacity - offset)
      return 0;
    w32_copy(s->data + offset, in, n);
    if (offset + n > s->size) {
      s->size = offset + n;
      s->info.read_end = (void *)(s->data + s->size);
    }
    return 1;
  }
  if (offset > INT32_MAX || n > INT32_MAX - offset)
    return 0;
  if (SetFilePointer(s->file, (LONG)offset, 0, 0) != offset)
    return 0;
  DWORD done = 0;
  if (!WriteFile(s->file, in, n, &done, 0) || done != n)
    return 0;
  if (offset + n > s->size)
    s->size = offset + n;
  s->buffer_start = offset + n;
  s->buffer_valid = 0;
  return 1;
}
int32_t W32API mmioWrite(uintptr_t h, const char *in, int32_t n) {
  struct io *s = get(h);
  /* Wine 10.0 dlls/winmm/mmio.c: 0 bytes succeed on any open handle; a
   * read-only handle fails the write with -1 (Win16 MMSYSTEM.1213 binds
   * here too, fx-wormsw16). */
  if (s && s->node)
    return c_write(s, in, n);
  if (!s || n < 0 || (!in && n))
    return -1;
  if (!n)
    return 0;
  if (!s->writable)
    return -1;
  if (n && !write_at(s, s->position, in, (uint32_t)n))
    return -1;
  s->position += (uint32_t)n;
  if (!sync_info(s))
    return -1;
  return n;
}
uint32_t W32API mmioCreateChunk(uintptr_t h, struct chunk *p, uint32_t flags) {
  struct io *s = get(h);
  if (!s)
    return 5;
  if (s->node && p)
    return c_create_chunk(h, p, flags);
  if (!p)
    return 11;
  uint8_t header[12];
  uint32_t n = 8;
  if (flags & MMIO_CREATERIFF)
    p->id = 0x46464952; /* "RIFF" */
  else if (flags & MMIO_CREATELIST)
    p->id = 0x5453494c; /* "LIST" */
  w32_put32(header, p->id);
  w32_put32(header + 4, p->size);
  if (flags & (MMIO_CREATERIFF | MMIO_CREATELIST)) {
    w32_put32(header + 8, p->type);
    n = 12;
  }
  /* As Wine: ckid, dwDataOffset and MMIO_DIRTY are set before the header
   * write; a failed write (read-only handle) keeps the position and
   * returns MMIOERR_CANNOTWRITE (Win16 MMSYSTEM.1225 binds here too). */
  uint32_t at = s->position;
  p->offset = at + 8;
  p->flags = MMIO_DIRTY;
  if (!write_at(s, at, header, n))
    return MMIOERR_CANNOTWRITE;
  s->position = at + n;
  return sync_info(s) ? 0 : MMIOERR_CANNOTWRITE;
}
int32_t W32API mmioSeek(uintptr_t h, int32_t offset, int32_t origin) {
  struct io *s = get(h);
  if (s && s->node)
    return c_seek(s, offset, origin);
  if (!s || origin < 0 || origin > 2)
    return -1;
  int64_t at = offset + (int64_t)(origin == 1   ? s->position
                                  : origin == 2 ? s->size
                                                : 0);
  if (at < 0 || (uint64_t)at > s->size)
    return -1;
  s->position = (uint32_t)at;
  return sync_info(s) ? (int32_t)at : -1;
}
uint32_t W32API mmioClose(uintptr_t h, uint32_t f) {
  struct io *s = get(h);
  if (!s)
    return 5;
  if (s->node)
    return c_close(s, f);
  for (unsigned i = 0; i < 16; i++)
    if (ios[i] == s)
      ios[i] = 0;
  if (s->owned)
    CloseHandle(s->file);
  if (s->allocated)
    wa_free(s->data);
  wa_free(s);
  return 0;
}
uint32_t W32API mmioGetInfo(uintptr_t h, struct mmioinfo *p, uint32_t f) {
  (void)f;
  struct io *s = get(h);
  if (!s)
    return 5;
  if (!p)
    return 11;
  if (s->node) {
    *p = s->info;
    return 0;
  }
  if (!sync_info(s))
    return 257;
  *p = s->info;
  return 0;
}
uint32_t W32API mmioSetInfo(uintptr_t h, const struct mmioinfo *p, uint32_t f) {
  (void)f;
  struct io *s = get(h);
  if (!s)
    return 5;
  if (s->node)
    return c_set_info(s, p);
  uint32_t valid = s->owned ? s->buffer_valid : s->size;
  if (!p || p->buffer != (char *)s->data ||
      (uintptr_t)p->next < (uintptr_t)s->data ||
      (uintptr_t)p->next > (uintptr_t)s->data + valid)
    return 11;
  s->position =
      (s->owned ? s->buffer_start : 0) + (uint32_t)(p->next - (char *)s->data);
  s->info.next = p->next;
  return 0;
}
uint32_t W32API mmioAdvance(uintptr_t h, struct mmioinfo *p, uint32_t f) {
  struct io *s = get(h);
  if (s && s->node)
    return c_advance(s, p, f);
  if (f)
    return 8;
  if (!s)
    return 5;
  uint32_t r = p ? mmioSetInfo(h, p, 0) : 0;
  if (r)
    return r;
  if (s->owned) {
    s->position = s->buffer_start + s->buffer_valid;
    if (!sync_info(s))
      return 257;
  }
  if (p)
    *p = s->info;
  return 0;
}
uint32_t W32API mmioDescend(uintptr_t h, struct chunk *p,
                            const struct chunk *parent, uint32_t flags) {
  struct io *s = get(h);
  if (s && s->node)
    return c_descend(h, p, parent, flags);
  if (!s || !p)
    return 11;
  uint32_t limit = s->size;
  if (parent) {
    if (parent->offset > s->size || parent->size > s->size - parent->offset)
      return 256;
    limit = parent->offset + parent->size;
  }
  uint32_t target = p->id, type = p->type;
  while (s->position <= limit && limit - s->position >= 8) {
    uint8_t header[12];
    uint32_t at = s->position;
    if (!read_at(s, at, header, 8))
      return 257;
    uint32_t id = w32_u32(header), size = w32_u32(header + 4), form = 0;
    if (size > limit - at - 8)
      return 256;
    if (id == 0x46464952 || id == 0x5453494c) {
      if (size < 4)
        return 256;
      if (!read_at(s, at + 8, header + 8, 4))
        return 257;
      form = w32_u32(header + 8);
    }
    int found = !flags || ((flags & 0x10) && id == target) ||
                ((flags & 0x20) && id == 0x46464952 && form == type) ||
                ((flags & 0x40) && id == 0x5453494c && form == type);
    if (found) {
      *p = (struct chunk){id, size, form, at + 8, 0};
      s->position = at + 8 + ((id == 0x46464952 || id == 0x5453494c) ? 4 : 0);
      return sync_info(s) ? 0 : 257;
    }
    uint32_t step = 8 + size + (size & 1);
    if (step > limit - at)
      break;
    s->position += step;
  }
  return 256;
}
uint32_t W32API mmioAscend(uintptr_t h, struct chunk *p, uint32_t f) {
  (void)f;
  struct io *s = get(h);
  if (s && s->node && p)
    return c_ascend(h, p);
  if (s && p && (p->flags & MMIO_DIRTY)) {
    /* A created chunk: its data ends at the current position. */
    if (p->offset < 8 || s->position < p->offset)
      return MMIOERR_CANNOTSEEK;
    uint32_t size = s->position - p->offset;
    uint8_t bytes[4];
    if (size != p->size) {
      w32_put32(bytes, size);
      if (!write_at(s, p->offset - 4, bytes, 4))
        return MMIOERR_CANNOTWRITE;
      p->size = size;
    }
    if ((size & 1) && s->position == p->offset + size) {
      bytes[0] = 0;
      if (!write_at(s, s->position, bytes, 1))
        return MMIOERR_CANNOTWRITE;
    }
    p->flags &= ~MMIO_DIRTY;
  }
  if (!s || !p || p->offset > s->size || p->size > s->size - p->offset)
    return 11;
  uint32_t at = p->offset + p->size;
  if ((p->size & 1) && at < s->size)
    at++;
  s->position = at;
  return sync_info(s) ? 0 : 257;
}
uint32_t W32API mmioStringToFOURCCA(const char *p, uint32_t f) {
  if (!p)
    return 0;
  uint32_t v = 0;
  unsigned i = 0;
  for (; i < 4 && p[i]; i++) {
    uint8_t c = (uint8_t)p[i];
    if ((f & 0x10) && c >= 'a' && c <= 'z')
      c -= 32;
    v |= (uint32_t)c << (8 * i);
  }
  for (; i < 4; i++) /* fx-gap61 w32r4: padded with spaces (Wine 10.0 mmio.c) */
    v |= (uint32_t)' ' << (8 * i);
  return v;
}
uint32_t W32API mmioStringToFOURCCW(const WCHAR *p, uint32_t f) {
  char b[5] = {0};
  if (p)
    for (unsigned i = 0; i < 4 && p[i]; i++)
      b[i] = (char)p[i];
  return mmioStringToFOURCCA(b, f);
}
uint32_t W32API mmioFlush(uintptr_t h, uint32_t f) {
  struct io *s = get(h);
  if (s && s->node)
    return c_flush(s, f);
  return s ? 0 : 5;
}
/* ---- fx-gap61 w32r4: Windows 98 exports (Wine 10.0 dlls/winmm/mmio.c) ---- */
uintptr_t W32API mmioInstallIOProcA(uint32_t fourcc, uintptr_t proc, uint32_t flags) {
  return (uintptr_t)install_proc(fourcc, (mmio_proc)proc, flags, 0, 0);
}
uintptr_t W32API mmioInstallIOProcW(uint32_t fourcc, uintptr_t proc, uint32_t flags) {
  return (uintptr_t)install_proc(fourcc, (mmio_proc)proc, flags, 1, 0);
}
/* MMIO_SendMessage: only application messages (MMIOM_USER and above) reach
 * the procedure; the DOS and memory procedures answer them 0. */
intptr_t W32API mmioSendMessage(uintptr_t h, uint32_t message, intptr_t p1, intptr_t p2) {
  if (message < MMIOM_USER)
    return 11;
  struct io *s = get(h);
  if (!s)
    return 5;
  return s->node ? io_send(s->node, &s->info, message, p1, p2) : 0;
}
/* MMIO_SetBuffer on a DOS or memory file of the write-through engine: the
 * caller's buffer (or one allocated here, MMIO_ALLOCBUF) becomes the read
 * window of a DOS file; size 0 makes it unbuffered. A memory file becomes
 * the new buffer, empty and writable up to its size (Wine: pchEndRead =
 * pchBuffer, pchEndWrite = pchBuffer + cchBuffer). */
static uint32_t builtin_set_buffer(struct io *s, char *buffer, int32_t bytes) {
  if (bytes < 0)
    return 11;
  uint8_t *data = (uint8_t *)buffer;
  uint32_t allocated = 0;
  if (!buffer && bytes) {
    if (!(data = wa_alloc((uint32_t)bytes)))
      return MMIOERR_OUTOFMEMORY;
    allocated = 1;
  }
  if (s->allocated)
    wa_free(s->data);
  s->data = data;
  s->allocated = allocated;
  s->capacity = (uint32_t)bytes;
  s->info.flags = allocated ? s->info.flags | MMIO_ALLOCBUF : s->info.flags & ~MMIO_ALLOCBUF;
  s->info.buffer = buffer ? buffer : (char *)data;
  s->info.buffer_bytes = bytes;
  s->info.write_end = data ? (char *)data + bytes : 0;
  if (s->owned) {
    s->buffer_start = s->position;
    s->buffer_valid = 0;
  } else {
    s->size = s->position = 0;
    s->info.read_end = (char *)data;
  }
  return sync_info(s) ? 0 : 261; /* MMIOERR_CANNOTREAD */
}
uint32_t W32API mmioSetBuffer(uintptr_t h, char *buffer, int32_t bytes, uint32_t flags) {
  (void)flags; /* Wine and Windows ignore uFlags */
  struct io *s = get(h);
  if (!s)
    return 5;
  return s->node ? c_set_buffer(s, buffer, bytes) : builtin_set_buffer(s, buffer, bytes);
}
/* mmioRenameA: the procedure named by the MMIOINFO (or by the old name's
 * "+element" form), else the DOS procedure (MoveFileA). */
uint32_t W32API mmioRenameA(const char *from, const char *to, const struct mmioinfo *info,
                            uint32_t flags) {
  (void)flags;
  struct ioproc *node = 0, tmp;
  if (info && !info->fourcc && !info->proc) {
    uint32_t fourcc = parse_ext(from);
    if (fourcc)
      node = find_proc(fourcc);
  }
  if (!info || (!info->fourcc && !info->proc && !node))
    node = &builtin_dos;
  else if (!info->proc) {
    if (info->fourcc) /* Wine also looks up FOURCC 0 here, losing the "+element" procedure */
      node = find_proc(info->fourcc);
  } else {
    tmp = (struct ioproc){0, info->fourcc, (mmio_proc)info->proc, 0, 1};
    node = &tmp;
  }
  return (uint32_t)io_send(node, (struct mmioinfo *)info, MMIOM_RENAME, (intptr_t)from,
                           (intptr_t)to);
}
uint32_t W32API mmioRenameW(const WCHAR *from, const WCHAR *to, const struct mmioinfo *info,
                            uint32_t flags) {
  char a[260], b[260];
  if ((from && !narrow_name(from, a, sizeof(a))) || (to && !narrow_name(to, b, sizeof(b))))
    return 7; /* MMSYSERR_NOMEM, the only failure of Wine mmioRenameW itself: no room for the name */
  return mmioRenameA(from ? a : 0, to ? b : 0, info, flags);
}
