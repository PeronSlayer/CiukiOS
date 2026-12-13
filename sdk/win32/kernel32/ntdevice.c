/* fx-safedisc round 4 (owner decision 2026-12-08 21:30, path B): the NT
 * device names a SafeDisc 2 title opens when its shim entry answers Windows
 * XP (docs/validation/fx-safedisc.md section 9).
 *
 * \\.\Secdrv (and \\.\Global\Secdrv): the CiukiOS Secdrv service, in this
 * process only and only when its shim set has secdrv@1. It answers the
 * request 0xEF002407 (device 0xEF00, function 0x901, METHOD_NEITHER,
 * FILE_ANY_ACCESS) as Macrovision's secdrv.sys 4.3.86, the driver Windows
 * XP carries after MS07-067, answers it. Interface facts (sizes, layouts,
 * commands, answer values, the verification words) are from RibShark's
 * SafeDiscShim, commit 759b1039 (src/secdrv_ioctl.cpp, src/hooks.cpp), and
 * Wine bug 30155; no code is taken from them. User mode by design: every
 * answer is a constant, a function of the request or the tick count, so no
 * kernel code reads or writes a pointer the caller chose (the MS07-067
 * class, IOCTL 0xCA002813, cannot exist here). The handle is a native
 * /dev/null descriptor: CloseHandle, DuplicateHandle and inheritance as for
 * the other native handles; it grants access to nothing.
 *
 * \\.\X: (an optical drive's letter) and \\.\CdRomN (the N-th optical drive)
 * in a process whose version answer is Windows NT: the drive, for the NT
 * SCSI pass-through (IOCTL_SCSI_PASS_THROUGH, _DIRECT, IOCTL_SCSI_GET_ADDRESS;
 * Microsoft Learn ntddscsi.h; Wine 10.0 include/ntddscsi.h and
 * dlls/ntdll/unix/cdrom.c for the checks), mapped onto MEDIA_CD_SCSI with
 * the rules WNASPI32 has: the kernel's caller rule and its command lists (the
 * read-only list, the full set for an administrator). The handle is a native
 * /dev/media descriptor plus the slot and the access asked for.
 *
 * Every other process, and every other name, keeps the Windows 98 answers
 * (files.c). SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#include <w32/shims.h>
#include "io_status.h"

extern int k32_native_std(HANDLE);
extern BOOL k32_native_set_inherit(HANDLE, BOOL);
extern BOOL W32API IsBadReadPtr(const void *, uintptr_t);
extern BOOL W32API IsBadWritePtr(void *, uintptr_t);
extern BOOL W32API SetEvent(HANDLE);
void w32_diag(const char *, const char *, const char *);
extern void k32_protect_hex(const char *, unsigned, ...) __attribute__((weak));
#ifdef W32_HOST_MODEL
extern void w32_trace_begin(void) __attribute__((weak));
#else
extern void w32_trace_begin(void);
#endif

#ifdef W32_HOST_MODEL
extern int32_t k32_ntdev_host_gate(uint32_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t) __attribute__((weak));
extern uint32_t k32_ntdev_host_tick(void);
#endif
/* ebx, ecx, edx, esi of the native call (DEVCTL takes four). */
static int32_t gate(uint32_t op, uintptr_t ebx, uintptr_t ecx, uintptr_t edx, uintptr_t esi) {
#ifdef W32_HOST_MODEL
  return k32_ntdev_host_gate ? k32_ntdev_host_gate(op, ebx, ecx, edx, esi) : -ENOSYS;
#else
  int32_t result;
  __asm__ volatile("pushl %%ebp; xorl %%ebp,%%ebp; int $0x80; popl %%ebp"
                   : "=a"(result)
                   : "a"(op), "b"(ebx), "c"(ecx), "d"(edx), "S"(esi), "D"(0)
                   : "memory", "cc");
  return result;
#endif
}
/* The tick count from the read-only page every Win32 process maps (kernel
 * counter.c), where XP's driver reads the kernel tick count KeTickCount
 * (SafeDiscShim reads KUSER_SHARED_DATA's at 0x7FFE0320). Round 6: TickCount
 * and TickCountLow (offset 0) carry the same millisecond count, with
 * TickCountMultiplier 1 << 24, as Wine's user_shared_data does and as Wine's
 * ntoskrnl sets KeTickCount for a real secdrv.sys (ntoskrnl.c
 * KeQueryTickCount, called before each request it dispatches), so the
 * verification words and every reading of the tick by the title agree. */
static uint32_t secdrv_tick(void) {
#ifdef W32_HOST_MODEL
  return k32_ntdev_host_tick();
#else
  /* Round 5: the KUSER_SHARED_DATA TickCount the title itself can read
   * (abi.h CIUKI_W32_SHARED_TICK_COUNT); its low part is the shared tick. */
  return ((const volatile struct ciuki_w32_ksystem_time *)(uintptr_t)(CIUKI_W32_SHARED + CIUKI_W32_SHARED_TICK_COUNT))->low;
#endif
}

#define ND_ERROR_INVALID_FUNCTION 1u
#define ND_ERROR_FILE_NOT_FOUND 2u
#define ND_ERROR_TOO_MANY_OPEN_FILES 4u
#define ND_ERROR_ACCESS_DENIED 5u
#define ND_ERROR_INVALID_HANDLE 6u
#define ND_ERROR_NOT_ENOUGH_MEMORY 8u
#define ND_ERROR_GEN_FAILURE 31u
#define ND_ERROR_INVALID_PARAMETER 87u
#define ND_ERROR_INSUFFICIENT_BUFFER 122u
#define ND_ERROR_NOACCESS 998u
#define ND_ERROR_IO_DEVICE 1117u

/* secdrv.sys 4.3.86 (SafeDiscShim secdrv_ioctl.cpp, Wine bug 30155 c6).
 * Round 10 rechecked the public protocol: 0x3E's 0x5278D11B is already
 * correct. The driver's version, verification words and extra result are
 * separate fields; none represents a successful disc authentication.
 * See validation section 15 and the literal oracle in the host test. */
#define SECDRV_IOCTL 0xEF002407u
#define SECDRV_IOCTL_MS07_067 0xCA002813u
#define SECDRV_IN_BYTES 0x514u
#define SECDRV_OUT_BYTES 0x610u
#define SECDRV_OUT_BYTES_2X 0xC18u
/* Request: VersionMajor, VersionMinor, VersionPatch, Command, then
 * VerificationData[0x100], ExtraDataSize, ExtraData[0x40]. Answer:
 * VersionMajor, VersionMinor, VersionPatch, VerificationData[0x100],
 * ExtraDataSize, ExtraData[0x80]. Byte offsets: */
#define SECDRV_IN_COMMAND 0x00Cu
#define SECDRV_IN_EXTRA 0x414u
#define SECDRV_OUT_VERIFICATION 0x00Cu
#define SECDRV_OUT_EXTRA_SIZE 0x40Cu
#define SECDRV_OUT_EXTRA 0x410u

/* The NT SCSI pass-through (ntddscsi.h; CTL_CODE(IOCTL_SCSI_BASE 4, ...)). */
#define ND_IOCTL_SCSI_PASS_THROUGH 0x4D004u        /* 0x401, METHOD_BUFFERED, READ | WRITE */
#define ND_IOCTL_SCSI_PASS_THROUGH_DIRECT 0x4D014u /* 0x405, METHOD_IN_DIRECT, READ | WRITE */
#define ND_IOCTL_SCSI_GET_ADDRESS 0x41018u         /* 0x406, METHOD_BUFFERED, FILE_ANY_ACCESS */
#define ND_SCSI_IOCTL_DATA_OUT 0u
#define ND_SCSI_IOCTL_DATA_IN 1u
#define ND_SCSI_IOCTL_DATA_UNSPECIFIED 2u
/* SCSI_PASS_THROUGH and SCSI_PASS_THROUGH_DIRECT on x86 (ntddscsi.h): the
 * same 44 bytes; offset 20 is DataBufferOffset (ULONG_PTR) or DataBuffer. */
struct nd_spt {
  uint16_t length;
  uint8_t scsi_status, path_id, target_id, lun, cdb_length, sense_info_length, data_in;
  uint8_t pad[3];
  uint32_t data_transfer_length, timeout_value, data_buffer, sense_info_offset;
  uint8_t cdb[16];
};
_Static_assert(sizeof(struct nd_spt) == 44, "SCSI_PASS_THROUGH x86 size");
_Static_assert(__builtin_offsetof(struct nd_spt, data_transfer_length) == 12, "SCSI_PASS_THROUGH.DataTransferLength");
_Static_assert(__builtin_offsetof(struct nd_spt, data_buffer) == 20, "SCSI_PASS_THROUGH.DataBufferOffset");
_Static_assert(__builtin_offsetof(struct nd_spt, cdb) == 28, "SCSI_PASS_THROUGH.Cdb");

