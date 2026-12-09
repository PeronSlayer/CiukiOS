/* fx-safedisc host test: the production WNASPI32 code (i686, -m32; the
 * source is included so that each topology starts from a fresh process
 * state) over a scripted /dev/media model of ATAPI drives (MEDIA_CD_STATE
 * and MEDIA_CD_SCSI). The disc is synthetic: a Mode 1 data track whose
 * sectors hold a pattern of their LBA, a primary volume descriptor at LBA 16
 * with a marker in its application-use area, a first-track pregap the drive
 * reads as zero Mode 1 sectors for LBA -100..-1, and a band of sectors
 * mastered unreadable (CHECK CONDITION MEDIUM ERROR 03/11/05). No game byte
 * is used.
 *
 * The disc-check client issues the request sequence published for SafeDisc
 * 2.x on Windows 98 (docs/validation/fx-safedisc.md section 2): adapter
 * count, INQUIRY (12 00 00 00 38 00) of adapter 0 targets 0-7 with
 * event-notify SRBs (flags 48h) that return SS_PENDING, READ(10) of the
 * volume descriptor, READ CD MSF of the pregap and READ CD of whole sectors
 * over the unreadable band. It checks what a Windows 98 ASPI caller
 * observes; it contains no protection logic.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../../sdk/win32/wnaspi32/wnaspi32.c"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

/* ---- the drive model ---------------------------------------------------- */
#define DISC_SECTORS 12000u
#define BAD_FIRST 2317u
#define BAD_COUNT 743u
static struct {
    uint32_t drives;   /* bit per optical slot holding a drive */
    int opens, closes, no_medium, fail_open, audio_playing, transport_error;
    int admin;                  /* round 4: the caller is an administrator (the kernel's full set) */
    unsigned written, last_direction; uint8_t out[4096];
    unsigned packets, refused, state_calls, bad_answers, pregap_reads, slot_packets[16];
    struct aspi_exec *mutate;   /* round 2 (F9): an SRB the "other thread" rewrites during the call */
    uint32_t last_buffer_bytes;
} model;
static char diag_log[512];
static unsigned events_set;
static HANDLE event_expected;

/* A fresh process: the DLL's state as at load, the model's counters zero,
 * then the loader's DLL_PROCESS_ATTACH (round 2: the adapter scan). */
static void fresh_process_with(uint32_t drives, int fail_open) {
    media_fd = -1; drive_slots = 0; ha_count = 0; logged = 0;
    memset(ha_channel, 0, sizeof(ha_channel));
    memset(&model, 0, sizeof(model)); model.drives = drives; model.fail_open = fail_open;
    diag_log[0] = 0; events_set = 0;
    CHECK(WnaspiMain(0, 1, 0) == 1);
}
static void fresh_process(uint32_t drives) { fresh_process_with(drives, 0); }

