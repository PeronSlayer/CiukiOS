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
extern int32_t k32_ntdev_host_gate(uint32_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
extern uint32_t k32_ntdev_host_tick(void);
#endif
/* ebx, ecx, edx, esi of the native call (DEVCTL takes four). */
static int32_t gate(uint32_t op, uintptr_t ebx, uintptr_t ecx, uintptr_t edx, uintptr_t esi) {
#ifdef W32_HOST_MODEL
  return k32_ntdev_host_gate(op, ebx, ecx, edx, esi);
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
#define ND_GENERIC_ALL 0x10000000u
#define ND_MAXIMUM_ALLOWED 0x02000000u
#define ND_FILE_READ_DATA 1u
#define ND_FILE_WRITE_DATA 2u
#define ND_SLOTS 16u /* STORAGE_DISKS: optical slot = ATA channel * 2 + unit */

enum { ND_NONE, ND_SECDRV, ND_CDROM };
static struct { volatile uint8_t kind, slot, readable, writable; } nd_fd[W32_NATIVE_FD_MAX];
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
  return fd >= 0 && nd_fd[fd].kind != ND_NONE;
}
void k32_ntdev_forget(int fd) {
  if (fd >= 0 && (uint32_t)fd < W32_NATIVE_FD_MAX) { nd_fd[fd].kind = ND_NONE; nd_fd[fd].slot = 0; nd_fd[fd].readable = nd_fd[fd].writable = 0; }
}
/* DuplicateHandle: the copy names the same device. */
void k32_ntdev_copy(int from, int to) {
  if (to < 0 || (uint32_t)to >= W32_NATIVE_FD_MAX) return;
  if (from < 0 || (uint32_t)from >= W32_NATIVE_FD_MAX) { k32_ntdev_forget(to); return; }
  nd_fd[to].slot = nd_fd[from].slot; nd_fd[to].readable = nd_fd[from].readable; nd_fd[to].writable = nd_fd[from].writable;
  nd_fd[to].kind = nd_fd[from].kind;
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
  (void)share; (void)flags;
  int letter, nth, kind = parse(name, &letter, &nth);
  if (!k32_ntdev_name(name)) return invalid(ND_ERROR_FILE_NOT_FOUND);
  if (disposition < 1 || disposition > 5) return invalid(ND_ERROR_INVALID_PARAMETER);
  int32_t fd = gate(CIUKI_SYS_OPEN, (uintptr_t)(kind == 1 ? "/dev/null" : "/dev/media"), O_RDONLY | O_CLOEXEC, 0, 0);
  if (fd < 0) return invalid(fd == -EMFILE || fd == -ENFILE ? ND_ERROR_TOO_MANY_OPEN_FILES : fd == -ENOMEM ? ND_ERROR_NOT_ENOUGH_MEMORY : ND_ERROR_FILE_NOT_FOUND);
  if ((uint32_t)fd >= W32_NATIVE_FD_MAX) { gate(CIUKI_SYS_CLOSE, (uint32_t)fd, 0, 0, 0); return invalid(ND_ERROR_TOO_MANY_OPEN_FILES); }
  int slot = 0;
  if (kind == 2 && (slot = cd_slot(fd, letter, nth)) < 0) {
    gate(CIUKI_SYS_CLOSE, (uint32_t)fd, 0, 0, 0);
    return invalid(ND_ERROR_FILE_NOT_FOUND);   /* no optical drive of that letter or number */
  }
  HANDLE h = (HANDLE)(uintptr_t)W32_NATIVE_STD_HANDLE(fd);
  if (sa && sa->inherit && !k32_native_set_inherit(h, 1)) { gate(CIUKI_SYS_CLOSE, (uint32_t)fd, 0, 0, 0); return (HANDLE)(intptr_t)-1; }
  nd_fd[fd].slot = (uint8_t)slot;
  nd_fd[fd].readable = (access & (ND_GENERIC_READ | ND_GENERIC_ALL | ND_MAXIMUM_ALLOWED | ND_FILE_READ_DATA)) != 0;
  nd_fd[fd].writable = (access & (ND_GENERIC_WRITE | ND_GENERIC_ALL | ND_MAXIMUM_ALLOWED | ND_FILE_WRITE_DATA)) != 0;
  nd_fd[fd].kind = (uint8_t)(kind == 1 ? ND_SECDRV : ND_CDROM);
  note_once(kind == 1 ? LOG_SECDRV_OPEN : LOG_CD_OPEN, kind == 1 ? "secdrv-open" : "nt-cdrom-open");
  SetLastError(0);
  return h;
}

/* A synchronous completion reported through an OVERLAPPED too, as
 * files.c's io() reports one (GetOverlappedResult's encoding). */
static BOOL finish(OVERLAPPED *ov, DWORD *done, DWORD error, DWORD bytes) {
  if (done) *done = error ? 0 : bytes;
  if (ov) {
    ov->internal = error ? 0xc0070000u | (error & 0xffffu) : 0;
    ov->internal_high = error ? 0 : bytes;
    if (ov->event) SetEvent(ov->event);
  }
  if (error) { SetLastError(error); return 0; }
  return 1;
}
BOOL k32_ntdev_rw(HANDLE h, DWORD *done, OVERLAPPED *ov, int write) {
  (void)h;
  note_once(write ? LOG_WRITE : LOG_READ, write ? "nt-device-write-unsupported" : "nt-device-read-unsupported");
  return finish(ov, done, ND_ERROR_INVALID_FUNCTION, 0);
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
static BOOL pass_through(int fd, DWORD code, void *in, DWORD in_size, void *out, DWORD out_size, DWORD *done, OVERLAPPED *ov) {
  int direct = code == ND_IOCTL_SCSI_PASS_THROUGH_DIRECT;
  if (!nd_fd[fd].readable || !nd_fd[fd].writable) return finish(ov, done, ND_ERROR_ACCESS_DENIED, 0);
  if (!in || !out || in_size < sizeof(struct nd_spt)) return finish(ov, done, ND_ERROR_INVALID_PARAMETER, 0);
  if (out_size < sizeof(struct nd_spt)) return finish(ov, done, ND_ERROR_INSUFFICIENT_BUFFER, 0);
  if (IsBadReadPtr(in, in_size) || IsBadWritePtr(out, out_size)) return finish(ov, done, ND_ERROR_NOACCESS, 0);
  struct nd_spt s;
  nd_copy(&s, in, sizeof(s));   /* read once */
  uint32_t n = s.data_transfer_length, sense_n = s.sense_info_length;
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
  struct ciuki_media_cd_scsi r = {.version = CIUKI_MEDIA_CD_VERSION, .size = sizeof(r), .slot = nd_fd[fd].slot,
                                  .cdb_length = s.cdb_length, .buffer = (uint32_t)(uintptr_t)data, .buffer_bytes = n,
                                  .direction = data_out ? CIUKI_CD_SCSI_DATA_OUT : CIUKI_CD_SCSI_DATA_IN,
                                  /* Round 5 (review R2-4): TimeOutValue goes to the kernel, which
                                   * honours it for an administrator (MEDIA_CD_SCSI, abi.h) and
                                   * refuses one above 30 hours (EINVAL: ERROR_INVALID_PARAMETER,
                                   * as ReactOS's SPTI library); 0 keeps the kernel's deadline. */
                                  .timeout_seconds = s.timeout_value};
  nd_copy(r.cdb, s.cdb, s.cdb_length);
  int32_t e = media_ctl(fd, MEDIA_CD_SCSI, &r, sizeof(r));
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
  return finish(ov, done, 0, returned);
}
static BOOL cdrom_ioctl(int fd, DWORD code, void *in, DWORD in_size, void *out, DWORD out_size, DWORD *done, OVERLAPPED *ov) {
  if (code == ND_IOCTL_SCSI_PASS_THROUGH || code == ND_IOCTL_SCSI_PASS_THROUGH_DIRECT)
    return pass_through(fd, code, in, in_size, out, out_size, done, ov);
  if (code == ND_IOCTL_SCSI_GET_ADDRESS) {
    /* XP's atapi.sys presents each IDE channel as a SCSI port. */
    if (!out) return finish(ov, done, ND_ERROR_INVALID_PARAMETER, 0);
    if (out_size < 8) return finish(ov, done, ND_ERROR_INSUFFICIENT_BUFFER, 0);
    if (IsBadWritePtr(out, 8)) return finish(ov, done, ND_ERROR_NOACCESS, 0);
    uint8_t a[8] = {8, 0, 0, 0, (uint8_t)(nd_fd[fd].slot / 2), 0, (uint8_t)(nd_fd[fd].slot % 2), 0};
    nd_copy(out, a, sizeof(a));
    return finish(ov, done, 0, 8);
  }
  note_once(LOG_CD_IOCTL, "nt-cdrom-ioctl-unsupported");
  return finish(ov, done, ND_ERROR_INVALID_FUNCTION, 0);
}
BOOL k32_ntdev_ioctl(HANDLE h, DWORD code, void *in, DWORD in_size, void *out, DWORD out_size, DWORD *done, OVERLAPPED *ov) {
  int fd = fd_of(h);
  if (fd < 0 || nd_fd[fd].kind == ND_NONE) return finish(ov, done, ND_ERROR_INVALID_HANDLE, 0);
  if (nd_fd[fd].kind == ND_SECDRV) return secdrv_ioctl(code, in, in_size, out, out_size, done, ov);
  return cdrom_ioctl(fd, code, in, in_size, out, out_size, done, ov);
}