#define ND_GENERIC_READ 0x80000000u
#define ND_GENERIC_WRITE 0x40000000u
#define ND_GENERIC_EXECUTE 0x20000000u
#define ND_GENERIC_ALL 0x10000000u
#define ND_MAXIMUM_ALLOWED 0x02000000u
#define ND_FILE_READ_DATA 1u
#define ND_FILE_WRITE_DATA 2u
#define ND_SLOTS 16u /* STORAGE_DISKS: optical slot = ATA channel * 2 + unit */

enum { ND_NONE, ND_SECDRV, ND_CDROM };
/* Duplicate handles share the cooked device cursor, as a file object on XP. */
struct nd_cursor {
  uint64_t position;
  uint32_t refs, lock;
  uint8_t slot, readable, writable, overlapped, attributes;
};
static struct { uint8_t kind; struct nd_cursor *cursor; } nd_fd[W32_NATIVE_FD_MAX];
static uint32_t nd_table_lock;
static void table_lock(void) {
  while (__atomic_exchange_n(&nd_table_lock, 1, __ATOMIC_ACQUIRE)) gate(CIUKI_SYS_YIELD, 0, 0, 0, 0);
}
static void table_unlock(void) { __atomic_store_n(&nd_table_lock, 0, __ATOMIC_RELEASE); }
/* files.c holds this across native dup/close and their metadata changes. */
void k32_ntdev_handles_lock(void) { table_lock(); }
void k32_ntdev_handles_unlock(void) { table_unlock(); }
static void cursor_put(struct nd_cursor *c) {
  if (c && !__atomic_sub_fetch(&c->refs, 1, __ATOMIC_ACQ_REL)) k32_free(c, sizeof(*c));
}
/* An active operation pins both the shared cursor and native file object.
 * No table lock spans disk I/O or a wait for another cursor operation. */
/* Diagnostics contain only snapshots already used by the operation. Status
 * UINT32_MAX means no SCSI completion, not a successful target command. */
struct nd_control_observation {
  uint64_t offset;
  DWORD sectors, opcode, requested, transferred, status, sense;
};
struct nd_operation { struct nd_cursor *cursor; int fd; DWORD sense_status,completed; uint64_t offset; struct nd_control_observation control; };
static DWORD operation_get(int fd, struct nd_operation *op) {
  table_lock();
  if (fd < 0 || nd_fd[fd].kind != ND_CDROM) { table_unlock(); return 6; }
  int32_t copy = gate(CIUKI_SYS_FCNTL, (uint32_t)fd, F_DUPFD_CLOEXEC, 0, 0);
  if (copy < 0) { table_unlock(); return copy == -EMFILE || copy == -ENFILE ? 4 : copy == -ENOMEM ? 8 : 6; }
  op->fd = copy; op->cursor = nd_fd[fd].cursor; op->sense_status = 0;op->completed=0;
  op->control=(struct nd_control_observation){.offset=UINT64_MAX,.opcode=UINT32_MAX,.status=UINT32_MAX};
  op->offset=UINT64_MAX; /* request rejected before its cursor was sampled */
  __atomic_add_fetch(&op->cursor->refs, 1, __ATOMIC_RELAXED);
  table_unlock();
  return 0;
}
static void operation_put(struct nd_operation *op) {
  gate(CIUKI_SYS_CLOSE, (uint32_t)op->fd, 0, 0, 0);
  cursor_put(op->cursor);
}
static uint32_t nd_logged; /* one bit per reason, each logged once */
enum { LOG_CA002813, LOG_SECDRV_UNKNOWN, LOG_CD_IOCTL, LOG_READ, LOG_WRITE, LOG_REFUSED, LOG_TRANSPORT, LOG_SECDRV_OPEN, LOG_CD_OPEN };
static void note_once(unsigned bit, const char *reason) {
  if (!(__atomic_fetch_or(&nd_logged, 1u << bit, __ATOMIC_RELAXED) & (1u << bit))) w32_diag("warning", "kernel32.dll", reason);
}

static const struct ciuki_w32_compat *shims(void) { return w32_shim_current(); }
static int secdrv_process(void) {
  const struct ciuki_w32_compat *s = shims();
  return s && (s->mask & W32_SHIM_BIT(W32_SH_SECDRV)) != 0;
}
/* The version shim answers Windows NT 4.0, 2000 or XP (platform 2). */
static int nt_process(void) {
  const struct ciuki_w32_compat *s = shims();
  return s && (s->mask & W32_SHIM_BIT(W32_SH_VERSION)) && s->version >= 3 && s->version <= 5;
}

/* NT CDFS has a different volume serial byte order and name limits from
 * Windows 98. Keep the mounted data/label, adapt only the NT caller's view. */
void k32_ntdev_volume(struct ciuki_w32_disk_info *v) {
  if (!v || v->type != 5 || !nt_process()) return;
  uint32_t serial=v->serial;
  v->serial=(serial>>24)|((serial>>8)&0xff00)|((serial<<8)&0xff0000)|(serial<<24);
  v->max_component=(v->filesystem_flags&4) ? 110 : 221;
  v->filesystem_flags |= 1; /* CDFS supports case-sensitive searches */
}
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void nd_copy(void *d, const void *s, uint32_t n) {
  uint8_t *o = d; const uint8_t *i = s;
  while (n--) *o++ = *i++;
}
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int same(const char *a, const char *b) {
  for (; *a && *b; a++, b++)
    if (lower((unsigned char)*a) != lower((unsigned char)*b)) return 0;
  return !*a && !*b;
}
/* "\\.\" with either slash; returns the rest or 0. */
static const char *device_tail(const char *name) {
  if (!name) return 0;
  for (unsigned i = 0; i < 4; i++) {
    char c = name[i];
    if (i == 2 ? c != '.' : c != '\\' && c != '/') return 0;
  }
  return name + 4;
}

/* The answer of secdrv.sys 4.3.86 to request 0xEF002407, buffers already
 * checked usable. Returns 0 (TRUE, bytes returned = out_size) or
 * ERROR_GEN_FAILURE (the driver's STATUS_UNSUCCESSFUL). As the driver, the
 * output is not cleared: the version words are written once the sizes are
 * right, the command's words on success. */
static uint32_t secdrv_answer(const uint8_t *in, uint32_t in_size, uint8_t *out, uint32_t out_size, uint32_t tick,
                              uint32_t *written) {
  if (!in || !out || in_size != SECDRV_IN_BYTES || (out_size != SECDRV_OUT_BYTES && out_size != SECDRV_OUT_BYTES_2X))
    return ND_ERROR_GEN_FAILURE;
  wr32(out, 4); wr32(out + 4, 3); wr32(out + 8, 86);
  uint32_t command = rd32(in + SECDRV_IN_COMMAND), x0 = rd32(in + SECDRV_IN_EXTRA), x1 = rd32(in + SECDRV_IN_EXTRA + 4);
  int big = out_size == SECDRV_OUT_BYTES_2X, value = 1;
  uint32_t answer = 0;
  switch (command) {
  case 0x3C: answer = 0x400; break;        /* debug registers: DR7 without an enabled breakpoint */
  case 0x3D: answer = 0x2C8; break;        /* the interrupt table check */
  case 0x3E: answer = 0x5278D11Bu; break;  /* setup verification */
  case 0x3F: if (!big || x0 > 0x60) return ND_ERROR_GEN_FAILURE; break;
  case 0x40:
    if (!big || !x0 || !x1) return ND_ERROR_GEN_FAILURE;
    answer = x1 <= 0x80 ? 0x56791283u : 0x587C1284u;
    break;
  case 0x41: if (!big || !(x0 & 0xff)) return ND_ERROR_GEN_FAILURE; value = 0; break;
  case 0x43: if (x0 != 0x98A64100u || x1 > 7 || x1 == 4) return ND_ERROR_GEN_FAILURE; break;
  default: return ND_ERROR_GEN_FAILURE; /* 0x42 and unknown commands */
  }
  wr32(out + SECDRV_OUT_EXTRA_SIZE, 4);
  if (value) wr32(out + SECDRV_OUT_EXTRA, answer);
  if (value) *written = answer;
  /* The verification words: a linear congruential sequence from 0xF367AC7F
   * into words 3, 2, 1; word 0 is the tick XOR the three. */
  uint32_t current = 0xF367AC7Fu, first = tick;
  for (unsigned i = 3; i > 0; i--) {
    current = 0x361962E9u - 0x0D5ACB1Bu * current;
    wr32(out + SECDRV_OUT_VERIFICATION + 4 * i, current);
    first ^= current;
  }
  wr32(out + SECDRV_OUT_VERIFICATION, first);
  return 0;
}
uint32_t k32_secdrv_answer(const uint8_t *in, uint32_t in_size, uint8_t *out, uint32_t out_size, uint32_t tick) {
  uint32_t written;
  return secdrv_answer(in, in_size, out, out_size, tick, &written);
}