static uint8_t lba_byte(uint32_t lba, unsigned i) { return (uint8_t)(lba * 0x9du + (lba >> 8) * 0x3bu + i * 13u + (i >> 8)); }
static void user_data(int32_t lba, uint8_t *out) {
    if (lba < 0) { memset(out, 0, 2048); return; }                  /* pregap: zero Mode 1 sectors */
    for (unsigned i = 0; i < 2048; i++) out[i] = lba_byte((uint32_t)lba, i);
    if (lba == 16) {                                                 /* ISO 9660 PVD, ECMA-119 8.4 */
        memset(out, 0, 2048); out[0] = 1; memcpy(out + 1, "CD001", 5); out[6] = 1;
        memcpy(out + 883, "SYNTHETIC-APPLICATION-USE-MARKER", 32);   /* bytes 884-1395: application use */
    }
}
static void bcd_msf(int32_t lba, uint8_t *o) {
    uint32_t f = (uint32_t)(lba + 150); uint8_t m = (uint8_t)(f / 4500), s = (uint8_t)(f / 75 % 60), fr = (uint8_t)(f % 75);
    o[0] = (uint8_t)(m / 10 << 4 | m % 10); o[1] = (uint8_t)(s / 10 << 4 | s % 10); o[2] = (uint8_t)(fr / 10 << 4 | fr % 10);
}
static void raw_sector(int32_t lba, uint8_t *o) {
    memset(o, 0xff, 12); o[0] = o[11] = 0; bcd_msf(lba, o + 12); o[15] = 1;
    user_data(lba, o + 16); memset(o + 2064, 0, 288);               /* EDC/ECC not modelled */
}
static int check_condition(struct ciuki_media_cd_scsi *r, uint8_t key, uint8_t asc, uint8_t ascq, uint32_t info) {
    memset(r->sense, 0, sizeof(r->sense));
    r->sense[0] = info != UINT32_MAX ? 0xf0 : 0x70; r->sense[2] = key; r->sense[7] = 10; r->sense[12] = asc; r->sense[13] = ascq;
    if (info != UINT32_MAX) { r->sense[3] = (uint8_t)(info >> 24); r->sense[4] = (uint8_t)(info >> 16); r->sense[5] = (uint8_t)(info >> 8); r->sense[6] = (uint8_t)info; }
    r->sense_bytes = 18; r->status = CIUKI_CD_SCSI_CHECK_CONDITION; r->done = 0;
    return 0;
}
static int bad(int32_t lba, uint32_t count) { return lba < (int32_t)(BAD_FIRST + BAD_COUNT) && lba + (int32_t)count > (int32_t)BAD_FIRST; }
static int scsi(struct ciuki_media_cd_scsi *r) {
    CHECK(r->version == 1 && r->size == sizeof(*r) && r->cdb_length >= 1 && r->cdb_length <= 16 && !r->reserved &&
          r->direction <= CIUKI_CD_SCSI_DATA_OUT);
    CHECK(!r->timeout_seconds);   /* round 5: an ASPI SRB carries no time-out; the kernel's deadline */
    model.last_direction = r->direction;
    if (r->slot >= 16 || !((model.drives >> r->slot) & 1)) return -ENODEV;
    const uint8_t *c = r->cdb; uint8_t *buffer = (uint8_t *)(uintptr_t)r->buffer;
    model.last_buffer_bytes = r->buffer_bytes;
    if (model.mutate) { model.mutate->buf_len = 0x12345678u; model.mutate->sense_len = 0xff; model.mutate->cdb_len = 0xff; }
    r->overrun = 0;
    /* The kernel's read-only list (atapi_passthrough_allowed) and no
     * data-out for a non-administrator; round 4: an administrator's
     * WRITE(10) reaches the drive with its data-out. */
    if (!model.admin && r->direction == CIUKI_CD_SCSI_DATA_OUT) { model.refused++; return -EPERM; }
    if (model.admin && c[0] == 0x2a) {
        CHECK(r->direction == CIUKI_CD_SCSI_DATA_OUT && r->buffer_bytes <= sizeof(model.out));
        memcpy(model.out, buffer, r->buffer_bytes); model.written += r->buffer_bytes;
        model.packets++; r->status = CIUKI_CD_SCSI_GOOD; r->sense_bytes = 0; r->done = r->buffer_bytes; return 0;
    }
    switch (c[0]) {
    case 0x00: case 0x03: case 0x12: case 0x25: case 0x28: case 0x43: case 0x5a: case 0xb9: case 0xbe: case 0xbb: break;
    default: model.refused++; return -EPERM;
    }
    /* The kernel's refusal before any packet (E2BIG: a transfer above
     * CIUKI_CD_SCSI_MAX_BYTES) and a transport failure. Round 3: a command
     * reaches the drive while it plays CD audio (no EBUSY); this drive ends
     * the play for a command that moves the head (MMC-3 5.11). */
    if (c[0] == 0x28 && ((uint32_t)c[7] << 8 | c[8]) * 2048u > CIUKI_CD_SCSI_MAX_BYTES) return -E2BIG;
    if (model.audio_playing && c[0] != 0x00 && c[0] != 0x03 && c[0] != 0x12 && c[0] != 0x25 && c[0] != 0x42) model.audio_playing = 0;
    model.packets++; model.slot_packets[r->slot]++;
    if (model.transport_error) return -EIO;
    r->status = CIUKI_CD_SCSI_GOOD; r->sense_bytes = 0; r->done = 0; r->generation = 1;
    if (model.no_medium && c[0] != 0x12) return check_condition(r, 2, 0x3a, 0, UINT32_MAX);
    switch (c[0]) {
    case 0x00: return 0;
    case 0x12: {
        uint8_t inq[36] = {5, 0x80, 0, 0x32, 31};
        memcpy(inq + 8, "CIUKIOS ", 8); memcpy(inq + 16, "SYNTHETIC CD    ", 16); memcpy(inq + 32, "1.00", 4);
        /* The drive sends min(allocation, 36); what does not fit the
         * buffer is the kernel's drained overrun (round 2, F2). */
        uint32_t sent = c[4] < 36 ? c[4] : 36, n = sent < r->buffer_bytes ? sent : r->buffer_bytes;
        memcpy(buffer, inq, n); r->done = n; r->overrun = sent - n; return 0;
    }
    case 0x25: {
        uint8_t cap[8] = {0, 0, (DISC_SECTORS - 1) >> 8, (DISC_SECTORS - 1) & 255, 0, 0, 8, 0};
        CHECK(r->buffer_bytes >= 8); memcpy(buffer, cap, 8); r->done = 8; return 0;
    }
    case 0x28: {
        int32_t lba = (int32_t)((uint32_t)c[2] << 24 | (uint32_t)c[3] << 16 | (uint32_t)c[4] << 8 | c[5]);
        uint32_t count = (uint32_t)c[7] << 8 | c[8];
        if (lba < 0 || (uint32_t)lba + count > DISC_SECTORS) return check_condition(r, 5, 0x21, 0, UINT32_MAX);
        if (bad(lba, count)) { model.bad_answers++; return check_condition(r, 3, 0x11, 5, lba > (int32_t)BAD_FIRST ? (uint32_t)lba : BAD_FIRST); }
        CHECK(r->buffer_bytes >= count * 2048);
        for (uint32_t i = 0; i < count; i++) user_data(lba + (int32_t)i, buffer + i * 2048);
        r->done = count * 2048; return 0;
    }
    case 0xb9: case 0xbe: {
        int32_t lba; uint32_t count;
        if (c[0] == 0xbe) { lba = (int32_t)((uint32_t)c[2] << 24 | (uint32_t)c[3] << 16 | (uint32_t)c[4] << 8 | c[5]); count = (uint32_t)c[6] << 16 | (uint32_t)c[7] << 8 | c[8]; }
        else {   /* binary MSF, end exclusive (MMC-3 READ CD MSF) */
            int32_t start = (c[3] * 60 + c[4]) * 75 + c[5] - 150, end = (c[6] * 60 + c[7]) * 75 + c[8] - 150;
            lba = start; count = end > start ? (uint32_t)(end - start) : 0;
        }
        unsigned per = c[9] == 0xf8 ? 2352 : c[9] == 0x10 ? 2048 : 0;
        CHECK(per && ((c[1] >> 2) & 7) <= 2);
        if (lba < -100 || lba + (int32_t)count > (int32_t)DISC_SECTORS) return check_condition(r, 5, 0x21, 0, UINT32_MAX);
        if (lba < 0) model.pregap_reads++;
        if (bad(lba, count)) { model.bad_answers++; return check_condition(r, 3, 0x11, 5, lba > (int32_t)BAD_FIRST ? (uint32_t)lba : BAD_FIRST); }
        CHECK(r->buffer_bytes >= count * per);
        for (uint32_t i = 0; i < count; i++) {
            if (per == 2352) raw_sector(lba + (int32_t)i, buffer + i * per); else user_data(lba + (int32_t)i, buffer + i * per);
        }
        r->done = count * per; return 0;
    }
    default: return 0;
    }
}
int aspi_host_open(void) { model.opens++; return model.fail_open ? -ENOENT : 70; }
int aspi_host_close(int fd) { CHECK(fd == 70); model.closes++; return 0; }
int aspi_host_ctl(int fd, uint32_t op, void *record, uint32_t bytes) {
    CHECK(fd == 70);
    if (op == MEDIA_CD_STATE) {
        struct ciuki_media_cd_state *s = record; CHECK(bytes == sizeof(*s) && s->version == 1 && s->size == bytes);
        model.state_calls++;
        uint32_t slot = s->slot; memset(s, 0, sizeof(*s)); s->version = 1; s->size = bytes; s->slot = slot;
        s->present = slot < 16 && ((model.drives >> slot) & 1); s->letter = s->present ? 3 : 26; s->drive = 26;
        return 0;
    }
    CHECK(op == MEDIA_CD_SCSI && bytes == sizeof(struct ciuki_media_cd_scsi));
    return scsi(record);
}
BOOL aspi_host_set_event(HANDLE event) { if (event != event_expected) return 0; events_set++; return 1; }
void aspi_host_diag(const char *reason) {
    size_t n = strlen(diag_log); snprintf(diag_log + n, sizeof(diag_log) - n, "%s;", reason);
}

