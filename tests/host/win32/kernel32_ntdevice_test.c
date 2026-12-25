/* fx-safedisc round 4 (path B): the production kernel32 NT device layer
 * (ntdevice.c, through files.c's CreateFileA, DeviceIoControl, ReadFile,
 * WriteFile, CloseHandle and DuplicateHandle paths) over a model of the
 * native calls: /dev/null, and /dev/media with two optical drives and a
 * synthetic Mode 1 disc whose mastered unreadable sectors answer MEDIUM
 * ERROR. Expected values: secdrv.sys 4.3.86 as RibShark's SafeDiscShim
 * (commit 759b1039, src/secdrv_ioctl.cpp) documents it and Wine bug 30155
 * traces it (request 0xEF002407, 0x514 bytes in, 0x610 or 0xC18 out);
 * Microsoft Learn ntddscsi.h and Wine 10.0 for the SCSI pass-through.
 * Synthetic bytes only, no disc image. Built -m32 with ASan/UBSan.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#include <w32/shims.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s (error %u)\n", __LINE__, #c, (unsigned)GetLastError()); abort(); } } while (0)
static unsigned trace_begins;
void w32_trace_begin(void){trace_begins++;}
extern int k32_native_std(HANDLE);
extern BOOL k32_native_close(HANDLE);
extern BOOL k32_native_duplicate(HANDLE, HANDLE *, BOOL, DWORD);
extern int k32_ntdev_is(HANDLE);
extern int k32_ntdev_name(const char *);
extern uint32_t k32_secdrv_answer(const uint8_t *, uint32_t, uint8_t *, uint32_t, uint32_t);
BOOL W32API DeviceIoControl(HANDLE, DWORD, void *, DWORD, void *, DWORD, DWORD *, OVERLAPPED *);

/* --- host model of the kernel32 core the layers call ------------------ */
DWORD W32API GetSystemDirectoryA(char *, DWORD) __attribute__((weak));
DWORD W32API GetSystemDirectoryA(char *p, DWORD n) { (void)p; (void)n; abort(); }
DWORD W32API GetWindowsDirectoryA(char *, DWORD) __attribute__((weak));
DWORD W32API GetWindowsDirectoryA(char *p, DWORD n) { (void)p; (void)n; abort(); }
DWORD W32API GetTempPathA(DWORD, char *) __attribute__((weak));
DWORD W32API GetTempPathA(DWORD n, char *p) { (void)p; (void)n; abort(); }
static _Thread_local DWORD last_error;
DWORD W32API GetLastError(void) { return last_error; }
void W32API SetLastError(DWORD e) { last_error = e; }
int k32_status(int32_t s) { if (!s) return 1; SetLastError(87); return 0; }
/* H0 SPTI uses a low-address capture: VirtualQuery's public x86 record cannot
 * describe a 64-bit malloc address. Other fixture allocations use ASan's heap. */
static _Alignas(16) uint8_t low_capture[8192];
static unsigned use_low_capture __attribute__((unused)), low_capture_busy;
void *k32_alloc(DWORD n) {
  if(use_low_capture){CHECK(!low_capture_busy&&n<=sizeof(low_capture));low_capture_busy=1;return low_capture;}
  return calloc(1, n);
}
void k32_free(void *p, DWORD n) {
  (void)n;if(p==low_capture){CHECK(low_capture_busy);low_capture_busy=0;}else free(p);
}
static unsigned events_set;
static OVERLAPPED *completion_observer;
static DWORD observed_status __attribute__((unused)), observed_bytes __attribute__((unused));
#define EVENT_HANDLE ((HANDLE)(uintptr_t)0x6000)
BOOL W32API SetEvent(HANDLE h) {
  CHECK(h == EVENT_HANDLE); events_set++;
  if(completion_observer){observed_status=completion_observer->internal;observed_bytes=completion_observer->internal_high;}
  return 1;
}
BOOL W32API CloseHandle(HANDLE h) {
  if (k32_native_std(h) >= 0) return k32_native_close(h);
  SetLastError(6);
  return 0;
}
/* The log (w32_diag): every reason, in order. */
static char diag_log[1024];
static unsigned diag_changes_error;
void k32_protect(const char *,const char *);
void w32_diag(const char *kind, const char *dll, const char *reason) {
  if(!strcmp(kind,"cdrom-ioctl")){k32_protect("nt-cdrom-ioctl",reason);if(diag_changes_error)SetLastError(0xbad);return;}
  if(!strcmp(kind,"cdrom-file")){k32_protect("nt-cdrom-file",reason);if(diag_changes_error)SetLastError(0xbad);return;}
  CHECK(!strcmp(kind, "warning") && !strcmp(dll, "kernel32.dll"));
  CHECK(strlen(diag_log) + strlen(reason) + 2 < sizeof(diag_log));
  strcat(diag_log, reason); strcat(diag_log, ";");
}
static unsigned diag_count(const char *reason) {
  unsigned n = 0; size_t len = strlen(reason);
  for (const char *p = diag_log; (p = strstr(p, reason)); p += len) if (p[len] == ';') n++;
  return n;
}
/* fx-safedisc round 6: the protection records (core.c k32_protect and
 * k32_protect_hex in production; the kernel decides whether the process is
 * traced), kept here as "SITE:DETAIL;" text. */
static char protect_log[4096];
int k32_protect_on(void) { return 1; }
void k32_protect(const char *site, const char *detail) {
  CHECK(strlen(site) + 1 + strlen(detail) <= 120);   /* production keeps 120 characters of SITE:DETAIL */
  CHECK(strlen(site) + strlen(detail) + 3 < sizeof(protect_log));
  if (strlen(protect_log) + strlen(site) + strlen(detail) + 3 >= sizeof(protect_log)) protect_log[0] = 0;   /* the earlier rounds */
  strcat(protect_log, site); strcat(protect_log, ":"); strcat(protect_log, detail); strcat(protect_log, ";");
}
void k32_protect_hex(const char *site, unsigned count, ...) {
  char detail[124] = "";
  va_list ap;
  va_start(ap, count);
  for (unsigned i = 0; i < count; i++) {
    const char *name = va_arg(ap, const char *);
    DWORD value = va_arg(ap, DWORD);
    size_t at = strlen(detail);
    snprintf(detail + at, sizeof(detail) - at, "%s%s-%x", i ? ":" : "", name, (unsigned)value);
  }
  va_end(ap);
  k32_protect(site, detail);
}
static int protected(const char *record) {
  size_t n = strlen(record);
  for (const char *p = protect_log; (p = strstr(p, record)); p += n)
    if ((p == protect_log || p[-1] == ';') && p[n] == ';') return 1;
  return 0;
}
/* The shim set of this process (ntdll's w32_shims). */
static struct ciuki_w32_compat test_shims;
const struct ciuki_w32_compat *w32_shim_current(void) { return &test_shims; }
static void process(int version, int secdrv) {
  memset(&test_shims, 0, sizeof(test_shims));
  if (version) { test_shims.mask |= W32_SHIM_BIT(W32_SH_VERSION); test_shims.version = (uint32_t)version; }
  if (secdrv) test_shims.mask |= W32_SHIM_BIT(W32_SH_SECDRV);
}
/* The memory query behind IsBadReadPtr/IsBadWritePtr (wide.c): one page
 * without access, one read-only, everything else read-write. */
static _Alignas(4096) uint8_t noaccess_page[4096], readonly_page[4096];
static _Alignas(4096) uint8_t buffered_pages[8192];
DWORD W32API VirtualQuery(const void *p, struct ciuki_w32_memory_info *m, DWORD bytes) {
  CHECK(bytes == sizeof(*m));
  uintptr_t at = (uintptr_t)p & ~(uintptr_t)4095;
  memset(m, 0, sizeof(*m));
  m->base = m->allocation_base = (uint32_t)at; m->region_size = 4096; m->state = 0x1000; m->type = 0x20000;
  m->protect = at == (uintptr_t)noaccess_page || at == (uintptr_t)(buffered_pages+4096) ? 0x01 : at == (uintptr_t)readonly_page ? 0x02 : 0x04;
  m->allocation_protect = m->protect;
  return sizeof(*m);
}
/* The file service: the Windows 98 path a name not taken by ntdevice.c
 * reaches (a device name without a VxD: ERROR_FILE_NOT_FOUND). */