static int fd_of(HANDLE h) {
  int fd = k32_native_std(h);
  return fd >= 0 && (uint32_t)fd < W32_NATIVE_FD_MAX ? fd : -1;
}
int k32_ntdev_is(HANDLE h) {
  int fd = fd_of(h);
  table_lock();
  int yes = fd >= 0 && nd_fd[fd].kind != ND_NONE;
  table_unlock();
  return yes;
}
void k32_ntdev_forget_locked(int fd) {
  if (fd < 0 || (uint32_t)fd >= W32_NATIVE_FD_MAX) return;
  struct nd_cursor *c = nd_fd[fd].cursor;
  nd_fd[fd].cursor = 0; nd_fd[fd].kind = ND_NONE;
  cursor_put(c);
}
/* DuplicateHandle: the copy names the same file object and open flags. */
void k32_ntdev_copy_locked(int from, int to) {
  if (to < 0 || (uint32_t)to >= W32_NATIVE_FD_MAX) return;
  if (from < 0 || (uint32_t)from >= W32_NATIVE_FD_MAX) { k32_ntdev_forget_locked(to); return; }
  struct nd_cursor *old = nd_fd[to].cursor;
  nd_fd[to] = nd_fd[from];
  if (nd_fd[to].cursor) __atomic_add_fetch(&nd_fd[to].cursor->refs, 1, __ATOMIC_RELAXED);
  cursor_put(old);
}

static int media_ctl(int fd, uint32_t op, void *record, uint32_t bytes) {
  return gate(CIUKI_SYS_DEVCTL, (uint32_t)fd, op, (uintptr_t)record, bytes);
}
/* The optical slot of a drive letter (0..25), or the n-th optical drive. */
static int cd_slot(int fd, int letter, int nth) {
  int seen = 0;
  for (uint32_t slot = 0; slot < ND_SLOTS; slot++) {
    struct ciuki_media_cd_state s = {.version = CIUKI_MEDIA_CD_VERSION, .size = sizeof(s), .slot = slot};
    if (media_ctl(fd, MEDIA_CD_STATE, &s, sizeof(s)) || !s.present) continue;
    if (letter >= 0 ? s.letter == (uint32_t)letter : seen++ == nth) return (int)slot;
  }
  return -1;
}
/* 1 \\.\Secdrv, 2 a drive name (\\.\X: or \\.\CdRomN), 0 another name.
 * *letter / *nth name the drive. */
static int parse(const char *name, int *letter, int *nth) {
  const char *t = device_tail(name);
  *letter = *nth = -1;
  if (!t) return 0;
  if (same(t, "Secdrv") || same(t, "Global\\Secdrv") || same(t, "Global/Secdrv")) return 1;
  if (((t[0] >= 'A' && t[0] <= 'Z') || (t[0] >= 'a' && t[0] <= 'z')) && t[1] == ':' && !t[2]) {
    *letter = lower((unsigned char)t[0]) - 'a';
    return 2;
  }
  if (lower(t[0]) == 'c' && lower(t[1]) == 'd' && lower(t[2]) == 'r' && lower(t[3]) == 'o' && lower(t[4]) == 'm' &&
      t[5] >= '0' && t[5] <= '9') {
    int n = 0;
    for (const char *d = t + 5; *d; d++) {
      if (*d < '0' || *d > '9' || n > 99) return 0;
      n = n * 10 + (*d - '0');
    }
    *nth = n;
    return 2;
  }
  return 0;
}
/* Whether CreateFile hands this name to this layer: \\.\Secdrv only in a
 * secdrv@1 process, the drive names only in an NT-version process. */
int k32_ntdev_name(const char *name) {
  int letter, nth, kind = parse(name, &letter, &nth);
  return (kind == 1 && secdrv_process()) || (kind == 2 && nt_process());
}
static HANDLE invalid(DWORD error) { SetLastError(error); return (HANDLE)(intptr_t)-1; }
HANDLE k32_ntdev_open(const char *name, DWORD access, DWORD share, SECURITY_ATTRIBUTES *sa, DWORD disposition, DWORD flags) {
  (void)share;
  int letter, nth, kind = parse(name, &letter, &nth);
  if (!k32_ntdev_name(name)) return invalid(ND_ERROR_FILE_NOT_FOUND);
  if (disposition < 1 || disposition > 5) return invalid(ND_ERROR_INVALID_PARAMETER);
  uint32_t native_flags=O_RDONLY|O_CLOEXEC;
  if(kind==2&&(access&(ND_GENERIC_WRITE|ND_GENERIC_ALL|ND_MAXIMUM_ALLOWED|ND_FILE_WRITE_DATA)))native_flags=O_RDWR|O_CLOEXEC;
  int32_t fd = gate(CIUKI_SYS_OPEN, (uintptr_t)(kind == 1 ? "/dev/null" : "/dev/media"), native_flags, 0, 0);
  if (fd < 0) return invalid(fd == -EMFILE || fd == -ENFILE ? ND_ERROR_TOO_MANY_OPEN_FILES : fd == -ENOMEM ? ND_ERROR_NOT_ENOUGH_MEMORY : ND_ERROR_FILE_NOT_FOUND);
  if ((uint32_t)fd >= W32_NATIVE_FD_MAX) { gate(CIUKI_SYS_CLOSE, (uint32_t)fd, 0, 0, 0); return invalid(ND_ERROR_TOO_MANY_OPEN_FILES); }
  int slot = 0;
  if (kind == 2 && (slot = cd_slot(fd, letter, nth)) < 0) {
    gate(CIUKI_SYS_CLOSE, (uint32_t)fd, 0, 0, 0);
    return invalid(ND_ERROR_FILE_NOT_FOUND);   /* no optical drive of that letter or number */
  }
  HANDLE h = (HANDLE)(uintptr_t)W32_NATIVE_STD_HANDLE(fd);
  if (sa && sa->inherit && !k32_native_set_inherit(h, 1)) { gate(CIUKI_SYS_CLOSE, (uint32_t)fd, 0, 0, 0); return (HANDLE)(intptr_t)-1; }
  struct nd_cursor *cursor = 0;
  if (kind == 2) {
    cursor = k32_alloc(sizeof(*cursor));
    if (!cursor) { gate(CIUKI_SYS_CLOSE, (uint32_t)fd, 0, 0, 0); return invalid(ND_ERROR_NOT_ENOUGH_MEMORY); }
    *cursor = (struct nd_cursor){.refs = 1, .slot = (uint8_t)slot,
      .readable = (access & (ND_GENERIC_READ | ND_GENERIC_ALL | ND_MAXIMUM_ALLOWED | ND_FILE_READ_DATA)) != 0,
      .writable = (access & (ND_GENERIC_WRITE | ND_GENERIC_ALL | ND_MAXIMUM_ALLOWED | ND_FILE_WRITE_DATA)) != 0,
      .overlapped = (flags & 0x40000000u) != 0,
      .attributes = (access & (ND_GENERIC_READ | ND_GENERIC_EXECUTE | ND_GENERIC_ALL | ND_MAXIMUM_ALLOWED | 0x80u)) != 0};
  }
  table_lock();
  nd_fd[fd].cursor = cursor;
  nd_fd[fd].kind = (uint8_t)(kind == 1 ? ND_SECDRV : ND_CDROM);
  table_unlock();
  note_once(kind == 1 ? LOG_SECDRV_OPEN : LOG_CD_OPEN, kind == 1 ? "secdrv-open" : "nt-cdrom-open");
  SetLastError(0);
  return h;
}

/* A synchronous device completion also publishes the native NTSTATUS in
 * OVERLAPPED.Internal, before waking a waiter (XP I/O status block). */
static BOOL finish_status(OVERLAPPED *ov, DWORD *done, DWORD error, DWORD status, DWORD bytes) {
  if (done) *done = bytes;
  if (ov) {
    ov->internal_high = bytes;
    __atomic_store_n(&ov->internal, status, __ATOMIC_RELEASE);
    if (ov->event) SetEvent(ov->event);
  }
  if (error) { SetLastError(error); return 0; }
  return 1;
}
static BOOL finish(OVERLAPPED *ov, DWORD *done, DWORD error, DWORD bytes) {
  return finish_status(ov,done,error,k32_device_status(error),error ? 0 : bytes);
}
/* ClassInterpretSenseInfo chooses the native status before Win32 translation.
 * ERROR_CRC alone cannot distinguish DEVICE_DATA_ERROR from CRC_ERROR. Keep
 * the packet's status request-local, and ignore it if the class overrides the
 * error (or succeeds after an optional/unsupported command). */
