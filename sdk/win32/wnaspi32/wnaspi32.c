/* WNASPI32.DLL: ASPI for Win32 over the CiukiOS /dev/media MEDIA_CD_SCSI
 * pass-through (fx-safedisc). Windows 98 ships 32-bit ASPI support for
 * Windows-based ASPI clients (Resource Kit chapter 10, "SCSI devices"); its
 * WNASPI32.DLL exports exactly GetASPI32SupportInfo (1), SendASPI32Command
 * (2) and GetASPI32DLLVersion (4), cdecl. This is an original
 * implementation of the documented interface (Adaptec "ASPI for Win32
 * Technical Reference", 1997; Windows 95 DDK "ASPI for Win32"; Wine 5.0 as
 * a cross-check) whose observable behaviour follows Windows 98 SE's
 * WNASPI32.DLL and APIX.VXD as recorded in docs/validation/fx-safedisc.md;
 * no Microsoft or Adaptec code or data is used.
 *
 * Addressing, as Windows 98's IDE port driver presents ATAPI devices: one
 * host adapter per IDE channel that has an optical drive, numbered in
 * channel order; target = unit on the channel (0 master, 1 slave); LUN 0.
 * The adapter count is taken once per process (Windows 98 reads it at
 * load); there is no rescan.
 *
 * Commands: SC_HA_INQUIRY, SC_GET_DEV_TYPE, SC_EXEC_SCSI_CMD, SC_ABORT_SRB,
 * SC_RESET_DEV and SC_GET_DISK_INFO, as Windows 98's APIX; any other
 * command answers SS_INVALID_CMD, and an adapter number beyond the count
 * SS_INVALID_HA before the command is looked at. Each execute request is
 * one kernel packet, never retried; the drive's CHECK CONDITION comes back
 * with its own sense (a disc's mastered unreadable sectors answer MEDIUM
 * ERROR as on Windows 98). Only the read-only commands the kernel admits
 * reach the drive; any other is answered as a drive without that command
 * answers (ILLEGAL REQUEST, 20/00) and named once in the log.
 *
 * Completion: execute and reset requests run synchronously, fill the SRB,
 * then signal SRB_EVENT_NOTIFY's event or call SRB_POSTING's routine, and
 * return SS_PENDING as Windows 98's WNASPI32 does for them; the caller's
 * wait on the event or poll of SRB_Status then sees the final status.
 * Windows 98 calls a posting routine from a DLL worker thread after the
 * call returned; here it runs on the caller's thread before the call
 * returns (docs/validation/fx-safedisc.md, "Known differences").
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#include <ciuki/abi.h>
#include "aspi.h"

#define ASPI_SLOTS 16u      /* STORAGE_DISKS: optical slot = ATA channel * 2 + unit */
#define ASPI_MAX_HA 8u      /* Windows 98 APIX: at most 8 host adapters */
#define ASPI_UNITS 2u       /* master and slave: targets 0 and 1 */
#define ASPI_TARGETS 8u     /* HA_Unique[3]; the reference assumes 8 below 8 or 16 */
#define ASPI_MAX_TRANSFER CIUKI_CD_SCSI_MAX_BYTES
#define ASPI_DLL_VERSION 1u
/* The ASPI for Win32 entry points and posting routines are cdecl. */
#define ASPI_CDECL __attribute__((cdecl))

#ifdef W32_HOST_MODEL
int aspi_host_open(void);
int aspi_host_ctl(int fd, uint32_t op, void *record, uint32_t bytes);
BOOL aspi_host_set_event(HANDLE event);
void aspi_host_diag(const char *reason);
static int media_open(void) { return aspi_host_open(); }
static int media_ctl(int fd, uint32_t op, void *record, uint32_t bytes) { return aspi_host_ctl(fd, op, record, bytes); }
static BOOL set_event(HANDLE event) { return aspi_host_set_event(event); }
static void diag(const char *reason) { aspi_host_diag(reason); }
#else
extern BOOL W32API SetEvent(HANDLE);
void w32_diag(const char *, const char *, const char *);
static int native(uint32_t n, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d) {
  int r;
  __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d) : "memory", "cc");
  return r;
}
static int media_open(void) { return native(CIUKI_SYS_OPEN, (uintptr_t)"/dev/media", O_RDONLY | O_CLOEXEC, 0, 0); }
static int media_ctl(int fd, uint32_t op, void *record, uint32_t bytes) {
  return native(CIUKI_SYS_DEVCTL, (uint32_t)fd, op, (uintptr_t)record, bytes);
}
static BOOL set_event(HANDLE event) { return SetEvent(event); }
static void diag(const char *reason) { w32_diag("warning", "wnaspi32.dll", reason); }
#endif