static unsigned file_opens;
static unsigned device_traces __attribute__((unused));
static uint32_t traced_device_code __attribute__((unused));
int32_t w32_ciuki_call(void *record, uint32_t bytes) {
  (void)bytes;
  if(((struct ciuki_w32_header *)record)->operation==W32_DIAGNOSTIC){
    struct ciuki_w32_diagnostic *d=record;struct ciuki_w32_trace r;
    CHECK(d->kind==CIUKI_W32_DIAG_TRACE);memcpy(&r,d->payload,sizeof(r));
    CHECK(!strcmp(r.symbol,"DeviceIoControl")&&r.event==CIUKI_W32_TRACE_ENTER&&!r.id);
    device_traces++;traced_device_code=r.value[0];return 0;
  }
  struct ciuki_w32_file_args *a = record;
  /* The pre-R18 wrapper sends a native CD handle to the W32 object service
   * for seek. That service has no such handle: model its error, so parent
   * controls fail on API behavior rather than an OPEN-only fixture guard. */
  if (a->action == W32_F_SEEK) { a->error = 6; return 0; }
  CHECK(a->action == W32_F_OPEN);
  file_opens++; a->error = 2; a->result = 0;
  return 0;
}

/* --- the native calls: descriptors 100..131 ---------------------------- */
#define FD0 100
#define FDS 32
enum { FD_FREE, FD_NULL, FD_MEDIA };
static int fds[FDS], cloexec[FDS];
static unsigned opens, live, devctls;
/* Two optical drives: slot 1 (primary slave, E:) and slot 2 (secondary
 * master, F:). Slot 0 is a fixed disk (no optical drive). */
#define DISC_SECTORS 12000u
#define BAD_FIRST 2317u
#define BAD_COUNT 743u
static struct {
  int admin, transport_error;
  unsigned packets, refused, slot_packets[16], pregap_reads, bad_answers, written, last_direction, last_timeout, last_bytes;
  unsigned read_sense_key, read_sense_asc, read_sense_ascq;
  uint8_t out[4096];
} model;
static int fd_index(int32_t fd) { return fd >= FD0 && fd < FD0 + FDS && fds[fd - FD0] ? fd - FD0 : -1; }
static uint8_t lba_byte(uint32_t lba, unsigned i) { return (uint8_t)(lba * 0x9du + (lba >> 8) * 0x3bu + i * 13u + (i >> 8)); }
static void user_data(int32_t lba, uint8_t *out) {
  if (lba < 0) { memset(out, 0, 2048); return; }                     /* pregap: zero Mode 1 sectors */
  for (unsigned i = 0; i < 2048; i++) out[i] = lba_byte((uint32_t)lba, i);
  if (lba == 16) { memset(out, 0, 2048); out[0] = 1; memcpy(out + 1, "CD001", 5); out[6] = 1; }   /* ECMA-119 PVD */
}
static void raw_sector(int32_t lba, uint8_t *o) {
  uint32_t f = (uint32_t)(lba + 150);
  memset(o, 0xff, 12); o[0] = o[11] = 0;
  o[12] = (uint8_t)(f / 4500 / 10 << 4 | f / 4500 % 10); o[13] = (uint8_t)(f / 75 % 60 / 10 << 4 | f / 75 % 60 % 10);
  o[14] = (uint8_t)(f % 75 / 10 << 4 | f % 75 % 10); o[15] = 1;
  user_data(lba, o + 16); memset(o + 2064, 0, 288);
}
static int check_condition(struct ciuki_media_cd_scsi *r, uint8_t key, uint8_t asc, uint8_t ascq, uint32_t info) {
  memset(r->sense, 0, sizeof(r->sense));
  r->sense[0] = 0xf0; r->sense[2] = key; r->sense[7] = 10; r->sense[12] = asc; r->sense[13] = ascq;
  r->sense[3] = (uint8_t)(info >> 24); r->sense[4] = (uint8_t)(info >> 16); r->sense[5] = (uint8_t)(info >> 8); r->sense[6] = (uint8_t)info;
  r->sense_bytes = 18; r->status = CIUKI_CD_SCSI_CHECK_CONDITION; r->done = 0;
  return 0;
}
static int bad(int32_t lba, uint32_t count) { return lba < (int32_t)(BAD_FIRST + BAD_COUNT) && lba + (int32_t)count > (int32_t)BAD_FIRST; }
/* MEDIA_CD_SCSI as the kernel answers it (media_cd.c): the record checks,
 * the read-only list and DATA_IN for a non-administrator, the full set for
 * an administrator. */