/* ---- the client ----------------------------------------------------------- */
static unsigned posted;
static void *posted_srb;
static void ASPI_CDECL post_routine(void *srb) { posted++; posted_srb = srb; CHECK(((struct aspi_header *)srb)->status != SS_PENDING); }

/* One event-notify execute request, as the published traces make it: a new
 * SRB and buffer per call, SS_PENDING returned, the event then waited on. */
static struct aspi_exec *exec_event(uint8_t ha, uint8_t target, const uint8_t *cdb, unsigned cdb_len, uint32_t bytes, void **data) {
    struct aspi_exec *x = calloc(1, sizeof(*x)); CHECK(x);
    *data = bytes ? calloc(1, bytes) : 0;
    x->h.cmd = SC_EXEC_SCSI_CMD; x->h.ha = ha; x->h.flags = SRB_DIR_IN | SRB_EVENT_NOTIFY; x->target = target;
    x->buf_len = bytes; x->buf_pointer = (uint32_t)(uintptr_t)*data; x->sense_len = ASPI_SENSE_LEN; x->cdb_len = (uint8_t)cdb_len;
    event_expected = (HANDLE)(uintptr_t)0x1234; x->post_proc = (uint32_t)(uintptr_t)event_expected;
    memcpy(x->cdb, cdb, cdb_len);
    unsigned before = events_set;
    CHECK(SendASPI32Command(x) == SS_PENDING);
    CHECK(events_set == before + 1);          /* the wait on the event returns */
    CHECK(x->h.status != SS_PENDING);
    return x;
}
static void release(struct aspi_exec *x, void *data) { free(data); free(x); }
static DWORD dev_type(uint8_t ha, uint8_t target, uint8_t lun, uint8_t *type) {
    struct aspi_dev_type d = {.h = {.cmd = SC_GET_DEV_TYPE, .ha = ha}, .target = target, .lun = lun, .type = 0xaa};
    DWORD r = SendASPI32Command(&d); CHECK(r == d.h.status); *type = d.type; return r;
}

/* Windows 98 addressing: one adapter per IDE channel with an optical drive,
 * in channel order; target = unit (0 master, 1 slave); LUN 0. */
static void test_topologies(void) {
    uint8_t type;
    /* Secondary master (slot 2), the usual place: adapter 0, target 0. */
    fresh_process(1u << 2);
    CHECK(GetASPI32SupportInfo() == ((SS_COMP << 8) | 1u));
    CHECK(model.opens == 1 && model.state_calls == 16);           /* every optical slot probed, once per process */
    CHECK(GetASPI32SupportInfo() == ((SS_COMP << 8) | 1u) && model.state_calls == 16);
    for (uint8_t t = 0; t < 8; t++) {
        DWORD r = dev_type(0, t, 0, &type);
        if (t == 0) CHECK(r == SS_COMP && type == ASPI_DTYPE_CDROM);
        else CHECK(r == SS_NO_DEVICE && type == 0xaa);
    }
    CHECK(dev_type(0, 0, 1, &type) == SS_NO_DEVICE && dev_type(1, 0, 0, &type) == SS_INVALID_HA);
    /* Primary slave and secondary master: two adapters. */
    fresh_process(1u << 1 | 1u << 2);
    CHECK(GetASPI32SupportInfo() == ((SS_COMP << 8) | 2u));
    CHECK(dev_type(0, 1, 0, &type) == SS_COMP && dev_type(0, 0, 0, &type) == SS_NO_DEVICE);
    CHECK(dev_type(1, 0, 0, &type) == SS_COMP && dev_type(1, 1, 0, &type) == SS_NO_DEVICE);
    struct aspi_ha_inquiry q = {.h = {.cmd = SC_HA_INQUIRY, .ha = 1}};
    CHECK(SendASPI32Command(&q) == SS_COMP && q.count == 2);
    {   /* each address reaches its own drive */
        uint8_t tur[6] = {0}; struct aspi_exec x = {.h = {.cmd = SC_EXEC_SCSI_CMD, .ha = 1}, .target = 0, .cdb_len = 6};
        memcpy(x.cdb, tur, 6);
        CHECK(SendASPI32Command(&x) == SS_PENDING && x.h.status == SS_COMP && model.slot_packets[2] == 1 && !model.slot_packets[1]);
        x.h.ha = 0; x.target = 1;
        CHECK(SendASPI32Command(&x) == SS_PENDING && x.h.status == SS_COMP && model.slot_packets[1] == 1);
    }
    /* Both drives on the primary channel: one adapter, targets 0 and 1. */
    fresh_process(1u << 0 | 1u << 1);
    CHECK(GetASPI32SupportInfo() == ((SS_COMP << 8) | 1u));
    CHECK(dev_type(0, 0, 0, &type) == SS_COMP && dev_type(0, 1, 0, &type) == SS_COMP && dev_type(0, 2, 0, &type) == SS_NO_DEVICE);
    /* A drive on a further channel (slot 15: channel 7, slave). */
    fresh_process(1u << 15);
    CHECK(GetASPI32SupportInfo() == ((SS_COMP << 8) | 1u) && dev_type(0, 1, 0, &type) == SS_COMP);
    /* No drive: Windows 98 SE answers SS_FAILED_INIT and leaves SRBs untouched. */
    fresh_process(0);
    CHECK(GetASPI32SupportInfo() == (SS_FAILED_INIT << 8));
    struct aspi_ha_inquiry none; memset(&none, 0xee, sizeof(none)); none.h.cmd = SC_HA_INQUIRY; none.h.ha = 0;
    struct aspi_ha_inquiry same = none;
    CHECK(SendASPI32Command(&none) == SS_FAILED_INIT && !memcmp(&none, &same, sizeof(none)));
    struct aspi_exec x = {.h = {.cmd = SC_EXEC_SCSI_CMD, .flags = SRB_POSTING}, .cdb_len = 6, .post_proc = (uint32_t)(uintptr_t)post_routine};
    posted = 0; CHECK(SendASPI32Command(&x) == SS_FAILED_INIT && x.h.status == 0 && !posted);
    CHECK(!diag_log[0]);
    /* /dev/media unavailable: the same, named once. */
    fresh_process_with(1u << 2, 1);
    CHECK(GetASPI32SupportInfo() == (SS_FAILED_INIT << 8) && !model.state_calls);
    CHECK(GetASPI32SupportInfo() == (SS_FAILED_INIT << 8) && model.opens == 1 && !strcmp(diag_log, "aspi-media-unavailable;"));
    puts("PASS fx-safedisc wnaspi32 topologies: one adapter per IDE channel with an optical drive, target = unit, LUN 0; count taken once per process; no drive or no /dev/media: SS_FAILED_INIT, SRBs untouched");
}