static BOOL cd_finish(struct nd_operation *op, OVERLAPPED *ov, DWORD *done, DWORD error, DWORD bytes) {
  DWORD status = error && op->sense_status && error == k32_io_error(op->sense_status)
    ? op->sense_status : k32_device_status(error);
  op->completed=error?0:bytes;
  return finish_status(ov, done, error, status, op->completed);
}
/* fx-safedisc round 6: every request in a traced process: the code, the
 * command, the buffer sizes, the error and the answer value this layer
 * wrote (none: ffffffff with written 0). R17: a second record,
 * secdrv-input, carries the extra-input size, the first two scalar
 * arguments and the request snapshot hash, needed to distinguish 3F's
 * inputs; two records because k32_protect keeps at most 120 characters of
 * SITE:DETAIL. Never log the verification words, remaining buffer or
 * caller's output. */
static void secdrv_protect(DWORD code, DWORD command, DWORD in_size, DWORD out_size, DWORD error, int written, DWORD answer,
                           const uint8_t *request) {
  uint32_t hash = 2166136261u;
  if (request) for (unsigned i = 0; i < SECDRV_IN_BYTES; i++) hash = (hash ^ request[i]) * 16777619u;
  if (!k32_protect_hex) return;
  k32_protect_hex("secdrv-ioctl", 7, "code", code, "cmd", command, "in", in_size, "out", out_size, "error", error,
                  "written", (DWORD)written, "answer", written ? answer : 0xffffffffu);
  if (request)
    k32_protect_hex("secdrv-input", 4, "xs", rd32(request + 0x410), "x0", rd32(request + SECDRV_IN_EXTRA),
                    "x1", rd32(request + SECDRV_IN_EXTRA + 4), "h", hash);
}
static BOOL secdrv_ioctl(DWORD code, void *in, DWORD in_size, void *out, DWORD out_size, DWORD *done, OVERLAPPED *ov) {
#ifdef W32_HOST_MODEL
  if(w32_trace_begin)w32_trace_begin();
#else
  w32_trace_begin();
#endif
  if (code == SECDRV_IOCTL_MS07_067) {   /* nothing read or copied (MS07-067) */
    note_once(LOG_CA002813, "secdrv-ioctl-ca002813");
    secdrv_protect(code, 0xffffffffu, in_size, out_size, ND_ERROR_GEN_FAILURE, 0, 0, 0);
    return finish(ov, done, ND_ERROR_GEN_FAILURE, 0);
  }
  if (code != SECDRV_IOCTL) {
    note_once(LOG_SECDRV_UNKNOWN, "secdrv-ioctl-unknown");
    secdrv_protect(code, 0xffffffffu, in_size, out_size, ND_ERROR_INVALID_FUNCTION, 0, 0, 0);
    return finish(ov, done, ND_ERROR_INVALID_FUNCTION, 0);
  }
  /* METHOD_NEITHER: the driver reads and writes the caller's buffers; an
   * unusable one is the I/O manager's STATUS_ACCESS_VIOLATION. */
  if ((in && in_size && IsBadReadPtr(in, in_size)) || (out && out_size && IsBadWritePtr(out, out_size))) {
    secdrv_protect(code, 0xffffffffu, in_size, out_size, ND_ERROR_NOACCESS, 0, 0, 0);
    return finish(ov, done, ND_ERROR_NOACCESS, 0);
  }
  /* A snapshot of the request: a thread rewriting it cannot change a
   * command between its check and its answer. */
  uint8_t request[SECDRV_IN_BYTES];
  int whole = in && in_size == SECDRV_IN_BYTES;
  if (whole) nd_copy(request, in, sizeof(request));
  uint32_t answer = 0xffffffffu;
  DWORD error = secdrv_answer(whole ? request : 0, in_size, out, out_size, secdrv_tick(), &answer);
  secdrv_protect(code, whole ? rd32(request + SECDRV_IN_COMMAND) : 0xffffffffu, in_size, out_size, error,
                 !error && answer != 0xffffffffu, answer, whole ? request : 0);
  return finish(ov, done, error, out_size);
}

static void synth_sense(uint8_t sense[18], uint8_t key, uint8_t asc) {
  for (unsigned i = 0; i < 18; i++) sense[i] = 0;
  sense[0] = 0x70; sense[2] = key; sense[7] = 10; sense[12] = asc;
}
/* IOCTL_SCSI_PASS_THROUGH (buffered) and _DIRECT: one MEDIA_CD_SCSI call. */
static BOOL pass_through(struct nd_operation *op, DWORD code, void *in, DWORD in_size, void *out, DWORD out_size, DWORD *done, OVERLAPPED *ov) {
  int direct = code == ND_IOCTL_SCSI_PASS_THROUGH_DIRECT;
  if (!op->cursor->readable || !op->cursor->writable) return finish(ov, done, ND_ERROR_ACCESS_DENIED, 0);
  if (!in || !out || in_size < sizeof(struct nd_spt)) return finish(ov, done, ND_ERROR_INVALID_PARAMETER, 0);
  if (out_size < sizeof(struct nd_spt)) return finish(ov, done, ND_ERROR_INSUFFICIENT_BUFFER, 0);
  if (IsBadReadPtr(in, in_size) || IsBadWritePtr(out, out_size)) return finish(ov, done, ND_ERROR_NOACCESS, 0);
  struct nd_spt s;
  nd_copy(&s, in, sizeof(s));   /* read once */
  uint32_t n = s.data_transfer_length, sense_n = s.sense_info_length;
  op->control.opcode=s.cdb[0]; op->control.requested=n;
  if (s.length != sizeof(struct nd_spt) || !s.cdb_length || s.cdb_length > 16 || s.data_in > ND_SCSI_IOCTL_DATA_UNSPECIFIED ||
      n > CIUKI_CD_SCSI_MAX_BYTES)
    return finish(ov, done, ND_ERROR_INVALID_PARAMETER, 0);
  if (sense_n && (s.sense_info_offset < sizeof(struct nd_spt) || s.sense_info_offset > out_size || sense_n > out_size - s.sense_info_offset))
    return finish(ov, done, ND_ERROR_INVALID_PARAMETER, 0);
  int data_out = s.data_in == ND_SCSI_IOCTL_DATA_OUT && n;
  uint8_t *data = 0;
  if (n && direct) {
    data = (uint8_t *)(uintptr_t)s.data_buffer;
    if (!data) return finish(ov, done, ND_ERROR_INVALID_PARAMETER, 0);
    if (data_out ? IsBadReadPtr(data, n) : IsBadWritePtr(data, n)) return finish(ov, done, ND_ERROR_NOACCESS, 0);
  } else if (n) {
    uint32_t limit = data_out ? in_size : out_size;
    if (s.data_buffer < sizeof(struct nd_spt) || s.data_buffer > limit || n > limit - s.data_buffer)
      return finish(ov, done, ND_ERROR_INVALID_PARAMETER, 0);
    data = (uint8_t *)(data_out ? in : out) + s.data_buffer;
  }
  struct ciuki_media_cd_scsi r = {.version = CIUKI_MEDIA_CD_VERSION, .size = sizeof(r), .slot = op->cursor->slot,
                                  .cdb_length = s.cdb_length, .buffer = (uint32_t)(uintptr_t)data, .buffer_bytes = n,
                                  .direction = data_out ? CIUKI_CD_SCSI_DATA_OUT : CIUKI_CD_SCSI_DATA_IN,
                                  /* Round 5 (review R2-4): TimeOutValue goes to the kernel, which
                                   * honours it for an administrator (MEDIA_CD_SCSI, abi.h) and
                                   * refuses one above 30 hours (EINVAL: ERROR_INVALID_PARAMETER,
                                   * as ReactOS's SPTI library); 0 keeps the kernel's deadline. */
                                  .timeout_seconds = s.timeout_value};
  nd_copy(r.cdb, s.cdb, s.cdb_length);
  int32_t e = media_ctl(op->fd, MEDIA_CD_SCSI, &r, sizeof(r));
  uint8_t sense[18];
  uint32_t sense_bytes = 0, moved = 0;
  uint8_t status = 0;
  if (e == -EPERM) {   /* a command the kernel refuses this caller: answered as a drive without it */
    note_once(LOG_REFUSED, "spti-command-refused");
    synth_sense(sense, 5, 0x20); sense_bytes = 18; status = 2;
  } else if (e == -EINVAL || e == -E2BIG) {
    return finish(ov, done, ND_ERROR_INVALID_PARAMETER, 0);
  } else if (e == -EFAULT) {
    return finish(ov, done, ND_ERROR_NOACCESS, 0);
  } else if (e == -ENOMEM) {
    return finish(ov, done, ND_ERROR_NOT_ENOUGH_MEMORY, 0);
  } else if (e) {   /* EIO, ENODEV: a transport failure or a drive gone */
    note_once(LOG_TRANSPORT, "spti-transport-error");
    return finish(ov, done, ND_ERROR_IO_DEVICE, 0);
  } else if (r.status == CIUKI_CD_SCSI_CHECK_CONDITION) {
    sense_bytes = r.sense_bytes < sizeof(sense) ? r.sense_bytes : sizeof(sense);
    nd_copy(sense, r.sense, sense_bytes); status = 2;
  } else {
    moved = r.done;
  }
  op->control.status=status; op->control.transferred=moved;
  /* Kernel auto-sense and the policy refusal use fixed-format sense. Keep
   * available sense even if the caller supplied a shorter sense buffer. */
  op->control.sense=sense_bytes<<24;
  if(sense_bytes>=14 && (sense[0]&0x7e)==0x70 && sense[7]>=6)
    op->control.sense|=(DWORD)(sense[2]&15)<<16|(DWORD)sense[12]<<8|sense[13];
  if (sense_bytes > sense_n) sense_bytes = sense_n;
  s.scsi_status = status;
  s.sense_info_length = (uint8_t)sense_bytes;
  s.data_transfer_length = moved;
  if (sense_bytes) nd_copy((uint8_t *)out + s.sense_info_offset, sense, sense_bytes);
  nd_copy(out, &s, sizeof(s));
  /* Bytes returned: the structure, then the sense and (buffered data-in)
   * the data placed after it. */
  uint32_t returned = sizeof(struct nd_spt);
  if (sense_bytes && s.sense_info_offset + sense_bytes > returned) returned = s.sense_info_offset + sense_bytes;
  if (!direct && moved && !data_out && s.data_buffer + moved > returned) returned = s.data_buffer + moved;
  op->completed=returned;
  return finish(ov, done, 0, returned);
}
/* Round 18: private x86 class-driver encoders. Interface facts, not
 * vendored driver code; see validation Round 18 for sources/limitations. */