static int scsi(struct ciuki_media_cd_scsi *r) {
  if (r->version != CIUKI_MEDIA_CD_VERSION || r->size != sizeof(*r)) return -EINVAL;
  if (!r->cdb_length || r->cdb_length > 16 || r->buffer_bytes > CIUKI_CD_SCSI_MAX_BYTES || (r->buffer_bytes && !r->buffer) ||
      r->direction > CIUKI_CD_SCSI_DATA_OUT || r->reserved || r->timeout_seconds > CIUKI_CD_SCSI_TIMEOUT_MAX) return -EINVAL;
  if (r->slot != 1 && r->slot != 2) return -ENODEV;
  model.last_timeout = r->timeout_seconds; model.last_bytes = r->buffer_bytes;
  const uint8_t *c = r->cdb; uint8_t *buffer = (uint8_t *)(uintptr_t)r->buffer;
  int out = r->direction == CIUKI_CD_SCSI_DATA_OUT, listed = 0;
  model.last_direction = r->direction;
  switch (c[0]) {
  case 0x00: case 0x03: case 0x12: case 0x25: case 0x28: case 0x43: case 0xbe: listed = 1; break;
  }
  if (!model.admin && (!listed || out)) { model.refused++; return -EPERM; }
  if (listed && out && r->buffer_bytes) return -EINVAL;
  if (model.transport_error) return -EIO;
  model.packets++; model.slot_packets[r->slot]++;
  r->status = CIUKI_CD_SCSI_GOOD; r->sense_bytes = 0; r->done = 0; r->overrun = 0; r->generation = 1;
  if ((c[0] == 0x28 || c[0] == 0xbe) && model.read_sense_key)
    return check_condition(r, model.read_sense_key, model.read_sense_asc, model.read_sense_ascq, 0);
  switch (c[0]) {
  case 0x00: case 0x1e: return 0;
  case 0x12: {
    uint8_t inq[36] = {5, 0x80, 0, 0x32, 31};
    memcpy(inq + 8, "CIUKIOS ", 8); memcpy(inq + 16, "SYNTHETIC CD    ", 16); memcpy(inq + 32, "1.00", 4);
    uint32_t sent = c[4] < 36 ? c[4] : 36, n = sent < r->buffer_bytes ? sent : r->buffer_bytes;
    memcpy(buffer, inq, n); r->done = n; r->overrun = sent - n; return 0;
  }
  case 0x28: {
    int32_t lba = (int32_t)((uint32_t)c[2] << 24 | (uint32_t)c[3] << 16 | (uint32_t)c[4] << 8 | c[5]);
    uint32_t count = (uint32_t)c[7] << 8 | c[8];
    if (lba < 0 || (uint32_t)lba + count > DISC_SECTORS) return check_condition(r, 5, 0x21, 0, 0);
    if (bad(lba, count)) { model.bad_answers++; return check_condition(r, 3, 0x11, 5, lba > (int32_t)BAD_FIRST ? (uint32_t)lba : BAD_FIRST); }
    CHECK(r->buffer_bytes >= count * 2048);
    for (uint32_t i = 0; i < count; i++) user_data(lba + (int32_t)i, buffer + i * 2048);
    r->done = count * 2048; return 0;
  }
  case 0xbe: {
    int32_t lba = (int32_t)((uint32_t)c[2] << 24 | (uint32_t)c[3] << 16 | (uint32_t)c[4] << 8 | c[5]);
    uint32_t count = (uint32_t)c[6] << 16 | (uint32_t)c[7] << 8 | c[8];
    unsigned per = c[9] == 0xf8 ? 2352 : c[9] == 0x10 ? 2048 : 0;
    CHECK(per);
    if (lba < -150 || lba + (int32_t)count > (int32_t)DISC_SECTORS) return check_condition(r, 5, 0x21, 0, 0);
    if (lba < 0) model.pregap_reads++;
    if (bad(lba, count)) { model.bad_answers++; return check_condition(r, 3, 0x11, 5, lba > (int32_t)BAD_FIRST ? (uint32_t)lba : BAD_FIRST); }
    CHECK(r->buffer_bytes >= count * per);
    for (uint32_t i = 0; i < count; i++) {
      if (per == 2352) raw_sector(lba + (int32_t)i, buffer + i * per);
      else user_data(lba + (int32_t)i, buffer + i * per);
    }
    r->done = count * per; return 0;
  }
  case 0x2a:   /* an administrator's WRITE(10): the data-out bytes */
    CHECK(out && r->buffer_bytes <= sizeof(model.out));
    memcpy(model.out, buffer, r->buffer_bytes); model.written += r->buffer_bytes; r->done = r->buffer_bytes; return 0;
  default: return -EIO;
  }
}
extern int32_t k32_cdrom_audio_fake(uint32_t,void *) __attribute__((weak));
extern int32_t k32_cdrom_info_fake(struct ciuki_media_cd_info *) __attribute__((weak));
extern int32_t k32_cdrom_file_fake(uint32_t,struct ciuki_media_cd_tray *) __attribute__((weak));
extern int32_t k32_cdrom_policy_fake(struct ciuki_media_cd_policy *) __attribute__((weak));
static int32_t devctl(int i, uint32_t op, void *record, uint32_t bytes) {
  devctls++;
  if (fds[i] != FD_MEDIA) return -ENOTTY;
  if(op==MEDIA_CD_POLICY&&k32_cdrom_policy_fake)return k32_cdrom_policy_fake(record);
  if((op==MEDIA_CD_EJECTION||op==MEDIA_CD_MCN)&&k32_cdrom_file_fake)return k32_cdrom_file_fake(op,record);
  if ((op == MEDIA_CD_PLAY || op == MEDIA_CD_PAUSE || op == MEDIA_CD_TRAY) && k32_cdrom_audio_fake)
    return k32_cdrom_audio_fake(op,record);
  if (op == MEDIA_CD_INFO && k32_cdrom_info_fake) {
    CHECK(bytes==sizeof(struct ciuki_media_cd_info));return k32_cdrom_info_fake(record);
  }
  if (op == MEDIA_CD_STATE) {
    struct ciuki_media_cd_state *s = record;
    CHECK(bytes == sizeof(*s) && s->version == CIUKI_MEDIA_CD_VERSION && s->size == sizeof(*s));
    if (s->slot >= 16) return -EINVAL;
    s->present = s->slot == 1 || s->slot == 2;
    s->letter = s->slot == 1 ? 4 : s->slot == 2 ? 5 : 26;
    return 0;
  }
  if (op == MEDIA_CD_REMOVAL) {
    struct ciuki_media_cd_tray *r=record;
    CHECK(bytes==sizeof(*r)&&r->version==1&&r->slot==1&&r->action<=1);
    return 0;
  }
  if (op == MEDIA_CD_SCSI || op == MEDIA_CD_CLASS_PACKET) {
    CHECK(bytes == sizeof(struct ciuki_media_cd_scsi));return scsi(record);
  }
  return -ENOTTY;
}
static int32_t native(uint32_t op, uintptr_t ebx, uintptr_t ecx, uintptr_t edx, uintptr_t esi) {
  if (op == CIUKI_SYS_OPEN) {
    const char *path = (const char *)ebx;
    int kind = !strcmp(path, "/dev/null") ? FD_NULL : !strcmp(path, "/dev/media") ? FD_MEDIA : FD_FREE;
    CHECK(kind != FD_FREE && (ecx == (O_RDONLY | O_CLOEXEC) || (kind==FD_MEDIA&&ecx==(O_RDWR|O_CLOEXEC))));
    for (int i = 0; i < FDS; i++) if (!fds[i]) { fds[i] = kind; cloexec[i] = 1; opens++; live++; return FD0 + i; }
    return -EMFILE;
  }
  int i = fd_index((int32_t)ebx);
  if (i < 0) return -EBADF;
  switch (op) {
  case CIUKI_SYS_CLOSE: fds[i] = FD_FREE; live--; return 0;
  case CIUKI_SYS_DUP:
    for (int j = 0; j < FDS; j++) if (!fds[j]) { fds[j] = fds[i]; cloexec[j] = 0; live++; return FD0 + j; }
    return -EMFILE;
  case CIUKI_SYS_FCNTL:
    if (ecx == F_DUPFD_CLOEXEC) {
      for (int j = 0; j < FDS; j++) if (!fds[j]) { fds[j] = fds[i]; cloexec[j] = 1; live++; return FD0 + j; }
      return -EMFILE;
    }
    if (ecx == F_GETFD) return cloexec[i] ? FD_CLOEXEC : 0;
    if (ecx == F_SETFD) { cloexec[i] = (edx & FD_CLOEXEC) != 0; return 0; }
    return -EINVAL;
  case CIUKI_SYS_DEVCTL: return devctl(i, (uint32_t)ecx, (void *)edx, (uint32_t)esi);
  default: return -ENOSYS;
  }
}
extern void cdrom_duplicate_checkpoint(void) __attribute__((weak));
extern void cdrom_table_wait(void) __attribute__((weak));
int32_t k32_native_host_gate(uint32_t op, uintptr_t ebx, uintptr_t ecx, uint32_t edx) {
  int32_t result=native(op, ebx, ecx, edx, 0);
  if(op==CIUKI_SYS_DUP && result>=0 && cdrom_duplicate_checkpoint)cdrom_duplicate_checkpoint();
  return result;
}
int32_t k32_ntdev_host_gate(uint32_t op, uintptr_t ebx, uintptr_t ecx, uintptr_t edx, uintptr_t esi) {
  if(op==CIUKI_SYS_YIELD){if(cdrom_table_wait)cdrom_table_wait();return 0;}
  return native(op, ebx, ecx, edx, esi);
}
static uint32_t tick = 0x0012D687u;
uint32_t k32_ntdev_host_tick(void) { return tick; }

/* --- helpers ---------------------------------------------------------- */
#define GENERIC_RW 0xC0000000u
#define GENERIC_R 0x80000000u
#define SECDRV 0xEF002407u
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void expect_error(BOOL ok, DWORD error) { CHECK(!ok); CHECK(GetLastError() == error); }
static HANDLE open_name(const char *name, DWORD access) { return CreateFileA(name, access, 3, 0, 3, 0x80, 0); }
/* The request: version 4.3.86 as the protection sends it, a command and two
 * extra words. */
static uint8_t request[0x514];
static void make_request(uint32_t command, uint32_t x0, uint32_t x1) {
  memset(request, 0x5a, sizeof(request));
  wr32(request, 4); wr32(request + 4, 3); wr32(request + 8, 86);
  wr32(request + 0xC, command); wr32(request + 0x410, 8); wr32(request + 0x414, x0); wr32(request + 0x418, x1);
}
/* The verification words 4.3.86 writes (SafeDiscShim BuildVerificationData),
 * computed here independently: words 3, 2, 1 of the sequence, word 0 the
 * tick XOR them. */
static void expected_words(uint32_t t, uint32_t w[4]) {
  int32_t current = (int32_t)0xF367AC7F;
  w[0] = t;
  for (int i = 3; i > 0; i--) {
    current = (int32_t)(0x361962E9u - 0x0D5ACB1Bu * (uint32_t)current);
    w[i] = (uint32_t)current; w[0] ^= (uint32_t)current;
  }
}
static uint8_t answer[0xC18 + 16];
/* One request; on success the version, the verification words and the
 * extra data are checked; bytes the driver does not write keep 0xA5. */
static BOOL secdrv_call(HANDLE h, uint32_t command, uint32_t x0, uint32_t x1, DWORD out_size, DWORD *done) {
  make_request(command, x0, x1);
  memset(answer, 0xa5, sizeof(answer));
  *done = 0xdead;
  return DeviceIoControl(h, SECDRV, request, sizeof(request), answer, out_size, done, 0);
}
static void expect_answer(DWORD out_size, DWORD done, int extra_written, uint32_t extra) {
  uint32_t w[4]; expected_words(tick, w);
  CHECK(done == out_size && rd32(answer) == 4 && rd32(answer + 4) == 3 && rd32(answer + 8) == 86);
  for (unsigned i = 0; i < 4; i++) CHECK(rd32(answer + 0xC + 4 * i) == w[i]);
  CHECK(rd32(answer + 0x1C) == 0xa5a5a5a5u && rd32(answer + 0x408) == 0xa5a5a5a5u);   /* words 4..255 untouched */
  CHECK(rd32(answer + 0x40C) == 4);
  CHECK(extra_written ? rd32(answer + 0x410) == extra : rd32(answer + 0x410) == 0xa5a5a5a5u);
  CHECK(rd32(answer + 0x414) == 0xa5a5a5a5u && answer[out_size] == 0xa5);           /* nothing beyond */
}