/* Process-wide state, built once on first use under a spin lock (the calls
 * it guards are short devctls): the /dev/media descriptor, the optical
 * slots holding a drive and the channel of each host adapter. */
static volatile int32_t lock_word;
static int media_fd = -1, scanned;
static uint32_t drive_slots; /* bit per optical slot holding a drive */
static uint8_t ha_channel[ASPI_MAX_HA];
static unsigned ha_count;
static uint32_t logged; /* one bit per reason below, each logged once */

static void lock(void) { while (__atomic_exchange_n(&lock_word, 1, __ATOMIC_ACQUIRE)) {} }
static void unlock(void) { __atomic_store_n(&lock_word, 0, __ATOMIC_RELEASE); }
static void note_once(unsigned bit, const char *reason) {
  if (!(__atomic_fetch_or(&logged, 1u << bit, __ATOMIC_RELAXED) & (1u << bit))) diag(reason);
}
static void zero(void *p, uint32_t n) { uint8_t *b = p; while (n--) *b++ = 0; }
static void copy(void *d, const void *s, uint32_t n) {
  uint8_t *o = d; const uint8_t *i = s;
  while (n--) *o++ = *i++;
}
static void text16(uint8_t out[16], const char *s) {
  unsigned i = 0;
  for (; i < 16 && s[i]; i++) out[i] = (uint8_t)s[i];
  for (; i < 16; i++) out[i] = ' ';
}

static void ensure_scan(void) {
  lock();
  if (!scanned) {
    scanned = 1;
    media_fd = media_open();
    if (media_fd < 0) note_once(0, "aspi-media-unavailable");
    else
      for (uint32_t slot = 0; slot < ASPI_SLOTS; slot++) {
        struct ciuki_media_cd_state s = {.version = CIUKI_MEDIA_CD_VERSION, .size = sizeof(s), .slot = slot};
        if (!media_ctl(media_fd, MEDIA_CD_STATE, &s, sizeof(s)) && s.present) drive_slots |= 1u << slot;
      }
    for (unsigned channel = 0; channel < ASPI_SLOTS / ASPI_UNITS && ha_count < ASPI_MAX_HA; channel++)
      if ((drive_slots >> (channel * ASPI_UNITS)) & ((1u << ASPI_UNITS) - 1)) ha_channel[ha_count++] = (uint8_t)channel;
  }
  unlock();
}
/* The optical slot of (adapter, target, LUN), or -1: no such device. */
static int slot_of(uint8_t ha, uint8_t target, uint8_t lun) {
  if (ha >= ha_count || target >= ASPI_UNITS || lun) return -1;
  uint32_t slot = ha_channel[ha] * ASPI_UNITS + target;
  return (drive_slots >> slot) & 1u ? (int)slot : -1;
}

/* Windows 98: (SS_COMP << 8) | adapter count, or SS_FAILED_INIT << 8 when
 * no adapter exists (the Adaptec reference's SS_NO_ADAPTERS is not what
 * Windows 98 SE returns). */
DWORD ASPI_CDECL GetASPI32SupportInfo(void) {
  ensure_scan();
  return ha_count ? (SS_COMP << 8) | ha_count : SS_FAILED_INIT << 8;
}
DWORD ASPI_CDECL GetASPI32DLLVersion(void) { return ASPI_DLL_VERSION; }

/* Execute and reset SRBs share the header, flags and the routine or event
 * at offset 18h. */