static void test_adapter(void) {
    fresh_process(1u << 2);
    CHECK(GetASPI32DLLVersion() == 1);
    struct aspi_ha_inquiry q; memset(&q, 0xee, sizeof(q)); q.h.cmd = SC_HA_INQUIRY; q.h.ha = 0; q.h.hdr_rsvd = 0;
    CHECK(SendASPI32Command(&q) == SS_COMP && q.h.status == SS_COMP && q.count == 1 && q.scsi_id == 7);
    CHECK(!memcmp(q.manager, "ASPI for WIN32  ", 16) && !memcmp(q.identifier, "ESDI_506        ", 16));
    CHECK(!q.unique[0] && !q.unique[1] && q.unique[2] == 0x02 && q.unique[3] == 8);
    CHECK(q.unique[4] == 0 && q.unique[5] == 0 && q.unique[6] == 1 && q.unique[7] == 0);   /* 64 KiB */
    for (unsigned i = 8; i < 16; i++) CHECK(!q.unique[i]);
    CHECK(q.rsvd1 == 0xeeee && q.h.hdr_rsvd == 0);                                          /* not extended */
    /* Extended inquiry: AA55h, length >= 2. */
    q.h.hdr_rsvd = 0x0002aa55u;
    CHECK(SendASPI32Command(&q) == SS_COMP && q.h.hdr_rsvd == 0x000255aau && q.rsvd1 == 0x0002);
    q.h.hdr_rsvd = 0x0001aa55u; q.rsvd1 = 0xeeee;
    CHECK(SendASPI32Command(&q) == SS_COMP && q.h.hdr_rsvd == 0x0001aa55u && q.rsvd1 == 0xeeee);
    /* The adapter is checked before the command, as APIX does. */
    q.h.ha = 1; CHECK(SendASPI32Command(&q) == SS_INVALID_HA && q.h.status == SS_INVALID_HA);
    struct aspi_header unknown = {.cmd = 0x55, .ha = 1}; CHECK(SendASPI32Command(&unknown) == SS_INVALID_HA);
    unknown.ha = 0; CHECK(SendASPI32Command(&unknown) == SS_INVALID_CMD && unknown.status == SS_INVALID_CMD);
    /* Commands Windows 98's APIX does not take. */
    for (uint8_t cmd = SC_SET_HA_PARMS; cmd <= SC_GETSET_TIMEOUTS; cmd++) {
        if (cmd == SC_GET_DISK_INFO) continue;
        uint8_t srb[64] = {cmd}; CHECK(SendASPI32Command(srb) == SS_INVALID_CMD && srb[1] == SS_INVALID_CMD);
    }
    CHECK(SendASPI32Command(0) == SS_INVALID_SRB);
    struct aspi_disk_info di = {.h = {.cmd = SC_GET_DISK_INFO}, .target = 0, .int13_info = 0x55};
    CHECK(SendASPI32Command(&di) == SS_COMP && di.drive_flags == 0 && di.int13_info == 0);
    di.target = 1; CHECK(SendASPI32Command(&di) == SS_NO_DEVICE);
    struct aspi_abort a = {.h = {.cmd = SC_ABORT_SRB}, .to_abort = 0x1000};
    CHECK(SendASPI32Command(&a) == SS_COMP && a.h.status == SS_COMP);
    CHECK(model.opens == 1 && !model.packets);
    puts("PASS fx-safedisc wnaspi32 adapter: GetASPI32DLLVersion 1, SC_HA_INQUIRY (ASPI for WIN32, ESDI_506, residual bit 1, 8 targets, 64 KiB; extended AA55h), adapter checked first, SS_INVALID_CMD for 05h/07h/08h, disk info, abort");
}