/* --- the tests --------------------------------------------------------- */
static void regression_without_shims(void) {
  const char *names[] = { "\\\\.\\Secdrv", "\\\\.\\SECDRV", "\\\\.\\Global\\SecDrv", "\\\\.\\E:", "\\\\.\\CdRom0" };
  for (int round = 0; round < 3; round++) {
    /* 0: Windows 98 (no shim); 1: the version answer alone (XP, no
     * secdrv@1); 2: secdrv@1 with the Windows 98 version. */
    process(round == 1 ? 5 : 0, round == 2);
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
      int secdrv_name = i < 3, taken = secdrv_name ? round == 2 : round == 1;
      CHECK(k32_ntdev_name(names[i]) == taken);
      if (taken) continue;
      unsigned before = file_opens, o = opens;
      HANDLE h = open_name(names[i], GENERIC_RW);
      CHECK(h == K32_INVALID && GetLastError() == 2 && file_opens == before + 1 && opens == o);   /* the Windows 98 path */
    }
  }
  /* Windows 2000 and NT 4.0 answers are NT too; Windows 95 and 98 are not. */
  process(4, 0); CHECK(k32_ntdev_name("\\\\.\\E:"));
  process(3, 0); CHECK(k32_ntdev_name("\\\\.\\E:"));
  process(2, 0); CHECK(!k32_ntdev_name("\\\\.\\E:"));
  process(1, 0); CHECK(!k32_ntdev_name("\\\\.\\E:"));
  /* Not device names: a root directory, a path, other devices. */
  process(5, 1);
  const char *others[] = { "\\\\.\\E:\\", "E:", "\\\\.\\Secdrv\\x", "\\\\.\\Secdrv.sys", "\\\\.\\CdRom", "\\\\.\\CdRomX",
                           "\\\\?\\E:", "\\\\x\\Secdrv", "\\\\.\\mailslot\\x", "\\\\.\\EE:", 0 };
  for (unsigned i = 0; i < sizeof(others) / sizeof(others[0]); i++) CHECK(!k32_ntdev_name(others[i]));
  CHECK(!diag_log[0] && !devctls);
  puts("PASS fx-safedisc round 4 regression: without secdrv@1 no \\\\.\\Secdrv, without an NT version answer no drive names; such names reach the Windows 98 path");
}
static void secdrv_sequence(void) {
  process(5, 1);
  unsigned o = opens;
  HANDLE h = open_name("\\\\.\\Secdrv", GENERIC_RW);
  CHECK(h != K32_INVALID && k32_ntdev_is(h) && opens == o + 1 && fds[k32_native_std(h) - FD0] == FD_NULL);
  CHECK(cloexec[k32_native_std(h) - FD0] && diag_count("secdrv-open") == 1);
  DWORD done;
  /* The NT route of Wine bug 30155: command 0x3E with the 2.x answer size;
   * then every command 4.3.86 answers, with both sizes. */
  const DWORD sizes[2] = { 0xC18, 0x610 };
  for (unsigned s = 0; s < 2; s++) {
    DWORD size = sizes[s];
    CHECK(secdrv_call(h, 0x3E, 0, 0, size, &done)); expect_answer(size, done, 1, 0x5278D11Bu);
    CHECK(secdrv_call(h, 0x3C, 0, 0, size, &done)); expect_answer(size, done, 1, 0x400);
    CHECK(secdrv_call(h, 0x3D, 0, 0, size, &done)); expect_answer(size, done, 1, 0x2C8);
    CHECK(secdrv_call(h, 0x43, 0x98A64100u, 7, size, &done)); expect_answer(size, done, 1, 0);
    CHECK(secdrv_call(h, 0x43, 0x98A64100u, 0, size, &done)); expect_answer(size, done, 1, 0);
    expect_error(secdrv_call(h, 0x43, 0x98A64100u, 4, size, &done), 31);
    expect_error(secdrv_call(h, 0x43, 0x98A64100u, 8, size, &done), 31);
    expect_error(secdrv_call(h, 0x43, 0x98A64101u, 1, size, &done), 31);
    expect_error(secdrv_call(h, 0x42, 1, 1, size, &done), 31);
    expect_error(secdrv_call(h, 0x99, 0, 0, size, &done), 31);
    expect_error(secdrv_call(h, 0x3B, 0, 0, size, &done), 31);
    CHECK(done == 0);
    /* A failed command leaves the version words written, nothing else. */
    CHECK(rd32(answer) == 4 && rd32(answer + 8) == 86 && rd32(answer + 0xC) == 0xa5a5a5a5u && rd32(answer + 0x40C) == 0xa5a5a5a5u);
  }
  /* 0x3F, 0x40 and 0x41 need the 0xC18 answer. */
  CHECK(secdrv_call(h, 0x3F, 0x60, 0, 0xC18, &done)); expect_answer(0xC18, done, 1, 0);
  expect_error(secdrv_call(h, 0x3F, 0x61, 0, 0xC18, &done), 31);
  expect_error(secdrv_call(h, 0x3F, 0, 0, 0x610, &done), 31);
  CHECK(secdrv_call(h, 0x40, 1, 0x80, 0xC18, &done)); expect_answer(0xC18, done, 1, 0x56791283u);
  CHECK(secdrv_call(h, 0x40, 1, 0x81, 0xC18, &done)); expect_answer(0xC18, done, 1, 0x587C1284u);
  expect_error(secdrv_call(h, 0x40, 0, 1, 0xC18, &done), 31);
  expect_error(secdrv_call(h, 0x40, 1, 0, 0xC18, &done), 31);
  expect_error(secdrv_call(h, 0x40, 1, 1, 0x610, &done), 31);
  CHECK(secdrv_call(h, 0x41, 0x101, 0, 0xC18, &done)); expect_answer(0xC18, done, 0, 0);
  expect_error(secdrv_call(h, 0x41, 0x100, 0, 0xC18, &done), 31);
  expect_error(secdrv_call(h, 0x41, 1, 0, 0x610, &done), 31);
  /* The tick moves the verification words. */
  tick = 0xFFFFFFF0u;
  CHECK(secdrv_call(h, 0x3E, 0, 0, 0xC18, &done)); expect_answer(0xC18, done, 1, 0x5278D11Bu);
  tick = 0x0012D687u;
  /* Sizes: exactly 0x514 in, 0x610 or 0xC18 out; the version words are
   * not written then. */
  const DWORD bad_out[] = { 0, 0x60F, 0x611, 0xC17, 0xC19, 0x1000 };
  for (unsigned i = 0; i < sizeof(bad_out) / sizeof(bad_out[0]); i++) {
    make_request(0x3E, 0, 0); memset(answer, 0xa5, sizeof(answer));
    expect_error(DeviceIoControl(h, SECDRV, request, sizeof(request), answer, bad_out[i], &done, 0), 31);
    CHECK(rd32(answer) == 0xa5a5a5a5u && done == 0);
  }
  expect_error(DeviceIoControl(h, SECDRV, request, 0x513, answer, 0xC18, &done, 0), 31);
  expect_error(DeviceIoControl(h, SECDRV, request, 0x515, answer, 0xC18, &done, 0), 31);
  expect_error(DeviceIoControl(h, SECDRV, 0, 0x514, answer, 0xC18, &done, 0), 31);
  expect_error(DeviceIoControl(h, SECDRV, request, 0x514, 0, 0xC18, &done, 0), 31);
  /* Unusable buffers fail before any byte is touched (ERROR_NOACCESS). */
  expect_error(DeviceIoControl(h, SECDRV, noaccess_page, 0x514, answer, 0xC18, &done, 0), 998);
  expect_error(DeviceIoControl(h, SECDRV, request, 0x514, readonly_page, 0x610, &done, 0), 998);
  expect_error(DeviceIoControl(h, SECDRV, request, 0x514, noaccess_page + 4096 - 0x610 + 1, 0x610, &done, 0), 998);
  make_request(0x3E, 0, 0); memcpy(readonly_page, request, 0x514);   /* the model's read-only page holds a request */
  CHECK(DeviceIoControl(h, SECDRV, readonly_page, 0x514, answer, 0x610, &done, 0) && done == 0x610);   /* read-only input is fine */
  memset(readonly_page, 0, sizeof(readonly_page));
  /* The MS07-067 request: nothing read or copied, logged once. */
  memset(answer, 0xa5, sizeof(answer));
  expect_error(DeviceIoControl(h, 0xCA002813u, noaccess_page, 0x1000, answer, 0x100, &done, 0), 31);
  expect_error(DeviceIoControl(h, 0xCA002813u, request, 0x514, answer, 0x100, &done, 0), 31);
  CHECK(rd32(answer) == 0xa5a5a5a5u && diag_count("secdrv-ioctl-ca002813") == 1);
  /* Other codes: ERROR_INVALID_FUNCTION, logged once; ReadFile/WriteFile too. */
  expect_error(DeviceIoControl(h, 0x222000u, request, 0x514, answer, 0xC18, &done, 0), 1);
  expect_error(DeviceIoControl(h, 0x4D004u, request, 0x514, answer, 0xC18, &done, 0), 1);
  CHECK(diag_count("secdrv-ioctl-unknown") == 1);
  DWORD n;
  expect_error(ReadFile(h, answer, 16, &n, 0), 1);
  expect_error(WriteFile(h, answer, 16, &n, 0), 1);
  /* An OVERLAPPED gets the finished result and its event. */
  OVERLAPPED ov = { .event = EVENT_HANDLE };
  make_request(0x3E, 0, 0);
  CHECK(DeviceIoControl(h, SECDRV, request, sizeof(request), answer, 0xC18, &done, &ov) && ov.internal == 0 && ov.internal_high == 0xC18 && events_set == 1);
  expect_error(DeviceIoControl(h, 0x222000u, request, 0x514, answer, 0xC18, 0, &ov), 1);
  CHECK(ov.internal == 0xc0000010u && events_set == 2); /* STATUS_INVALID_DEVICE_REQUEST */
  /* Other spellings of the name; DuplicateHandle and CloseHandle. */
  HANDLE g = open_name("\\\\.\\Global\\SecDrv", GENERIC_RW), l = open_name("//./SECDRV", 0);
  CHECK(g != K32_INVALID && l != K32_INVALID && k32_ntdev_is(g) && k32_ntdev_is(l));
  HANDLE d;
  CHECK(k32_native_duplicate(h, &d, 0, 0) && k32_ntdev_is(d));
  CHECK(CloseHandle(h) && !k32_ntdev_is(h));
  CHECK(secdrv_call(d, 0x3E, 0, 0, 0x610, &done) && done == 0x610);
  HANDLE e;
  CHECK(k32_native_duplicate(d, &e, 1, 1) && k32_ntdev_is(e) && !k32_ntdev_is(d) && !cloexec[k32_native_std(e) - FD0]);   /* DUPLICATE_CLOSE_SOURCE */
  CHECK(CloseHandle(e) && CloseHandle(g) && CloseHandle(l) && !k32_ntdev_is(e));
  /* An inheritable handle (SECURITY_ATTRIBUTES.bInheritHandle). */
  SECURITY_ATTRIBUTES sa = { sizeof(sa), 0, 1 };
  HANDLE i = CreateFileA("\\\\.\\Secdrv", GENERIC_RW, 0, &sa, 3, 0, 0);
  CHECK(i != K32_INVALID && !cloexec[k32_native_std(i) - FD0] && CloseHandle(i));
  expect_error(CreateFileA("\\\\.\\Secdrv", GENERIC_RW, 0, 0, 9, 0, 0) != K32_INVALID, 87);
  CHECK(live == 0 && diag_count("secdrv-open") == 1);
  /* The pure function, directly: NULL buffers fail. */
  make_request(0x3E, 0, 0);
  CHECK(k32_secdrv_answer(0, 0x514, answer, 0xC18, 1) == 31 && k32_secdrv_answer(request, 0x514, 0, 0xC18, 1) == 31);
  CHECK(!k32_secdrv_answer(request, 0x514, answer, 0xC18, 1));
  puts("PASS fx-safedisc round 4 \\\\.\\Secdrv: request 0xEF002407 answered as secdrv.sys 4.3.86 (version 4.3.86, commands 0x3C-0x43 with their conditions, 0x42 and unknown commands STATUS_UNSUCCESSFUL, the verification words from the tick, the 0x610/0xC18 answers, nothing cleared), sizes and unusable buffers refused, 0xCA002813 touches nothing, other codes/ReadFile/WriteFile ERROR_INVALID_FUNCTION, overlapped completion, names, duplicate/close/inherit");
}