#define CD_TOC 0x24000u
#define CD_LAST_SESSION 0x24038u
#define CD_RAW_READ 0x2403eu
#define CD_GEOMETRY 0x2404cu
#define CD_GEOMETRY_EX 0x24050u
#define CD_TOC_EX 0x24054u
#define CD_CONFIGURATION 0x24058u
#define CD_VERIFY 0x24800u
#define STORAGE_VERIFY 0x2d4800u
#define STORAGE_VERIFY2 0x2d0800u
#define STORAGE_REMOVAL 0x2d4804u
#define STORAGE_MEDIA_TYPES 0x2d0c00u
#define STORAGE_MEDIA_TYPES_EX 0x2d0c04u
#define STORAGE_NUMBER 0x2d1080u
#define STORAGE_PROPERTY 0x2d1400u
#define DISK_GEOMETRY 0x70000u
#define DISK_GEOMETRY_EX 0x700a0u

static uint32_t be16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
static uint32_t be32(const uint8_t *p) { return be16(p) << 16 | be16(p + 2); }
static void put_be16(uint8_t *p, uint32_t n) { p[0] = (uint8_t)(n >> 8); p[1] = (uint8_t)n; }
static void put_be32(uint8_t *p, uint32_t n) { put_be16(p, n >> 16); put_be16(p + 2, n); }
static DWORD cd_error(int32_t e) {
  return e == -EPERM || e == -EACCES ? 5 : e == -EINVAL || e == -E2BIG || e == -EOVERFLOW ? 87 : e == -EFAULT ? 998 :
         e == -EBUSY ? 170 : e == -EROFS ? 19 : e == -ETIMEDOUT ? 121 :
         e == -EOPNOTSUPP || e == -ENOTTY || e == -ENOSYS ? 1 : e == -ENXIO ? 1112 : e == -EAGAIN ? 1110 :
         e == -ENOMEM ? 8 : e == -ENODEV ? 55 : 1117;
}
static DWORD cd_sense_status(const struct ciuki_media_cd_scsi *r) {
  if (r->sense_bytes < 14 || (r->sense[0] & 0x7e) != 0x70) return 0xc0000185u;
  unsigned key = r->sense[2] & 15, asc = r->sense[12];
  if (key == 2) return asc == 0x3a ? 0xc0000013u : 0xc00000a3u;
  if (key == 3) return 0xc000009cu; /* medium read/CRC error: DEVICE_DATA_ERROR */
  if (key == 5) return asc == 0x21 ? 0xc0000015u : asc == 0x20 ? 0xc0000010u : 0xc000000du;
  if (key == 6) return asc == 0x28 ? 0x8000001cu : 0xc0000185u;
  if (key == 7) return 0xc00000a2u;
  /* Hardware/aborted command (including interface CRC/parity): IO_DEVICE_ERROR. */
  return 0xc0000185u;
}
#ifdef W32_HOST_MODEL
/* H0's host pointers may exceed 32 bits. Model only the copied-user-buffer
 * boundary; the exact public packet layout is still exercised by H1. */
extern int32_t k32_ntdev_host_packet(int, struct ciuki_media_cd_scsi *, void *) __attribute__((weak));
extern int32_t k32_ntdev_host_class_packet(int, struct ciuki_media_cd_scsi *, void *) __attribute__((weak));
#endif
static DWORD cd_packet_policy(struct nd_operation *op, const uint8_t cdb[12], void *buffer, uint32_t bytes,
                       uint32_t *done, uint32_t *generation, uint32_t direction,uint8_t policy) {
  struct ciuki_media_cd_scsi r = {.version = CIUKI_MEDIA_CD_VERSION, .size = sizeof(r), .slot = op->cursor->slot,
    .cdb_length = 12, .buffer = (uint32_t)(uintptr_t)buffer, .buffer_bytes = bytes, .direction = direction,.reserved=policy};
  nd_copy(r.cdb, cdb, 12);
  op->sense_status = 0;
  int32_t e;
#ifdef W32_HOST_MODEL
  if (k32_ntdev_host_class_packet) e = k32_ntdev_host_class_packet(op->fd, &r, buffer);
  else if (k32_ntdev_host_packet) e = k32_ntdev_host_packet(op->fd, &r, buffer);
  else
#endif
    e = media_ctl(op->fd, MEDIA_CD_CLASS_PACKET, &r, sizeof(r));
  if (done) *done = 0;
  if (e) return cd_error(e);
  if (r.status == CIUKI_CD_SCSI_CHECK_CONDITION) {
    op->sense_status = cd_sense_status(&r);
    return k32_io_error(op->sense_status);
  }
  if (r.status != CIUKI_CD_SCSI_GOOD || r.done > bytes || r.overrun) return 1117;
  if (done) *done = r.done;
  if (generation) *generation = r.generation;
  return 0;
}
static DWORD cd_packet_direction(struct nd_operation *op,const uint8_t cdb[12],void *buffer,uint32_t bytes,
                                uint32_t *done,uint32_t *generation,uint32_t direction){
  return cd_packet_policy(op,cdb,buffer,bytes,done,generation,direction,0);
}
static DWORD cd_packet(struct nd_operation *op, const uint8_t cdb[12], void *buffer, uint32_t bytes,
                       uint32_t *done, uint32_t *generation) {
  return cd_packet_direction(op,cdb,buffer,bytes,done,generation,CIUKI_CD_SCSI_DATA_IN);
}
static DWORD cd_capacity(struct nd_operation *op, uint64_t *size, uint8_t geometry[32]) {
  uint8_t cdb[12] = {0x25}, data[8]; uint32_t n;
  DWORD error = cd_packet(op, cdb, data, sizeof(data), &n, 0);
  if (error) return error;
  if (n != 8 || be32(data + 4) != 2048) return 1117;
  *size = ((uint64_t)be32(data) + 1) * 2048;
  for (unsigned i = 0; i < 32; i++) geometry[i] = 0;
  uint64_t cylinders = (*size / 2048) / (64 * 32);
  wr32(geometry, (uint32_t)cylinders); wr32(geometry + 4, (uint32_t)(cylinders >> 32));
  wr32(geometry + 8, 11); /* RemovableMedia */
  wr32(geometry + 12, 64); wr32(geometry + 16, 32); wr32(geometry + 20, 2048);
  wr32(geometry + 24, (uint32_t)*size); wr32(geometry + 28, (uint32_t)(*size >> 32));
  return 0;
}
/* RAW_READ's three legacy modes address the whole disc, including CDDA.
 * READ CAPACITY can fail on audio media or describe only its data area.
 * TOC format 0, MSF=0 supplies the real exclusive last LBA in the lead-out. */