static void test_disc_check_sequence(void) {
    fresh_process(1u << 2);
    CHECK(GetASPI32SupportInfo() == 0x101u);
    /* 1. INQUIRY (12 00 00 00 38 00) of adapter 0, targets 0-7. */
    const uint8_t inquiry[6] = {0x12, 0, 0, 0, 0x38, 0};
    unsigned found = 0;
    for (uint8_t t = 0; t < 8; t++) {
        void *data; struct aspi_exec *x = exec_event(0, t, inquiry, 6, 0x38, &data);
        if (t == 0) {
            CHECK(x->h.status == SS_COMP && x->targ_stat == 0 && ((uint8_t *)data)[0] == 5);
            CHECK(x->ha_stat == HASTAT_OK && x->buf_len == 0x38);   /* 36 bytes of 38h: a short transfer completes good */
            found++;
        } else CHECK(x->h.status == SS_NO_DEVICE);
        release(x, data);
    }
    CHECK(found == 1);
    /* 2. READ(10) of the primary volume descriptor, twice. */
    const uint8_t pvd[10] = {0x28, 0, 0, 0, 0, 16, 0, 0, 1, 0};
    for (unsigned i = 0; i < 2; i++) {
        void *data; struct aspi_exec *x = exec_event(0, 0, pvd, 10, 2048, &data);
        CHECK(x->h.status == SS_COMP && x->ha_stat == 0 && !memcmp((uint8_t *)data + 1, "CD001", 5));
        CHECK(!memcmp((uint8_t *)data + 883, "SYNTHETIC-APPLICATION-USE-MARKER", 32));
        release(x, data);
    }
    /* 3. READ CD MSF of the first track's pregap, user data only: the drive's
     * own answer (zero Mode 1 sectors here) comes back unchanged. */
    for (int32_t lba = -75; lba < 0; lba++) {
        uint8_t cdb[12] = {0xb9};     /* MSF fields are binary in the CDB */
        uint32_t f = (uint32_t)(lba + 150), e = f + 1;
        cdb[3] = (uint8_t)(f / 4500); cdb[4] = (uint8_t)(f / 75 % 60); cdb[5] = (uint8_t)(f % 75);
        cdb[6] = (uint8_t)(e / 4500); cdb[7] = (uint8_t)(e / 75 % 60); cdb[8] = (uint8_t)(e % 75); cdb[9] = 0x10;
        void *data; struct aspi_exec *x = exec_event(0, 0, cdb, 12, 2048, &data);
        CHECK(x->h.status == SS_COMP);
        for (unsigned i = 0; i < 2048; i++) CHECK(((uint8_t *)data)[i] == 0);
        release(x, data);
    }
    CHECK(model.pregap_reads == 75);
    /* 4. READ CD of whole sectors (F8h) across the mastered band: good
     * sectors read with sync and header, the mastered ones fail with the
     * drive's MEDIUM ERROR 03/11/05 and the failing LBA in the sense. */
    unsigned good = 0, failed = 0;
    for (uint32_t lba = BAD_FIRST - 3; lba < BAD_FIRST + 5; lba++) {
        uint8_t cdb[12] = {0xbe, 0, (uint8_t)(lba >> 24), (uint8_t)(lba >> 16), (uint8_t)(lba >> 8), (uint8_t)lba, 0, 0, 1, 0xf8};
        void *data; struct aspi_exec *x = exec_event(0, 0, cdb, 12, 2352, &data);
        const uint8_t *s = data;
        if (lba < BAD_FIRST) {
            uint8_t msf[3]; bcd_msf((int32_t)lba, msf);
            CHECK(x->h.status == SS_COMP && s[0] == 0 && s[1] == 0xff && s[11] == 0 && !memcmp(s + 12, msf, 3) && s[15] == 1);
            CHECK(s[16] == lba_byte(lba, 0) && s[16 + 2047] == lba_byte(lba, 2047));
            good++;
        } else {
            CHECK(x->h.status == SS_ERR && x->targ_stat == ASPI_STATUS_CHKCOND && x->ha_stat == HASTAT_OK);
            CHECK((x->sense[2] & 15) == 3 && x->sense[12] == 0x11 && x->sense[13] == 5 && (x->sense[0] & 0x80));
            CHECK(((uint32_t)x->sense[3] << 24 | (uint32_t)x->sense[4] << 16 | (uint32_t)x->sense[5] << 8 | x->sense[6]) == lba);
            failed++;
        }
        release(x, data);
    }
    CHECK(good == 3 && failed == 5 && model.bad_answers == 5);
    /* The last sector of the band fails; the next reads. */
    for (uint32_t lba = BAD_FIRST + BAD_COUNT - 1; lba <= BAD_FIRST + BAD_COUNT; lba++) {
        uint8_t cdb[10] = {0x28, 0, (uint8_t)(lba >> 24), (uint8_t)(lba >> 16), (uint8_t)(lba >> 8), (uint8_t)lba, 0, 0, 1, 0};
        void *data; struct aspi_exec *x = exec_event(0, 0, cdb, 10, 2048, &data);
        CHECK(lba < BAD_FIRST + BAD_COUNT ? x->h.status == SS_ERR : x->h.status == SS_COMP);
        release(x, data);
    }
    CHECK(!diag_log[0] && model.packets == 1 + 2 + 75 + 8 + 2);   /* absent targets send nothing */
    puts("PASS fx-safedisc wnaspi32 disc-check sequence: event-notify SRBs (flags 48h) return SS_PENDING with the event set, INQUIRY of HA 0 targets 0-7, READ(10) of the PVD twice, 75 READ CD MSF pregap reads, READ CD F8h over the mastered band: good sectors raw, mastered ones MEDIUM ERROR 03/11/05 with their LBA");
}