/* SCSI_PASS_THROUGH (x86, 44 bytes) and a buffer after it. */
struct spt_buffered { uint16_t length; uint8_t scsi_status, path_id, target_id, lun, cdb_length, sense_info_length, data_in, pad[3];
                      uint32_t data_transfer_length, timeout_value, data_buffer_offset, sense_info_offset; uint8_t cdb[16];
                      uint8_t sense[32]; uint8_t data[2352 * 2]; };
_Static_assert(__builtin_offsetof(struct spt_buffered, sense) == 44, "SCSI_PASS_THROUGH size");
static struct spt_buffered spt;
static void spt_set(const uint8_t *cdb, uint8_t cdb_length, uint8_t data_in, uint32_t bytes) {
  memset(&spt, 0xee, sizeof(spt));
  spt.length = 44; spt.scsi_status = 0xee; spt.path_id = 7; spt.target_id = 7; spt.lun = 7;
  spt.cdb_length = cdb_length; spt.sense_info_length = 32; spt.data_in = data_in;
  spt.data_transfer_length = bytes; spt.timeout_value = 10;
  spt.data_buffer_offset = (uint32_t)__builtin_offsetof(struct spt_buffered, data);
  spt.sense_info_offset = (uint32_t)__builtin_offsetof(struct spt_buffered, sense);
  memset(spt.cdb, 0, sizeof(spt.cdb)); memcpy(spt.cdb, cdb, cdb_length);
}
static BOOL spt_call(HANDLE h, DWORD *done) { return DeviceIoControl(h, 0x4D004u, &spt, sizeof(spt), &spt, sizeof(spt), done, 0); }
static void scsi_pass_through(void) {
  process(5, 1);
  memset(&model, 0, sizeof(model));
  HANDLE e = open_name("\\\\.\\E:", GENERIC_RW), c0 = open_name("\\\\.\\cdrom0", GENERIC_RW), c1 = open_name("\\\\.\\CdRom1", GENERIC_RW);
  CHECK(e != K32_INVALID && c0 != K32_INVALID && c1 != K32_INVALID && fds[k32_native_std(e) - FD0] == FD_MEDIA);
  CHECK(diag_count("nt-cdrom-open") == 1);
  unsigned o = opens;
  expect_error(open_name("\\\\.\\CdRom2", GENERIC_RW) != K32_INVALID, 2);
  expect_error(open_name("\\\\.\\C:", GENERIC_RW) != K32_INVALID, 2);      /* not an optical drive */
  expect_error(open_name("\\\\.\\Z:", GENERIC_RW) != K32_INVALID, 2);
  CHECK(opens == o + 3 && live == 3);                                       /* each probe closed */
  /* IOCTL_SCSI_GET_ADDRESS: the IDE channel as the port, the unit as the target. */
  uint8_t address[12]; DWORD done;
  memset(address, 0xee, sizeof(address));
  CHECK(DeviceIoControl(e, 0x41018u, 0, 0, address, sizeof(address), &done, 0) && done == 8);
  CHECK(rd32(address) == 8 && address[4] == 0 && address[5] == 0 && address[6] == 1 && address[7] == 0 && address[8] == 0xee);
  CHECK(DeviceIoControl(c1, 0x41018u, 0, 0, address, 8, &done, 0) && address[4] == 1 && address[6] == 0);
  CHECK(DeviceIoControl(c0, 0x41018u, 0, 0, address, 8, &done, 0) && address[4] == 0 && address[6] == 1);
  expect_error(DeviceIoControl(e, 0x41018u, 0, 0, address, 7, &done, 0), 122);
  expect_error(DeviceIoControl(e, 0x41018u, 0, 0, 0, 8, &done, 0), 87);
  /* The published disc check (section 2 of the validation record) through
   * IOCTL_SCSI_PASS_THROUGH: INQUIRY, the PVD by READ(10) twice, the pregap
   * by READ CD (75 sectors, IOCTL_SCSI_PASS_THROUGH_DIRECT), READ CD F8h
   * across the mastered unreadable sectors. */
  const uint8_t inquiry[6] = { 0x12, 0, 0, 0, 36, 0 };
  spt_set(inquiry, 6, 1, 36);
  CHECK(spt_call(e, &done) && spt.scsi_status == 0 && spt.data_transfer_length == 36 && spt.sense_info_length == 0);
  CHECK(done == 44 + 32 + 36 && spt.data[0] == 5 && !memcmp(spt.data + 16, "SYNTHETIC CD", 12));
  CHECK(spt.path_id == 7 && spt.target_id == 7 && spt.lun == 7 && model.slot_packets[1] == 1 && model.last_direction == CIUKI_CD_SCSI_DATA_IN);
  /* SCSI_IOCTL_DATA_UNSPECIFIED (2): sent as data-in, the drive's phase decides. */
  spt_set(inquiry, 6, 2, 36);
  CHECK(spt_call(e, &done) && spt.scsi_status == 0 && spt.data_transfer_length == 36 && done == 44 + 32 + 36);
  CHECK(spt.data[0] == 5 && model.last_direction == CIUKI_CD_SCSI_DATA_IN && model.slot_packets[1] == 2);
  const uint8_t pvd[10] = { 0x28, 0, 0, 0, 0, 16, 0, 0, 1, 0 };
  for (int i = 0; i < 2; i++) {
    spt_set(pvd, 10, 1, 2048);
    CHECK(spt_call(c0, &done) && spt.scsi_status == 0 && spt.data_transfer_length == 2048 && !memcmp(spt.data + 1, "CD001", 5));
  }
  static uint8_t raw[2352];
  struct spt_buffered direct;
  for (int32_t lba = -75; lba < 0; lba++) {
    const uint8_t readcd[12] = { 0xbe, 0, (uint8_t)((uint32_t)lba >> 24), (uint8_t)((uint32_t)lba >> 16), (uint8_t)((uint32_t)lba >> 8), (uint8_t)lba,
                                 0, 0, 1, 0xf8, 0, 0 };
    spt_set(readcd, 12, 1, 2352);
    memcpy(&direct, &spt, 76); direct.data_buffer_offset = (uint32_t)(uintptr_t)raw;
    memset(raw, 0xee, sizeof(raw));
    CHECK(DeviceIoControl(e, 0x4D014u, &direct, 76, &direct, 76, &done, 0) && direct.scsi_status == 0);
    CHECK(direct.data_transfer_length == 2352 && done == 44 && raw[0] == 0 && raw[1] == 0xff && raw[15] == 1 && raw[16] == 0);
  }
  CHECK(model.pregap_reads == 75);
  const uint8_t weak[12] = { 0xbe, 0, 0, 0, (uint8_t)(2318 >> 8), (uint8_t)2318, 0, 0, 1, 0xf8, 0, 0 };
  spt_set(weak, 12, 1, 2352);
  CHECK(spt_call(e, &done) && spt.scsi_status == 2 && spt.data_transfer_length == 0 && spt.sense_info_length == 18);
  CHECK((spt.sense[2] & 15) == 3 && spt.sense[12] == 0x11 && spt.sense[13] == 5 && spt.sense[6] == (uint8_t)2318 && done == 44 + 18);
  CHECK(spt.sense[18] == 0xee && model.bad_answers == 1);
  spt_set(weak, 12, 1, 2352); spt.sense_info_length = 8;                    /* a shorter sense area */
  CHECK(spt_call(e, &done) && spt.scsi_status == 2 && spt.sense_info_length == 8 && spt.sense[8] == 0xee && done == 44 + 8);
  spt_set(weak, 12, 1, 2352); spt.sense_info_length = 0;
  CHECK(spt_call(e, &done) && spt.scsi_status == 2 && spt.sense_info_length == 0 && done == 44);
  /* A handle without read and write access: ERROR_ACCESS_DENIED; GET_ADDRESS is FILE_ANY_ACCESS. */
  HANDLE ro = open_name("\\\\.\\E:", GENERIC_R), none = open_name("\\\\.\\E:", 0);
  spt_set(inquiry, 6, 1, 36);
  expect_error(spt_call(ro, &done), 5);
  expect_error(spt_call(none, &done), 5);
  CHECK(DeviceIoControl(ro, 0x41018u, 0, 0, address, 8, &done, 0) && done == 8);
  HANDLE rw = open_name("\\\\.\\E:", 3);                                   /* FILE_READ_DATA | FILE_WRITE_DATA */
  CHECK(spt_call(rw, &done) && spt.data_transfer_length == 36);
  CHECK(CloseHandle(ro) && CloseHandle(none) && CloseHandle(rw));
  /* Record and buffer validation, before the kernel. */
  unsigned packets = model.packets;
  spt_set(inquiry, 6, 1, 36); spt.length = 40; expect_error(spt_call(e, &done), 87);
  spt_set(inquiry, 6, 1, 36); spt.length = 56; expect_error(spt_call(e, &done), 87);
  spt_set(inquiry, 6, 1, 36); spt.cdb_length = 0; expect_error(spt_call(e, &done), 87);
  spt_set(inquiry, 6, 1, 36); spt.cdb_length = 17; expect_error(spt_call(e, &done), 87);
  spt_set(inquiry, 6, 1, 36); spt.data_in = 3; expect_error(spt_call(e, &done), 87);
  spt_set(inquiry, 6, 1, 36); spt.data_transfer_length = 65537; expect_error(spt_call(e, &done), 87);
  spt_set(inquiry, 6, 1, 36); spt.data_buffer_offset = 40; expect_error(spt_call(e, &done), 87);
  spt_set(inquiry, 6, 1, 36); spt.data_buffer_offset = sizeof(spt) - 35; expect_error(spt_call(e, &done), 87);
  spt_set(inquiry, 6, 1, 36); spt.data_buffer_offset = 0xFFFFFFF0u; expect_error(spt_call(e, &done), 87);
  spt_set(inquiry, 6, 1, 36); spt.sense_info_offset = 20; expect_error(spt_call(e, &done), 87);
  spt_set(inquiry, 6, 1, 36); spt.sense_info_offset = sizeof(spt) - 31; expect_error(spt_call(e, &done), 87);
  spt_set(inquiry, 6, 1, 36);
  expect_error(DeviceIoControl(e, 0x4D004u, &spt, 43, &spt, sizeof(spt), &done, 0), 87);
  expect_error(DeviceIoControl(e, 0x4D004u, &spt, sizeof(spt), &spt, 43, &done, 0), 122);
  expect_error(DeviceIoControl(e, 0x4D004u, 0, sizeof(spt), &spt, sizeof(spt), &done, 0), 87);
  expect_error(DeviceIoControl(e, 0x4D004u, &spt, sizeof(spt), 0, sizeof(spt), &done, 0), 87);
  expect_error(DeviceIoControl(e, 0x4D004u, &spt, sizeof(spt), readonly_page, 44, &done, 0), 998);
  memcpy(&direct, &spt, 76); direct.data_buffer_offset = 0;
  expect_error(DeviceIoControl(e, 0x4D014u, &direct, 76, &direct, 76, &done, 0), 87);
  direct.data_buffer_offset = (uint32_t)(uintptr_t)noaccess_page;
  expect_error(DeviceIoControl(e, 0x4D014u, &direct, 76, &direct, 76, &done, 0), 998);
  direct.data_buffer_offset = (uint32_t)(uintptr_t)readonly_page;          /* data-in needs a writable buffer */
  expect_error(DeviceIoControl(e, 0x4D014u, &direct, 76, &direct, 76, &done, 0), 998);
  CHECK(model.packets == packets);
  /* No data: DataBufferOffset is not looked at. */
  const uint8_t tur[6] = { 0 };
  spt_set(tur, 6, 2, 0); spt.data_buffer_offset = 0;
  CHECK(spt_call(e, &done) && spt.scsi_status == 0 && done == 44 && model.packets == packets + 1);
  /* A non-administrator: the kernel refuses the tray lock and a WRITE(10)
   * data-out (EPERM), answered as a drive without the command answers. */
  const uint8_t lock[6] = { 0x1e, 0, 0, 0, 1, 0 }, write10[10] = { 0x2a, 0, 0, 0, 0, 50, 0, 0, 1, 0 };
  spt_set(lock, 6, 2, 0);
  CHECK(spt_call(e, &done) && spt.scsi_status == 2 && (spt.sense[2] & 15) == 5 && spt.sense[12] == 0x20 && spt.sense_info_length == 18);
  spt_set(write10, 10, 0, 2048);
  for (unsigned i = 0; i < 2048; i++) spt.data[i] = (uint8_t)(i * 3);
  CHECK(spt_call(e, &done) && spt.scsi_status == 2 && spt.sense[12] == 0x20 && model.last_direction == CIUKI_CD_SCSI_DATA_OUT);
  CHECK(model.refused == 2 && model.written == 0 && diag_count("spti-command-refused") == 1);
  /* An administrator: both reach the drive; the data-out bytes come from
   * the input buffer at DataBufferOffset; bytes returned: the structure. */
  model.admin = 1;
  spt_set(lock, 6, 2, 0);
  CHECK(spt_call(e, &done) && spt.scsi_status == 0 && done == 44);
  spt_set(write10, 10, 0, 2048);
  for (unsigned i = 0; i < 2048; i++) spt.data[i] = (uint8_t)(i * 3);
  CHECK(spt_call(e, &done) && spt.scsi_status == 0 && spt.data_transfer_length == 2048 && done == 44);
  CHECK(model.written == 2048 && model.out[0] == 0 && model.out[100] == (uint8_t)300 && model.last_direction == CIUKI_CD_SCSI_DATA_OUT);
  static uint8_t outbuf[2048];
  for (unsigned i = 0; i < 2048; i++) outbuf[i] = (uint8_t)(i ^ 0x5a);
  spt_set(write10, 10, 0, 2048); memcpy(&direct, &spt, 76); direct.data_buffer_offset = (uint32_t)(uintptr_t)outbuf;
  CHECK(DeviceIoControl(e, 0x4D014u, &direct, 76, &direct, 76, &done, 0) && direct.scsi_status == 0 && model.written == 4096);
  CHECK(!memcmp(model.out, outbuf, 2048));
  direct.data_buffer_offset = (uint32_t)(uintptr_t)readonly_page;          /* data-out reads it: fine */
  CHECK(DeviceIoControl(e, 0x4D014u, &direct, 76, &direct, 76, &done, 0) && model.written == 6144);
  /* Round 5 (review R2-4): TimeOutValue reaches the kernel record (the
   * kernel honours it for an administrator, media_cd.c); 0 keeps the
   * kernel's deadline; above 30 hours the kernel's EINVAL is
   * ERROR_INVALID_PARAMETER, as ReactOS's SPTI library refuses it. */
  CHECK(model.last_timeout == 10);
  spt_set(lock, 6, 2, 0); spt.timeout_value = 3600;
  CHECK(spt_call(e, &done) && spt.scsi_status == 0 && model.last_timeout == 3600);
  spt_set(lock, 6, 2, 0); spt.timeout_value = 0;
  CHECK(spt_call(e, &done) && spt.scsi_status == 0 && model.last_timeout == 0);
  spt_set(lock, 6, 2, 0); spt.timeout_value = CIUKI_CD_SCSI_TIMEOUT_MAX;
  CHECK(spt_call(e, &done) && model.last_timeout == CIUKI_CD_SCSI_TIMEOUT_MAX);
  packets = model.packets;
  spt_set(lock, 6, 2, 0); spt.timeout_value = CIUKI_CD_SCSI_TIMEOUT_MAX + 1;
  expect_error(spt_call(e, &done), 87);
  CHECK(model.packets == packets);
  /* Round 5 (review R2-6): DATA_OUT with DataTransferLength 0 is a command
   * without data (Windows XP SPTI: no data-transfer flag), sent as DATA_IN
   * with no buffer. */
  spt_set(lock, 6, 0, 0); spt.data_buffer_offset = 0;
  CHECK(spt_call(e, &done) && spt.scsi_status == 0 && model.last_direction == CIUKI_CD_SCSI_DATA_IN && !model.last_bytes);
  model.admin = 0;
  /* A transport failure: ERROR_IO_DEVICE, logged once. */
  model.transport_error = 1;
  spt_set(inquiry, 6, 1, 36);
  expect_error(spt_call(e, &done), 1117);
  expect_error(spt_call(e, &done), 1117);
  model.transport_error = 0;
  CHECK(diag_count("spti-transport-error") == 1);
  /* R18: malformed TOC returns the class error; cooked reads now reach the drive. */
  expect_error(DeviceIoControl(e, 0x24000u, 0, 0, address, 8, &done, 0), 122);   /* IOCTL_CDROM_READ_TOC */
  expect_error(DeviceIoControl(e, 0xEF002407u, request, 0x514, answer, 0xC18, &done, 0), 1);
  /* R22 routes numeric CD records to the kernel's independent budget. */
  CHECK(strstr(protect_log,"nt-cdrom-ioctl:code-ef002407:in-514:out-c18:result-1:h-"));
  CHECK(diag_count("nt-cdrom-ioctl-unsupported") == 0);
  DWORD n;
  CHECK(ReadFile(e, raw, 2048, &n, 0) && n == 2048);
  CHECK(diag_count("nt-device-read-unsupported") == 1);
  CHECK(CloseHandle(e) && CloseHandle(c0) && CloseHandle(c1) && live == 0);
  puts("PASS fx-safedisc round 4 NT SCSI pass-through: \\\\.\\X: and \\\\.\\CdRomN name the optical drives, GET_ADDRESS port/target, the disc check (INQUIRY, PVD READ(10) twice, 75 pregap READ CD direct, READ CD F8h on mastered unreadable sectors as CHECK CONDITION 03/11/05 with SenseInfoLength), read+write access required, record/offset/sense/length validation before the kernel, non-administrator lock and WRITE answered ILLEGAL REQUEST, an administrator's lock and WRITE(10) data-out (buffered and direct) sent, TimeOutValue passed to the kernel (round 5; above 30 hours ERROR_INVALID_PARAMETER), DATA_OUT of 0 bytes sent without data, transport failure ERROR_IO_DEVICE, other IOCTLs and ReadFile named once");
}
/* fx-safedisc round 6: every \\.\Secdrv request is recorded with its code,
 * command, sizes, error and the answer value this layer wrote; never the
 * request's other words, the verification words or the caller's output.
 * Every \\.\ open is recorded with its access, error and name. */