static DWORD cd_raw_capacity(struct nd_operation *op, uint64_t *size) {
  uint8_t cdb[12] = {0x43}, toc[804]; uint32_t n;
  put_be16(cdb + 7, sizeof(toc));
  DWORD error = cd_packet(op, cdb, toc, sizeof(toc), &n, 0);
  if (error) return error;
  if (n < 12 || be16(toc) + 2u > n || be16(toc) < 10 || (be16(toc) - 2u) % 8) return 1117;
  for (uint32_t i = 4; i + 8 <= be16(toc) + 2u; i += 8) {
    if (toc[i + 2] == 0xaa) {
      *size = (uint64_t)be32(toc + i + 4) * 2048;
      return *size ? 0 : 1117;
    }
  }
  return 1117;
}
static DWORD input_bytes(void *in, DWORD bytes, DWORD need) {
  /* Class inputs have already been captured in full by cdrom_ioctl. */
  if (!in || bytes < need) return 87;
  return 0;
}
static DWORD output_bytes(void *out, DWORD bytes, DWORD need) {
  if (bytes < need) return 122;
  if (!out) return 87;
  return IsBadWritePtr(out, need) ? 998 : 0;
}
/* Class GET_MEDIA_TYPES_EX describes supported classes even with an empty
 * tray. MMC adds RemovableMedia to CD_ROM (class sample); current writable
 * features decide which entry's mounted bit is set. No sector data or
 * capability is inferred from the disc label or the requesting program. */
static DWORD cd_feature(struct nd_operation *op, uint16_t feature, uint8_t data[16], uint32_t *n) {
  uint8_t cdb[12] = {0x46, 2}; /* RT=ONE, feature descriptor even if not current */
  put_be16(cdb + 2, feature); put_be16(cdb + 7, 16);
  DWORD error = cd_packet(op, cdb, data, 16, n, 0);
  if (!error && (*n < 8 || be32(data) < 4)) return 1117;
  return error;
}
/* IsMmc is a property of the physical drive, not of its inserted medium.
 * Cache only a conclusive drive reply; transient failures cannot erase it. */
static uint8_t cd_mmc[ND_SLOTS]; /* 0 unknown, 1 pre-MMC, 2 MMC */
static BOOL cd_media_types(struct nd_operation *op, void *out, DWORD out_size, DWORD *done, OVERLAPPED *ov) {
  DWORD error = output_bytes(out, out_size, 40);
  if (error) return cd_finish(op, ov, done, error, 0);
  uint8_t feature[16] = {0}; uint32_t n;
  unsigned capability = __atomic_load_n(&cd_mmc[op->cursor->slot], __ATOMIC_ACQUIRE);
  if (!capability) {
    /* ClassSendSrbSynchronous: initial attempt plus MAXIMUM_RETRIES (4).
     * An unresolved drive must not successfully enumerate as pre-MMC. */
    for (unsigned retry = 0; ; retry++) {
      error = cd_feature(op, 0, feature, &n);
      if (error != 1110 || retry == 4) break; /* insertion UNIT ATTENTION */
    }
    capability = !error ? 2 : error == 1 || error == 87 ? 1 : 0;
    if (!capability) return cd_finish(op, ov, done, error, 0);
    __atomic_store_n(&cd_mmc[op->cursor->slot], capability, __ATOMIC_RELEASE);
  }
  int mmc = capability == 2;
  uint32_t need = mmc ? 72 : 40;
  error = output_bytes(out, out_size, need);
  if (error) return cd_finish(op, ov, done, error, 0);
  uint8_t media[72] = {0}, geometry[32] = {0}, tur[12] = {0};
  int ready = !cd_packet(op, tur, 0, 0, 0, 0), writable = 0;
  if (ready) {
    uint64_t size;
    /* A failed readiness probe is not a failure of this capability query.
     * Unavailable geometry stays zero, never a made-up media capacity. */
    uint8_t actual[32];
    if (!cd_capacity(op, &size, actual)) nd_copy(geometry, actual, sizeof(geometry));
    if (mmc) {
      const uint16_t schemas[] = {0x20, 0x21, 0x26};
      for (unsigned i = 0; i < sizeof(schemas)/sizeof(schemas[0]); i++) {
        error = cd_feature(op, schemas[i], feature, &n);
        /* Missing current-feature information is not a capability-query
         * failure. Do not mark either entry mounted on an uncertain reply. */
        if (error) { ready = 0; break; }
        if (n >= 12 && be16(feature + 8) == schemas[i] && (feature[10] & 1)) writable = 1;
      }
    }
  }
  wr32(media, 2); wr32(media + 4, mmc ? 2 : 1);
  for (unsigned i = 0; i < (mmc ? 2u : 1u); i++) {
    uint8_t *entry = media + 8 + i * 32;
    nd_copy(entry, geometry, 24);
    wr32(entry + 8, i ? 11 : 0x33); /* RemovableMedia / CD_ROM */
    wr32(entry + 24, 1);
    wr32(entry + 28, (i ? 8u : 4u) | (ready && i == (unsigned)writable ? 0x80000000u : 0));
  }
  nd_copy(out, media, need);
  return cd_finish(op, ov, done, 0, need);
}
#include "ntdevice_cd.h"
/* No content is interpreted on successful TOC/configuration reads: MMC
 * already uses the Windows big-endian wire format, MSF or LBA as requested. */