static void test_completion_and_errors(void) {
    fresh_process(1u << 2);
    /* Polling: no event, no posting; the status is final on return. */
    uint8_t tur[6] = {0}; struct aspi_exec x = {.h = {.cmd = SC_EXEC_SCSI_CMD, .flags = 0}, .target = 0, .cdb_len = 6, .sense_len = 14};
    memcpy(x.cdb, tur, 6);
    CHECK(SendASPI32Command(&x) == SS_PENDING && x.h.status == SS_COMP);
    /* Posting routine, called once with the finished SRB. */
    posted = 0;
    x.h.flags = SRB_POSTING; x.post_proc = (uint32_t)(uintptr_t)post_routine; x.h.status = 0xff;
    CHECK(SendASPI32Command(&x) == SS_PENDING && posted == 1 && posted_srb == &x && x.h.status == SS_COMP);
    /* Residual count on a short transfer. */
    static uint8_t data[64];
    uint8_t inq[6] = {0x12, 0, 0, 0, 64, 0};
    struct aspi_exec r = {.h = {.cmd = SC_EXEC_SCSI_CMD, .flags = SRB_DIR_IN | SRB_ENABLE_RESIDUAL_COUNT}, .target = 0,
                          .cdb_len = 6, .sense_len = 14, .buf_len = 64, .buf_pointer = (uint32_t)(uintptr_t)data};
    memcpy(r.cdb, inq, 6);
    CHECK(SendASPI32Command(&r) == SS_PENDING && r.h.status == SS_COMP && r.buf_len == 64 - 36 && r.ha_stat == 0);
    /* A command outside the kernel's read-only list: ILLEGAL REQUEST 20/00,
     * named once. Round 4: data-out goes to the kernel, which refuses it
     * for a non-administrator (the same answer) and sends it for an
     * administrator. */
    unsigned packets = model.packets;
    uint8_t write10[10] = {0x2a, 0, 0, 0, 0, 1, 0, 0, 1, 0};
    struct aspi_exec w = {.h = {.cmd = SC_EXEC_SCSI_CMD, .flags = SRB_DIR_IN}, .target = 0, .cdb_len = 10, .sense_len = 14,
                          .buf_len = 64, .buf_pointer = (uint32_t)(uintptr_t)data};
    memcpy(w.cdb, write10, 10);
    CHECK(SendASPI32Command(&w) == SS_PENDING && w.h.status == SS_ERR && w.targ_stat == 2 && (w.sense[2] & 15) == 5 && w.sense[12] == 0x20);
    CHECK(model.refused == 1 && model.packets == packets);
    CHECK(SendASPI32Command(&w) == SS_PENDING && model.refused == 2);
    w.h.flags = SRB_DIR_OUT;
    CHECK(SendASPI32Command(&w) == SS_PENDING && w.h.status == SS_ERR && w.sense[12] == 0x20 && model.refused == 3);
    CHECK(model.last_direction == CIUKI_CD_SCSI_DATA_OUT && model.packets == packets);
    CHECK(!strcmp(diag_log, "aspi-command-refused;"));   /* once */
    {
        static uint8_t block[2048];
        for (unsigned i = 0; i < sizeof(block); i++) block[i] = (uint8_t)(i * 5 + 1);
        model.admin = 1;
        struct aspi_exec a = {.h = {.cmd = SC_EXEC_SCSI_CMD, .flags = SRB_DIR_OUT | SRB_ENABLE_RESIDUAL_COUNT}, .target = 0,
                              .cdb_len = 10, .sense_len = 14, .buf_len = sizeof(block), .buf_pointer = (uint32_t)(uintptr_t)block};
        memcpy(a.cdb, write10, 10);
        CHECK(SendASPI32Command(&a) == SS_PENDING && a.h.status == SS_COMP && a.targ_stat == 0 && a.ha_stat == 0 && a.buf_len == 0);
        CHECK(model.written == sizeof(block) && !memcmp(model.out, block, sizeof(block)) && model.packets == packets + 1);
        CHECK(model.last_direction == CIUKI_CD_SCSI_DATA_OUT && model.refused == 3);
        a.h.flags = SRB_DIR_IN;   /* a read keeps the data-in direction */
        memcpy(a.cdb, inq, 6); a.cdb_len = 6; a.buf_len = 36; a.buf_pointer = (uint32_t)(uintptr_t)data;
        CHECK(SendASPI32Command(&a) == SS_PENDING && a.h.status == SS_COMP && model.last_direction == CIUKI_CD_SCSI_DATA_IN);
        model.admin = 0;
        puts("PASS fx-safedisc round 4 wnaspi32 data-out: SRB_DIR_OUT reaches the kernel as DATA_OUT; refused for a non-administrator as ILLEGAL REQUEST 20/00, an administrator's WRITE(10) sent with its bytes");
    }
    /* Malformed SRBs. */
    struct aspi_exec m = x; m.h.flags = SRB_POSTING | SRB_EVENT_NOTIFY; m.post_proc = 0;
    CHECK(SendASPI32Command(&m) == SS_PENDING && m.h.status == SS_INVALID_SRB);
    m = x; m.h.flags = 0; m.cdb_len = 0; CHECK(SendASPI32Command(&m) == SS_PENDING && m.h.status == SS_INVALID_SRB);
    m = x; m.cdb_len = 17; CHECK(SendASPI32Command(&m) == SS_PENDING && m.h.status == SS_INVALID_SRB);
    m = x; m.h.flags = SRB_DIR_IN | SRB_DIR_OUT; CHECK(SendASPI32Command(&m) == SS_PENDING && m.h.status == SS_INVALID_SRB);
    m = x; m.h.flags = SRB_DIR_IN; m.buf_len = 16; m.buf_pointer = 0; CHECK(SendASPI32Command(&m) == SS_PENDING && m.h.status == SS_INVALID_SRB);
    m = x; m.buf_len = 65537; m.buf_pointer = (uint32_t)(uintptr_t)data; CHECK(SendASPI32Command(&m) == SS_PENDING && m.h.status == SS_BUFFER_TO_BIG);
    m = x; m.target = 1; CHECK(SendASPI32Command(&m) == SS_PENDING && m.h.status == SS_NO_DEVICE);
    m = x; m.target = 2; CHECK(SendASPI32Command(&m) == SS_PENDING && m.h.status == SS_NO_DEVICE);
    m = x; m.lun = 1; CHECK(SendASPI32Command(&m) == SS_PENDING && m.h.status == SS_NO_DEVICE);
    posted = 0; m = x; m.h.ha = 1; CHECK(SendASPI32Command(&m) == SS_PENDING && m.h.status == SS_INVALID_HA && posted == 1);
    /* No medium: the drive's NOT READY 3A/00 comes back as sense. */
    model.no_medium = 1;
    m = x; m.h.flags = 0; CHECK(SendASPI32Command(&m) == SS_PENDING && m.h.status == SS_ERR && (m.sense[2] & 15) == 2 && m.sense[12] == 0x3a);
    /* A short sense length is honoured. */
    m = x; m.h.flags = 0; m.sense_len = 4; memset(m.sense, 0xcc, sizeof(m.sense));
    CHECK(SendASPI32Command(&m) == SS_PENDING && m.h.status == SS_ERR && m.sense[2] == 2 && m.sense[4] == 0xcc);
    model.no_medium = 0;
    /* Reset is asynchronous like execute: no reset is sent, the caller's
     * event or routine completes it. */
    packets = model.packets; posted = 0;
    struct aspi_reset rs = {.h = {.cmd = SC_RESET_DEV, .flags = SRB_POSTING}, .target = 0, .post_proc = (uint32_t)(uintptr_t)post_routine};
    CHECK(SendASPI32Command(&rs) == SS_PENDING && rs.h.status == SS_COMP && posted == 1 && posted_srb == &rs);
    CHECK(model.packets == packets && strstr(diag_log, "aspi-reset-not-sent;"));
    event_expected = (HANDLE)(uintptr_t)0x77; unsigned events = events_set;
    rs.h.flags = SRB_EVENT_NOTIFY; rs.post_proc = 0x77; rs.target = 1;
    CHECK(SendASPI32Command(&rs) == SS_PENDING && rs.h.status == SS_NO_DEVICE && events_set == events + 1);
    rs.h.ha = 3; CHECK(SendASPI32Command(&rs) == SS_PENDING && rs.h.status == SS_INVALID_HA && events_set == events + 2);
    /* An event handle SetEvent refuses is named once. */
    void *buffer; struct aspi_exec *e = exec_event(0, 0, tur, 6, 0, &buffer);
    e->post_proc = 0x99; CHECK(SendASPI32Command(e) == SS_PENDING && e->h.status == SS_COMP);
    CHECK(strstr(diag_log, "aspi-event-invalid;")); release(e, buffer);
    CHECK(model.opens == 1);   /* one descriptor for the process */
    puts("PASS fx-safedisc wnaspi32 completion and errors: polling, posting routine, residual count, refused and data-out commands as ILLEGAL REQUEST 20/00 named once, malformed SRBs, no-medium sense, sense length, asynchronous reset not sent, invalid event named");
}