static void complete(struct aspi_header *h, uint32_t post_proc) {
  if ((h->flags & SRB_EVENT_NOTIFY) && post_proc) {
    if (!set_event((HANDLE)(uintptr_t)post_proc)) note_once(2, "aspi-event-invalid");
  } else if ((h->flags & SRB_POSTING) && post_proc) {
    void (ASPI_CDECL *post)(void *) = (void (ASPI_CDECL *)(void *))(uintptr_t)post_proc;
    post(h);
  }
}
static void synth_sense(struct aspi_exec *x, uint8_t key, uint8_t asc, uint8_t ascq) {
  uint8_t sense[18] = {0x70, 0, key, 0, 0, 0, 0, 10, 0, 0, 0, 0, asc, ascq};
  uint32_t n = x->sense_len < sizeof(x->sense) ? x->sense_len : sizeof(x->sense);
  if (n > sizeof(sense)) n = sizeof(sense);
  copy(x->sense, sense, n);
  x->targ_stat = ASPI_STATUS_CHKCOND;
}
static uint8_t exec(struct aspi_exec *x) {
  x->ha_stat = HASTAT_OK; x->targ_stat = ASPI_STATUS_GOOD;
  if (x->h.ha >= ha_count) return SS_INVALID_HA;
  int slot = slot_of(x->h.ha, x->target, x->lun);
  if (slot < 0) return SS_NO_DEVICE;
  if (!x->cdb_len || x->cdb_len > sizeof(x->cdb) || (x->h.flags & SRB_DIR_IN && x->h.flags & SRB_DIR_OUT) ||
      ((x->h.flags & SRB_EVENT_NOTIFY) && (x->h.flags & SRB_POSTING)) || (x->buf_len && !x->buf_pointer))
    return SS_INVALID_SRB;
  if (x->buf_len > ASPI_MAX_TRANSFER) return SS_BUFFER_TO_BIG;
  uint32_t requested = x->buf_len;
  if (x->h.flags & SRB_DIR_OUT && x->buf_len) {
    /* No data-out command reaches an optical drive (the kernel list is
     * read-only): answer as a drive without the command does. */
    note_once(3, "aspi-data-out-refused");
    synth_sense(x, 5, 0x20, 0);
    return SS_ERR;
  }
  struct ciuki_media_cd_scsi r = {.version = CIUKI_MEDIA_CD_VERSION, .size = sizeof(r), .slot = (uint32_t)slot,
                                  .cdb_length = x->cdb_len, .buffer = x->buf_pointer, .buffer_bytes = x->buf_len};
  copy(r.cdb, x->cdb, x->cdb_len);
  int e = media_ctl(media_fd, MEDIA_CD_SCSI, &r, sizeof(r));
  if (e == -EPERM) {
    note_once(4, "aspi-command-refused");
    synth_sense(x, 5, 0x20, 0);
    return SS_ERR;
  }
  if (e == -ENODEV) return SS_NO_DEVICE;
  if (e == -ENOMEM) return SS_INSUFFICIENT_RESOURCES;
  if (e == -EINVAL || e == -EFAULT) return SS_INVALID_SRB;
  if (e) { note_once(5, "aspi-transport-error"); x->ha_stat = HASTAT_SEL_TO; return SS_ERR; }
  if (r.status == CIUKI_CD_SCSI_CHECK_CONDITION) {
    uint32_t n = x->sense_len < sizeof(x->sense) ? x->sense_len : sizeof(x->sense);
    if (n > r.sense_bytes) n = r.sense_bytes;
    copy(x->sense, r.sense, n);
    x->targ_stat = ASPI_STATUS_CHKCOND;
    return SS_ERR;
  }
  /* A short transfer completes good with HASTAT_OK (as Wine; Windows 98's
   * APIX may report HASTAT_DO_DU with SS_COMP, a value no caller that runs
   * on Windows 98 with a drive returning fewer bytes can depend on); the
   * residual count, when enabled, carries the bytes not transferred. */
  if (x->h.flags & SRB_ENABLE_RESIDUAL_COUNT) x->buf_len = requested - r.done;
  return SS_COMP;
}