static void secdrv_records(void) {
  process(5, 1);
  protect_log[0] = 0;
  HANDLE h = open_name("\\\\.\\Secdrv", GENERIC_RW);
  CHECK(h != K32_INVALID && protected("CreateFile:access-c0000000:error-00000000:name-Secdrv"));
  DWORD done;
  CHECK(secdrv_call(h, 0x3E, 0, 0, 0xC18, &done));
  CHECK(protected("secdrv-ioctl:code-ef002407:cmd-3e:in-514:out-c18:error-0:written-1:answer-5278d11b"));
  CHECK(secdrv_call(h, 0x3C, 0, 0, 0x610, &done));
  CHECK(protected("secdrv-ioctl:code-ef002407:cmd-3c:in-514:out-610:error-0:written-1:answer-400"));
  CHECK(secdrv_call(h, 0x3D, 0, 0, 0x610, &done));
  CHECK(protected("secdrv-ioctl:code-ef002407:cmd-3d:in-514:out-610:error-0:written-1:answer-2c8"));
  CHECK(secdrv_call(h, 0x41, 0x101, 0, 0xC18, &done));
  CHECK(protected("secdrv-ioctl:code-ef002407:cmd-41:in-514:out-c18:error-0:written-0:answer-ffffffff"));
  expect_error(secdrv_call(h, 0x43, 0x98A64100u, 4, 0xC18, &done), 31);
  CHECK(protected("secdrv-ioctl:code-ef002407:cmd-43:in-514:out-c18:error-1f:written-0:answer-ffffffff"));
  expect_error(DeviceIoControl(h, SECDRV, request, 0x513, answer, 0xC18, &done, 0), 31);
  CHECK(protected("secdrv-ioctl:code-ef002407:cmd-ffffffff:in-513:out-c18:error-1f:written-0:answer-ffffffff"));
  expect_error(DeviceIoControl(h, SECDRV, noaccess_page, 0x514, answer, 0xC18, &done, 0), 998);
  CHECK(protected("secdrv-ioctl:code-ef002407:cmd-ffffffff:in-514:out-c18:error-3e6:written-0:answer-ffffffff"));
  expect_error(DeviceIoControl(h, 0xCA002813u, request, 0x514, answer, 0x100, &done, 0), 31);
  CHECK(protected("secdrv-ioctl:code-ca002813:cmd-ffffffff:in-514:out-100:error-1f:written-0:answer-ffffffff"));
  expect_error(DeviceIoControl(h, 0x222000u, request, 0x514, answer, 0xC18, &done, 0), 1);
  CHECK(protected("secdrv-ioctl:code-222000:cmd-ffffffff:in-514:out-c18:error-1:written-0:answer-ffffffff"));
  /* Nothing of the request beyond its command, nothing of the answer
   * beyond the value written (the verification words of this tick). */
  uint32_t w[4];
  expected_words(tick, w);
  char word[16];
  for (unsigned i = 0; i < 4; i++) { snprintf(word, sizeof(word), "%x", w[i]); CHECK(!strstr(protect_log, word)); }
  CHECK(!strstr(protect_log, "5a5a5a5a") && !strstr(protect_log, "a5a5a5a5"));
  CHECK(CloseHandle(h));
  /* A SoftICE probe takes the Windows 98 path; its answer is recorded. */
  unsigned before = file_opens;
  CHECK(open_name("\\\\.\\SICE", GENERIC_RW) == K32_INVALID && GetLastError() == 2 && file_opens == before + 1);
  CHECK(protected("CreateFile:access-c0000000:error-00000002:name-SICE") && GetLastError() == 2);
  /* An ordinary file name is not a device name: no record. */
  size_t length = strlen(protect_log);
  CHECK(open_name("C:\\file.dat", GENERIC_RW) == K32_INVALID && strlen(protect_log) == length);
  puts("PASS fx-safedisc round 6 protection records: every \\\\.\\Secdrv request (code, command, sizes, error, the answer written; "
       "never the request words, the verification words or the caller's output) and every \\\\.\\ open (access, error, name)");
}
/* fx-safedisc round 10: the answer to the request of the trial log (command
 * 0x3E, 0x514 bytes in, 0xC18 out) against the literal values of the public
 * sources, not recomputed: RibShark/SafeDiscShim secdrv_ioctl.cpp
 * (version 4.3.86, BuildVerificationData's sequence from
 * 0xF367AC7F: words 1-3 0x4F190D3A, 0xA82E94FD, 0x3CBB7C84, word 0 the tick
 * XOR them, ExtraDataSize 4, ExtraData[0] the answer). Request layout:
 * VersionMajor/Minor/Patch 0x0/0x4/0x8, Command 0xC, VerificationData
 * 0x10-0x40F, ExtraDataSize 0x410, ExtraData 0x414; answer layout: version
 * 0x0/0x4/0x8, VerificationData 0xC-0x40B, ExtraDataSize 0x40C, ExtraData
 * 0x410. DeviceIoControl succeeds without touching the last error, as
 * kernel32 does on an NT success status (ReactOS deviceio.c). */