static BOOL class_ioctl(struct nd_operation *op, DWORD code, void *in, DWORD in_size, void *out, DWORD out_size, DWORD *done, OVERLAPPED *ov) {
  uint8_t cdb[12] = {0}, data[160] = {0};
  uint32_t n = 0, need = 0; DWORD error;
  unsigned access = (code >> 14) & 3;
  if ((access & 1) && !op->cursor->readable) return cd_finish(op, ov, done, 5, 0);
  if ((access & 2) && !op->cursor->writable) return cd_finish(op, ov, done, 5, 0);
  /* XP accepts the legacy CD and disk aliases at the same class device. */
  switch(code){
  case 0x74800u:code=STORAGE_VERIFY;break;
  case 0x74804u:code=STORAGE_REMOVAL;break;
  case 0x70c00u:code=STORAGE_MEDIA_TYPES;break;
  default:break;
  }
  switch (code) {
  case CD_VERIFY: case STORAGE_VERIFY: case STORAGE_VERIFY2: {
    if (out_size && (error = output_bytes(out, out_size, 4))) return cd_finish(op, ov, done, error, 0);
    uint32_t generation = 0;
    error = cd_packet(op, cdb, 0, 0, 0, &generation);
    if (!error && out_size) wr32(out, generation);
    return cd_finish(op, ov, done, error, out_size ? 4 : 0);
  }
  case CD_TOC: case CD_LAST_SESSION: case CD_TOC_EX: {
    cdb[0] = 0x43;
    uint32_t allocation = out_size;
    if (code == CD_TOC) { need = 804; cdb[1] = 2; allocation = 804; }
    else if (code == CD_LAST_SESSION) { need = 12; cdb[2] = 1; allocation = 12; }
    else {
      if (in_size < 4) return cd_finish(op, ov, done, 24, 0); /* class STATUS_INFO_LENGTH_MISMATCH */
      error = input_bytes(in, in_size, 4); if (error) return cd_finish(op, ov, done, error, 0);
      uint8_t query[4]; nd_copy(query, in, 4);
      unsigned format = query[0] & 15;
      if ((query[0] & 0x70) || query[2] || query[3] || format > 5 ||
          ((format == 1 || format == 3 || format == 4) && query[1]) || out_size > 65535)
        return cd_finish(op, ov, done, 87, 0);
      cdb[1] = query[0] & 0x80 ? 2 : 0; cdb[2] = (uint8_t)format; cdb[6] = query[1]; need = 2;
    }
    error = output_bytes(out, out_size, need); if (error) return cd_finish(op, ov, done, error, 0);
    error = output_bytes(out, out_size, allocation); if (error) return cd_finish(op, ov, done, error, 0);
    put_be16(cdb + 7, allocation);
    error = cd_packet(op, cdb, out, allocation, &n, 0);
    if (!error && n < 2) error = 1117;
    if (!error && n > be16(out) + 2) n = be16(out) + 2;
    return cd_finish(op, ov, done, error, n);
  }
  case CD_CONFIGURATION: {
    if (out_size > 65535) return cd_finish(op, ov, done, 1784, 0); /* STATUS_INVALID_BUFFER_SIZE */
    if (in_size != 16) return cd_finish(op, ov, done, 24, 0); /* STATUS_INFO_LENGTH_MISMATCH */
    error = input_bytes(in, in_size, 16); if (error) return cd_finish(op, ov, done, error, 0);
    uint8_t q[16]; nd_copy(q, in, 16);
    if (rd32(q) > 65535 || rd32(q + 4) > 2 || rd32(q + 8) || rd32(q + 12))
      return cd_finish(op, ov, done, 87, 0);
    error = output_bytes(out, out_size, 8); if (error) return cd_finish(op, ov, done, error, 0);
    if (IsBadWritePtr(out, out_size)) return cd_finish(op, ov, done, 998, 0);
    cdb[0] = 0x46; cdb[1] = (uint8_t)rd32(q + 4); put_be16(cdb + 2, rd32(q)); put_be16(cdb + 7, out_size);
    error = cd_packet(op, cdb, out, out_size, &n, 0);
    if (!error && n < 8) error = 1117;
    return cd_finish(op, ov, done, error, n);
  }
  case CD_RAW_READ: {
    if (in_size < 16) return cd_finish(op, ov, done, 122, 0); /* class STATUS_BUFFER_TOO_SMALL */
    error = input_bytes(in, in_size, 16); if (error) return cd_finish(op, ov, done, error, 0);
    uint8_t q[16]; nd_copy(q, in, 16);
    uint64_t offset = (uint64_t)rd32(q + 4) << 32 | rd32(q);
    uint32_t sectors = rd32(q + 8), mode = rd32(q + 12);
    op->control.offset=offset; op->control.sectors=sectors;
    if ((offset & 2047) || offset / 2048 > UINT32_MAX || !sectors || mode > 2 ||
        sectors > UINT32_MAX / 2352 || sectors > (uint64_t)UINT32_MAX + 1 - offset / 2048)
      return cd_finish(op, ov, done, 87, 0);
    need = sectors * 2352;
    /* The class driver reports invalid parameter for an undersized raw MDL. */
    if (out_size < need) return cd_finish(op, ov, done, 87, 0);
    error = output_bytes(out, out_size, need); if (error) return cd_finish(op, ov, done, error, 0);
    uint64_t capacity;
    error = cd_raw_capacity(op, &capacity);
    if (error) return cd_finish(op, ov, done, error, 0);
    if (offset > capacity || (uint64_t)sectors * 2048 > capacity - offset)
      return cd_finish(op, ov, done, 87, 0);
    uint32_t moved = 0, lba = (uint32_t)(offset / 2048);
    while (sectors) {
      uint32_t count = sectors > CIUKI_CD_SCSI_MAX_BYTES / 2352 ? CIUKI_CD_SCSI_MAX_BYTES / 2352 : sectors;
      cdb[0] = 0xbe; cdb[1] = mode == 0 ? 0x0c : mode == 1 ? 0x14 : 4;
      cdb[9] = mode == 2 ? 0xf0 : 0xf8; /* sync/header/user/EDC from drive, never reconstructed */
      put_be32(cdb + 2, lba); cdb[6] = (uint8_t)(count >> 16); put_be16(cdb + 7, count);
      error = cd_packet(op, cdb, (uint8_t *)out + moved, count * 2352, &n, 0);
      if (!error && n != count * 2352) error = 1117;
      if (error) return cd_finish(op, ov, done, error, 0);
      moved += n; sectors -= count; lba += count;
    }
    return cd_finish(op, ov, done, 0, moved);
  }
  case STORAGE_MEDIA_TYPES_EX:
    return cd_media_types(op, out, out_size, done, ov);
  case CD_GEOMETRY: case DISK_GEOMETRY: case CD_GEOMETRY_EX: case DISK_GEOMETRY_EX:
  case STORAGE_MEDIA_TYPES: {
    need = code == CD_GEOMETRY_EX || code == DISK_GEOMETRY_EX ? 32 : 24;
    error = output_bytes(out, out_size, need); if (error) return cd_finish(op, ov, done, error, 0);
    uint64_t size;
    error = cd_capacity(op, &size, data);
    if (error) return cd_finish(op, ov, done, error, 0);
    nd_copy(out, data, need);
    return cd_finish(op, ov, done, 0, need);
  }
  case STORAGE_NUMBER: {
    error = output_bytes(out, out_size, 12); if (error) return cd_finish(op, ov, done, error, 0);
    unsigned number = 0;
    for (unsigned slot = 0; slot < op->cursor->slot; slot++) {
      struct ciuki_media_cd_state state = {.version=CIUKI_MEDIA_CD_VERSION,.size=sizeof(state),.slot=slot};
      if (!media_ctl(op->fd, MEDIA_CD_STATE, &state, sizeof(state)) && state.present) number++;
    }
    wr32(data, 2); wr32(data + 4, number); wr32(data + 8, UINT32_MAX);
    nd_copy(out, data, 12); return cd_finish(op, ov, done, 0, 12);
  }
  case STORAGE_PROPERTY: {
    error = input_bytes(in, in_size, 12); if (error) return cd_finish(op, ov, done, error, 0);
    uint32_t property = rd32(in), query = rd32((uint8_t *)in + 4);
    if (property > 2 || query > 1) return cd_finish(op, ov, done, 50, 0);
    if(property==2)return cd_device_ids(op,query,out,out_size,done,ov);
    if (query == 1) return cd_finish(op, ov, done, 0, 0); /* PropertyExistsQuery */
    error = output_bytes(out, out_size, 8); if (error) return cd_finish(op, ov, done, error, 0);
    if (property == 1) {
      need = 32; wr32(data, need); wr32(data + 4, need); wr32(data + 8, CIUKI_CD_SCSI_MAX_BYTES);
      wr32(data + 12, CIUKI_CD_SCSI_MAX_BYTES / 4096 + 1);
      struct ciuki_media_cd_info info = {.version=CIUKI_MEDIA_CD_VERSION,.size=sizeof(info),.slot=op->cursor->slot};
      int e = media_ctl(op->fd, MEDIA_CD_INFO, &info, sizeof(info));
      if (e) return cd_finish(op, ov, done, cd_error(e), 0);
      data[20] = !(info.capabilities & CIUKI_CD_CAP_PACKET_DMA);
      data[24] = 2; /* BusTypeAtapi, live kernel block-read mode above */
    } else {
      uint8_t inquiry[36] = {0}; cdb[0] = 0x12; cdb[4] = sizeof(inquiry);
      error = cd_packet(op, cdb, inquiry, sizeof(inquiry), &n, 0);
      if (!error && n < 36) error = 1117;
      if (error) return cd_finish(op, ov, done, error, 0);
      need = 36; data[8] = inquiry[0] & 31; data[9] = inquiry[1] & 0x7f;
      data[10] = (inquiry[1] >> 7) & 1; data[11] = (inquiry[7] >> 1) & 1; wr32(data + 28, 2);
      wr32(data + 32, 36); nd_copy(data + need, inquiry, 36); need += 36;
      const unsigned widths[3] = {8,16,4}, starts[3] = {8,16,32};
      for (unsigned i = 0; i < 3; i++) {
        unsigned width = widths[i]; while (width && inquiry[starts[i]+width-1] == ' ') width--;
        wr32(data + 12 + 4*i, need); nd_copy(data + need, inquiry + starts[i], width); need += width + 1;
      }
      wr32(data, 40); wr32(data + 4, need); /* Version = sizeof XP STORAGE_DEVICE_DESCRIPTOR */
    }
    if (need > out_size) need = out_size;
    error = output_bytes(out, out_size, need); if (error) return cd_finish(op, ov, done, error, 0);
    nd_copy(out, data, need); return cd_finish(op, ov, done, 0, need);
  }
  case STORAGE_REMOVAL: case 0x24804u: {
    if (in_size < 1) return cd_finish(op, ov, done, 24, 0);
    error = input_bytes(in, in_size, 1); if (error) return cd_finish(op, ov, done, error, 0);
    struct ciuki_media_cd_tray r = {.version=CIUKI_MEDIA_CD_VERSION,.size=sizeof(r),.slot=op->cursor->slot,
                                   .action=*(uint8_t *)in ? 1u : 0u};
    int e=media_ctl(op->fd,MEDIA_CD_REMOVAL,&r,sizeof(r));
    return cd_finish(op, ov, done, e ? cd_error(e) : 0, 0);
  }
  default: {
    BOOL handled;
    BOOL ok=cd_extended_ioctl(op,code,in,in_size,out,out_size,done,ov,&handled);
    return handled ? ok : cd_finish(op, ov,done,ND_ERROR_INVALID_FUNCTION,0);
  }
  }
}
static void cursor_lock(struct nd_cursor *c) {
  while (__atomic_exchange_n(&c->lock, 1, __ATOMIC_ACQUIRE)) gate(CIUKI_SYS_YIELD, 0, 0, 0, 0);
}
/* Compact scalar metadata through the existing diagnostic transport. No
 * pointers are followed here; the kernel validates the entire grammar. */