DWORD ASPI_CDECL SendASPI32Command(void *request) {
  struct aspi_header *h = request;
  if (!h) return SS_INVALID_SRB;
  ensure_scan();
  if (!ha_count) return SS_FAILED_INIT; /* Windows 98: the SRB is not touched */
  switch (h->cmd) {
  case SC_EXEC_SCSI_CMD: {
    struct aspi_exec *x = request;
    x->h.status = SS_PENDING;
    x->h.status = exec(x);
    complete(&x->h, x->post_proc);
    return SS_PENDING;
  }
  case SC_RESET_DEV: {
    /* The drive is not reset: a reset is the kernel's error handling only. */
    struct aspi_reset *r = request;
    r->h.status = SS_PENDING;
    r->ha_stat = HASTAT_OK; r->targ_stat = ASPI_STATUS_GOOD;
    if (r->h.ha >= ha_count) r->h.status = SS_INVALID_HA;
    else if (slot_of(r->h.ha, r->target, r->lun) < 0) r->h.status = SS_NO_DEVICE;
    else { note_once(6, "aspi-reset-not-sent"); r->h.status = SS_COMP; }
    complete(&r->h, r->post_proc);
    return SS_PENDING;
  }
  default:
    break;
  }
  /* Synchronous requests: the adapter is checked before the command. */
  if (h->ha >= ha_count) return h->status = SS_INVALID_HA;
  switch (h->cmd) {
  case SC_HA_INQUIRY: {
    struct aspi_ha_inquiry *q = request;
    q->count = (uint8_t)ha_count; q->scsi_id = 7;
    text16(q->manager, "ASPI for WIN32");
    text16(q->identifier, "ESDI_506");
    /* HA_Unique: no buffer alignment (bytes 0-1), residual byte counting
     * supported (byte 2 bit 1, as the DDK and Windows 98), 8 targets
     * (byte 3), 64 KiB transfers (bytes 4-7). */
    zero(q->unique, sizeof(q->unique));
    q->unique[2] = 0x02;
    q->unique[3] = ASPI_TARGETS;
    q->unique[4] = (uint8_t)ASPI_MAX_TRANSFER; q->unique[5] = (uint8_t)(ASPI_MAX_TRANSFER >> 8);
    q->unique[6] = (uint8_t)(ASPI_MAX_TRANSFER >> 16); q->unique[7] = (uint8_t)(ASPI_MAX_TRANSFER >> 24);
    /* Extended inquiry (Windows 98 APIX): AA55h in the header's reserved
     * word with a length of at least 2 is answered with 55AAh and the
     * extended flags (residual counting, not wide). */
    if ((q->h.hdr_rsvd & 0xffffu) == 0xaa55u && (q->h.hdr_rsvd >> 16) >= 2) {
      q->h.hdr_rsvd = (q->h.hdr_rsvd & 0xffff0000u) | 0x55aau;
      q->rsvd1 = 0x0002;
    }
    return q->h.status = SS_COMP;
  }
  case SC_GET_DEV_TYPE: {
    struct aspi_dev_type *d = request;
    if (slot_of(d->h.ha, d->target, d->lun) < 0) return d->h.status = SS_NO_DEVICE;
    d->type = ASPI_DTYPE_CDROM;
    return d->h.status = SS_COMP;
  }
  case SC_ABORT_SRB: /* every request completed before its call returned */
    return h->status = SS_COMP;
  case SC_GET_DISK_INFO: {
    struct aspi_disk_info *d = request;
    if (slot_of(d->h.ha, d->target, d->lun) < 0) return d->h.status = SS_NO_DEVICE;
    d->drive_flags = 0; d->int13_info = 0; d->heads = 0; d->sectors = 0; /* DISK_NOT_INT13 */
    return d->h.status = SS_COMP;
  }
  default: /* SC_SET_HA_PARMS, SC_RESCAN_SCSI_BUS, SC_GETSET_TIMEOUTS, ... */
    return h->status = SS_INVALID_CMD;
  }
}