static void secdrv_oracle(void) {
  process(5, 1);
  HANDLE h = open_name("\\\\.\\Secdrv", GENERIC_RW);
  CHECK(h != K32_INVALID);
  static const struct { uint32_t command, answer; } oracle[] = { {0x3E, 0x5278D11Bu}, {0x3C, 0x400}, {0x3D, 0x2C8} };
  const uint32_t ticks[] = { 0x0012D687u, 0x00000000u, 0xFFFFFFFFu };
  const uint32_t client_versions[][3] = { {2, 51, 21}, {4, 3, 86}, {1, 3, 0} };
  for (unsigned t = 0; t < sizeof(ticks) / sizeof(ticks[0]); t++)
    for (unsigned v = 0; v < sizeof(client_versions) / sizeof(client_versions[0]); v++)
    for (unsigned i = 0; i < sizeof(oracle) / sizeof(oracle[0]); i++) {
      tick = ticks[t];
      make_request(oracle[i].command, 0, 0);
      for (unsigned j = 0; j < 3; j++) wr32(request + j * 4, client_versions[v][j]);
      wr32(request + 0x410, 0);   /* these commands have no extra input */
      CHECK(rd32(request + 0xC) == oracle[i].command);
      memset(answer, 0xa5, sizeof(answer));
      DWORD done = 0xdead;
      SetLastError(0x4D2);
      CHECK(DeviceIoControl(h, SECDRV, request, 0x514, answer, 0xC18, &done, 0));
      CHECK(GetLastError() == 0x4D2 && done == 0xC18);
      CHECK(rd32(answer) == 4 && rd32(answer + 4) == 3 && rd32(answer + 8) == 86);
      CHECK(rd32(answer + 0x10) == 0x4F190D3Au && rd32(answer + 0x14) == 0xA82E94FDu && rd32(answer + 0x18) == 0x3CBB7C84u);
      CHECK(rd32(answer + 0xC) == (ticks[t] ^ 0xDB8CE543u));   /* 0x4F190D3A ^ 0xA82E94FD ^ 0x3CBB7C84 */
      CHECK(rd32(answer + 0x40C) == 4 && rd32(answer + 0x410) == oracle[i].answer);
      for (unsigned byte = 0x1C; byte < sizeof(answer); byte++)
        if (byte < 0x40C || byte >= 0x414) CHECK(answer[byte] == 0xa5);
    }
  tick = 0x0012D687u;
  CHECK(CloseHandle(h));
  puts("PASS fx-safedisc round 10 Secdrv oracle: commands 0x3E/0x3C/0x3D with the logged sizes (0x514 in, 0xC18 out) answer "
       "4.3.86, words 1-3 0x4F190D3A/0xA82E94FD/0x3CBB7C84, word 0 tick^0xDB8CE543, ExtraDataSize 4, ExtraData "
       "0x5278D11B/0x400/0x2C8, TRUE with 0xC18 bytes and the last error untouched, client versions independent, untouched bytes intact");
}
/* Boot 169 contains sizes/commands/ticks, not x0/x1 or the verification
 * buffer. Replay its observed order with synthetic inputs covering every
 * accepted 3F selector; do not pretend these are the missing private bytes. */