/* fx-safedisc round 2: the review's DLL findings and the kernel's new answers. */
static void test_round2(void) {
    /* F8/F9: the scan runs at DLL_PROCESS_ATTACH (no first-use lock), and
     * DLL_PROCESS_DETACH closes /dev/media: load/unload cycles leak none. */
    fresh_process(1u << 2);
    CHECK(model.opens == 1 && model.state_calls == 16 && GetASPI32SupportInfo() == 0x101u && model.state_calls == 16);
    CHECK(WnaspiMain(0, 0, 0) == 1 && model.closes == 1 && GetASPI32SupportInfo() == (SS_FAILED_INIT << 8));
    for (unsigned i = 0; i < 3; i++) { CHECK(WnaspiMain(0, 1, 0) == 1 && GetASPI32SupportInfo() == 0x101u); CHECK(WnaspiMain(0, 0, 0) == 1); }
    CHECK(model.opens == 4 && model.closes == 4);
    CHECK(WnaspiMain(0, 2, 0) == 1 && WnaspiMain(0, 3, 0) == 1 && model.opens == 4);   /* thread attach/detach: nothing */
    fresh_process_with(1u << 2, 1);
    CHECK(WnaspiMain(0, 0, 0) == 1 && !model.closes);                                 /* nothing opened, nothing closed */
    /* F2: data beyond SRB_BufLen (INQUIRY of 36 bytes into 16): SS_COMP with
     * HASTAT_DO_DU for a caller with a direction flag, SS_ERR without one,
     * residual 0; named once. */
    fresh_process(1u << 2);
    static uint8_t data[64];
    uint8_t inq[6] = {0x12, 0, 0, 0, 36, 0};
    struct aspi_exec x = {.h = {.cmd = SC_EXEC_SCSI_CMD, .flags = SRB_DIR_IN | SRB_ENABLE_RESIDUAL_COUNT}, .target = 0,
                          .cdb_len = 6, .sense_len = 14, .buf_len = 16, .buf_pointer = (uint32_t)(uintptr_t)data};
    memcpy(x.cdb, inq, 6); memset(data, 0xcc, sizeof(data));
    CHECK(SendASPI32Command(&x) == SS_PENDING && x.h.status == SS_COMP && x.ha_stat == HASTAT_DO_DU && x.targ_stat == 0);
    CHECK(x.buf_len == 0 && data[0] == 5 && data[16] == 0xcc && !strcmp(diag_log, "aspi-data-overrun;"));
    x.h.flags = 0; x.buf_len = 16;
    CHECK(SendASPI32Command(&x) == SS_PENDING && x.h.status == SS_ERR && x.ha_stat == HASTAT_DO_DU && x.buf_len == 16);
    CHECK(!strcmp(diag_log, "aspi-data-overrun;"));
    /* A short transfer stays SS_COMP with HASTAT_OK (K2). */
    x.h.flags = SRB_DIR_IN | SRB_ENABLE_RESIDUAL_COUNT; x.buf_len = 64;
    CHECK(SendASPI32Command(&x) == SS_PENDING && x.h.status == SS_COMP && x.ha_stat == HASTAT_OK && x.buf_len == 28);
    /* Round 3: one limit. The host adapter inquiry's Maximum Transfer
     * Length (HA_Unique bytes 4-7) is the kernel's CIUKI_CD_SCSI_MAX_BYTES;
     * a buffer or a packet transfer of exactly that much runs, one byte or
     * one block more answers SS_BUFFER_TO_BIG (E2BIG from the kernel for the
     * packet's own transfer). */
    struct aspi_ha_inquiry hq; memset(&hq, 0, sizeof(hq)); hq.h.cmd = SC_HA_INQUIRY;
    CHECK(SendASPI32Command(&hq) == SS_COMP);
    uint32_t declared = (uint32_t)hq.unique[4] | (uint32_t)hq.unique[5] << 8 | (uint32_t)hq.unique[6] << 16 | (uint32_t)hq.unique[7] << 24;
    CHECK(declared == CIUKI_CD_SCSI_MAX_BYTES && declared == 65536u);
    static uint8_t whole[65536 + 2048];
    uint8_t read32[10] = {0x28, 0, 0, 0, 0, 40, 0, 0, (uint8_t)(declared / 2048), 0};
    struct aspi_exec b = x; memcpy(b.cdb, read32, 10); b.cdb_len = 10; b.buf_len = declared; b.buf_pointer = (uint32_t)(uintptr_t)whole;
    unsigned before = model.packets;
    CHECK(SendASPI32Command(&b) == SS_PENDING && b.h.status == SS_COMP && b.ha_stat == HASTAT_OK && model.packets == before + 1);
    CHECK(whole[0] == lba_byte(40, 0) && whole[declared - 1] == lba_byte(40 + declared / 2048 - 1, 2047));
    b.buf_len = declared + 1; b.h.flags = SRB_DIR_IN;
    CHECK(SendASPI32Command(&b) == SS_PENDING && b.h.status == SS_BUFFER_TO_BIG && model.packets == before + 1);
    uint8_t read33[10] = {0x28, 0, 0, 0, 0, 0, 0, 0, (uint8_t)(declared / 2048 + 1), 0};
    b = x; memcpy(b.cdb, read33, 10); b.cdb_len = 10; b.buf_len = 64;
    CHECK(SendASPI32Command(&b) == SS_PENDING && b.h.status == SS_BUFFER_TO_BIG && strstr(diag_log, "aspi-transfer-too-big;"));
    CHECK(model.packets == before + 1);
    /* Round 3 (lead decision, Windows 98): while the drive plays CD audio a
     * command is sent; the drive ends the play for a READ, as on Windows 98.
     * Nothing answers SS_ASPI_IS_BUSY. INQUIRY keeps the play. */
    model.audio_playing = 1;
    uint8_t read1[10] = {0x28, 0, 0, 0, 0, 20, 0, 0, 1, 0};
    static uint8_t sector[2048];
    struct aspi_exec rd = {.h = {.cmd = SC_EXEC_SCSI_CMD, .flags = SRB_DIR_IN}, .target = 0, .cdb_len = 10, .sense_len = 14,
                           .buf_len = 2048, .buf_pointer = (uint32_t)(uintptr_t)sector};
    memcpy(rd.cdb, read1, 10);
    x.buf_len = 64; before = model.packets;
    CHECK(SendASPI32Command(&x) == SS_PENDING && x.h.status == SS_COMP && model.audio_playing && model.packets == before + 1);
    CHECK(SendASPI32Command(&rd) == SS_PENDING && rd.h.status == SS_COMP && sector[0] == lba_byte(20, 0));
    CHECK(!model.audio_playing && model.packets == before + 2 && !strstr(diag_log, "busy"));
    /* A transport failure: the command timed out (HASTAT_COMMAND_TIMEOUT). */
    model.transport_error = 1;
    CHECK(SendASPI32Command(&rd) == SS_PENDING && rd.h.status == SS_ERR && rd.ha_stat == HASTAT_COMMAND_TIMEOUT);
    model.transport_error = 0;
    /* The residual count on CHECK CONDITION: nothing transferred, the
     * SRB_BufLen the request checked (another thread rewrites the field
     * during the call: the DLL writes the residual back). */
    model.no_medium = 1; rd.h.flags = SRB_DIR_IN | SRB_ENABLE_RESIDUAL_COUNT; rd.buf_len = 2048; model.mutate = &rd;
    CHECK(SendASPI32Command(&rd) == SS_PENDING && rd.h.status == SS_ERR && rd.buf_len == 2048 && (rd.sense[2] & 15) == 2);
    model.no_medium = 0; model.mutate = 0; rd.sense_len = 14; rd.cdb_len = 10;
    /* F9: SRB fields read once. Another thread rewrites SRB_BufLen,
     * SRB_SenseLen and SRB_CDBLen while the request runs; the request keeps
     * the values it checked (the kernel saw 64, the residual is 64 - 36). */
    x.h.flags = SRB_DIR_IN | SRB_ENABLE_RESIDUAL_COUNT; x.buf_len = 64; x.sense_len = 14; x.cdb_len = 6;
    model.mutate = &x;
    CHECK(SendASPI32Command(&x) == SS_PENDING && x.h.status == SS_COMP && model.last_buffer_bytes == 64 && x.buf_len == 28);
    model.mutate = 0;
    puts("PASS fx-safedisc wnaspi32 round 2: scan at DLL_PROCESS_ATTACH, descriptor closed at detach, overrun as HASTAT_DO_DU (SS_COMP with a direction flag), SS_BUFFER_TO_BIG above 64 KiB, HASTAT_COMMAND_TIMEOUT, residual on CHECK CONDITION, SRB fields read once");
    puts("PASS fx-safedisc wnaspi32 round 3: SS_BUFFER_TO_BIG exactly above the declared Maximum Transfer Length (65536 = CIUKI_CD_SCSI_MAX_BYTES; 64 KiB READ(10) runs), commands sent during CD audio (no SS_ASPI_IS_BUSY)");
}

int main(void) {
    test_topologies();
    test_adapter();
    test_disc_check_sequence();
    test_completion_and_errors();
    test_round2();
    puts("PASS fx-safedisc wnaspi32 host model");
    return 0;
}