static void device_record(const char *event,unsigned count,const char *const *names,const DWORD *values){
  char detail[160];unsigned at=0;
  for(unsigned i=0;i<count;i++){
    if(i)detail[at++]=':';
    for(const char *p=names[i];*p;p++)detail[at++]=*p;
    if(*names[i])detail[at++]='-';int shift=28;
    while(shift>0&&!((values[i]>>shift)&15))shift-=4;
    for(;shift>=0;shift-=4)detail[at++]="0123456789abcdef"[(values[i]>>shift)&15];
  }
  detail[at]=0;w32_diag(event,"kernel32.dll",detail);
}
static void cd_file_record(HANDLE h,DWORD action,uint64_t offset,DWORD requested,DWORD bytes,DWORD error,DWORD start){
  if(!secdrv_process())return;
  static const char *const names[]={"a","h","l","u","n","r","e","ms"};
  const DWORD values[]={action,(DWORD)(uintptr_t)h,(DWORD)offset,(DWORD)(offset>>32),requested,bytes,error,secdrv_tick()-start};
  device_record("cdrom-file",8,names,values);
}
BOOL k32_ntdev_seek(HANDLE h, int64_t distance, uint64_t *result, DWORD method) {
  DWORD start=secdrv_process()?secdrv_tick():0;
  if (method > 2) { SetLastError(87); return 0; }
  struct nd_operation active, *op = &active;
  DWORD error = operation_get(fd_of(h), op);
  if (error) { SetLastError(error); return 0; }
  struct nd_cursor *c = op->cursor; cursor_lock(c);
  uint64_t base = method == 1 ? c->position : 0;
  if (method == 2) { uint8_t geometry[32]; error = cd_capacity(op, &base, geometry); }
  uint64_t pos = base + (uint64_t)distance;
  if (!error && ((distance < 0 && (uint64_t)(-(distance + 1)) + 1 > base) || pos > INT64_MAX || (pos & 2047))) error = 87;
  if (!error) { c->position = pos; if (result) *result = pos; }
  uint64_t observed=c->position;
  __atomic_store_n(&c->lock, 0, __ATOMIC_RELEASE);
  operation_put(op);
  DWORD saved=GetLastError();cd_file_record(h,W32_F_SEEK,observed,0,0,error,start);SetLastError(saved);
  if (error) SetLastError(error);
  return !error;
}
static BOOL cd_read(struct nd_operation *op, void *buffer, DWORD bytes, DWORD *done, OVERLAPPED *ov) {
  struct nd_cursor *c = op->cursor;
  if (!c->readable) return cd_finish(op, ov, done, 5, 0);
  if ((!done && !ov) || (c->overlapped && !ov) || (bytes & 2047) || (!buffer && bytes)) return cd_finish(op, ov, done, 87, 0);
  if (bytes && IsBadWritePtr(buffer, bytes)) return cd_finish(op, ov, done, 998, 0);
  cursor_lock(c);
  uint64_t offset = ov ? (uint64_t)ov->offset_high << 32 | ov->offset : c->position;
  op->offset=offset;
  DWORD error = 0; uint32_t moved = 0;
  if ((offset & 2047) || offset / 2048 > UINT32_MAX || bytes / 2048 > (uint64_t)UINT32_MAX + 1 - offset / 2048) error = 87;
  while (!error && moved < bytes) {
    uint32_t count = (bytes - moved) / 2048, n;
    if (count > CIUKI_CD_SCSI_MAX_BYTES / 2048) count = CIUKI_CD_SCSI_MAX_BYTES / 2048;
    uint8_t cdb[12] = {0x28}; put_be32(cdb + 2, (uint32_t)((offset + moved) / 2048)); put_be16(cdb + 7, count);
    error = cd_packet(op, cdb, (uint8_t *)buffer + moved, count * 2048, &n, 0);
    if (!error && n != count * 2048) error = 1117;
    if (!error) moved += n;
  }
  /* NtReadFile's explicit offset is an atomic seek/read on synchronous
   * file objects. OVERLAPPED.Offset is input, not a returned cursor. */
  if (!error && !c->overlapped) c->position = offset + moved;
  __atomic_store_n(&c->lock, 0, __ATOMIC_RELEASE);
  return cd_finish(op, ov, done, error, moved);
}
BOOL k32_ntdev_rw(HANDLE h, void *buffer, DWORD bytes, DWORD *done, OVERLAPPED *ov, int write) {
  DWORD start=secdrv_process()?secdrv_tick():0;
  int fd = fd_of(h);
  table_lock();
  int kind = fd < 0 ? ND_NONE : nd_fd[fd].kind;
  table_unlock();
  if (write || kind == ND_SECDRV) {
    note_once(write ? LOG_WRITE : LOG_READ, write ? "nt-device-write-unsupported" : "nt-device-read-unsupported");
    return finish(ov, done, 1, 0);
  }
  struct nd_operation active;
  DWORD error = operation_get(fd, &active);
  if (error) return finish(ov, done, error, 0);
  BOOL ok = cd_read(&active, buffer, bytes, done, ov);
  DWORD saved=GetLastError();
  cd_file_record(h,W32_F_READ,active.offset,bytes,active.completed,ok?0:saved,start);
  operation_put(&active);
  SetLastError(saved);
  return ok;
}
/* Kernel diagnostics deduplicates codes under a separate process budget;
 * submit every operation so its bounded recent-operation tail stays current. */
static BOOL cdrom_ioctl(struct nd_operation *op,HANDLE h, DWORD code, void *in, DWORD in_size, void *out, DWORD out_size, DWORD *done, OVERLAPPED *ov) {
  BOOL ok;
  DWORD start=secdrv_tick();
  void *captured=0;
  unsigned access=(code>>14)&3;
  if(((access&1)&&!op->cursor->readable)||((access&2)&&!op->cursor->writable)){
    ok=finish(ov,done,5,0);goto record;
  }
  /* XP's I/O manager captures the entire declared input for buffered/direct
   * IOCTLs, including ignored tails, before dispatching a class command. */
  if((code&3)!=3&&in_size){
    if(!in || IsBadReadPtr(in,in_size)){ok=finish(ov,done,in?998:87,0);goto record;}
    captured=k32_alloc(in_size);
    if(!captured){ok=finish(ov,done,8,0);goto record;}
    nd_copy(captured,in,in_size);in=captured;
  }
  if (code == ND_IOCTL_SCSI_PASS_THROUGH || code == ND_IOCTL_SCSI_PASS_THROUGH_DIRECT)
    ok = pass_through(op, code, in, in_size, out, out_size, done, ov);
  else if (code == ND_IOCTL_SCSI_GET_ADDRESS) {
    DWORD error = output_bytes(out, out_size, 8);
    if (!error) {
      uint8_t a[8] = {8, 0, 0, 0, (uint8_t)(op->cursor->slot / 2), 0, (uint8_t)(op->cursor->slot % 2), 0};
      nd_copy(out, a, sizeof(a));
      op->completed=8;
    }
    ok = finish(ov, done, error, 8);
  } else ok = class_ioctl(op, code, in, in_size, out, out_size, done, ov);
record: ;
  DWORD saved = GetLastError();
  if(captured)k32_free(captured,in_size);
  static const char *const names[]={"code","in","out","result","h","n","ms"};
  const DWORD values[]={code,in_size,out_size,ok?0:saved,(DWORD)(uintptr_t)h,op->completed,secdrv_tick()-start};
  if(code==CD_RAW_READ || code==ND_IOCTL_SCSI_PASS_THROUGH || code==ND_IOCTL_SCSI_PASS_THROUGH_DIRECT){
    /* v2: seven common fields, offset low/high, sectors, opcode,
     * requested/actual bytes, status, packed sense length/key/ASC/ASCQ.
     * At most 137 characters; the existing 208-byte transport fits it. */
    static const char *const fields[]={"v2","","","","","","","","","","","","","",""};
    const struct nd_control_observation *c=&op->control;
    const DWORD v[]={values[0],values[1],values[2],values[3],values[4],values[5],values[6],
      (DWORD)c->offset,(DWORD)(c->offset>>32),c->sectors,c->opcode,c->requested,c->transferred,c->status,c->sense};
    device_record("cdrom-ioctl",15,fields,v);
  }else device_record("cdrom-ioctl",7,names,values);
  SetLastError(saved);
  return ok;
}
BOOL k32_ntdev_ioctl(HANDLE h, DWORD code, void *in, DWORD in_size, void *out, DWORD out_size, DWORD *done, OVERLAPPED *ov) {
  int fd = fd_of(h);
  table_lock();
  int kind = fd < 0 ? ND_NONE : nd_fd[fd].kind;
  table_unlock();
  if (kind == ND_NONE) return finish(ov, done, ND_ERROR_INVALID_HANDLE, 0);
  if (kind == ND_SECDRV) return secdrv_ioctl(code, in, in_size, out, out_size, done, ov);
  struct nd_operation active;
  DWORD error = operation_get(fd, &active);
  if (error) return finish(ov, done, error, 0);
  BOOL ok = cdrom_ioctl(&active,h, code, in, in_size, out, out_size, done, ov);
  operation_put(&active);
  return ok;
}