static void secdrv_boot169(void) {
  process(5, 1);
  HANDLE h = open_name("\\\\.\\Secdrv", GENERIC_RW);
  CHECK(h != K32_INVALID);
  DWORD done;
  tick=22821;CHECK(secdrv_call(h,0x3e,0,0,0xc18,&done));expect_answer(0xc18,done,1,0x5278d11b);
  for(unsigned n=0;n<5;n++){
    tick=22904+n;CHECK(secdrv_call(h,0x3c,0,0,0xc18,&done));expect_answer(0xc18,done,1,0x400);
    tick++;CHECK(secdrv_call(h,0x3d,0,0,0xc18,&done));expect_answer(0xc18,done,1,0x2c8);
  }
  for(unsigned x0=0;x0<=0x60;x0++)for(unsigned n=0;n<59;n++){
    tick=23673+n;CHECK(secdrv_call(h,0x3f,x0,0xffffffff,0xc18,&done));expect_answer(0xc18,done,1,0);
  }
  CHECK(secdrv_call(h,0x3f,0x60,0x12345678,0xc18,&done));
  CHECK(strstr(protect_log,";secdrv-input:xs-8:x0-60:x1-12345678:h-")); /* red on 7d7e0b94f */
  /* The whole snapshot hash distinguishes changed input without disclosure. */
  uint32_t hash=2166136261u;
  for(unsigned n=0;n<sizeof(request);n++)hash=(hash^request[n])*16777619u;
  char suffix[64];snprintf(suffix,sizeof(suffix),";secdrv-input:xs-8:x0-60:x1-12345678:h-%x;",hash);
  CHECK(strstr(protect_log,suffix));
  expect_error(secdrv_call(h,0x3f,0x61,0,0xc18,&done),31);
  CHECK(CloseHandle(h));
  puts("PASS R17 boot169 Secdrv: observed 3E/3C/3D/59x3F order, all valid synthetic selectors and 4.3.86 answers, scalar inputs and snapshot hash recorded");
}
int main(void) {
  regression_without_shims();
  CHECK(!trace_begins);
  secdrv_sequence();
  CHECK(trace_begins);
  secdrv_oracle();
  secdrv_records();
  secdrv_boot169();
  scsi_pass_through();
  puts("PASS fx-safedisc round 4 kernel32 ntdevice host model");
  return 0;
}
