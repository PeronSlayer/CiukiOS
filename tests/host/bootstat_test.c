/* G14 boot-status sector and Automatic Skip Driver agent (core/bootstat.c)
 * on an in-memory device: adoption, refusal of foreign data, the Windows 98
 * two-failure rule, completion after the first frame, persistence order.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/bootstat.h>
#include <ciuki/boot_info.h>
#include <ciuki/abi.h>
#include <ciuki/blackbox.h>
#include "../../src/kernel/fs/blkdev.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

struct ciuki_boot_info g_boot;
unsigned fs_host_page_fail, fs_host_contig_fail, fs_host_contig_live;
static unsigned failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

#define START 2048u
static uint8_t disk[(START + 200) * 512];
static unsigned writes, flushes, fail_writes, fail_flushes, checking_bind;
static char logs[8192];
void klog(const char *f, ...)
{
    va_list a; va_start(a, f);
    size_t n = strlen(logs);
    vsnprintf(logs + n, sizeof(logs) - n, f, a);
    va_end(a);
    strncat(logs, "\n", sizeof(logs) - strlen(logs) - 1);
}
static int rd(struct blkdev *d, uint64_t lba, uint32_t n, void *b)
{
    if (blkdev_range(d, lba, n)) return -FS_EINVAL;
    memcpy(b, disk + lba * 512, n * 512); return 0;
}
static int wr(struct blkdev *d, uint64_t lba, uint32_t n, const void *b)
{
    if (checking_bind) CHECK(!bootstat_bound());
    if (blkdev_range(d, lba, n)) return -FS_EINVAL;
    if (fail_writes) { fail_writes--; return -FS_EIO; }
    memcpy(disk + lba * 512, b, n * 512); writes++; return 0;
}
static int fl(struct blkdev *d) { (void)d; if (checking_bind) CHECK(!bootstat_bound()); flushes++; if (fail_flushes) { fail_flushes--; return -FS_EIO; } return 0; }
static struct blkdev dev = { .read = rd, .write = wr, .flush = fl, .capacity = START + 200,
                             .sector_size = 512, .write_cache_state = BLKDEV_CACHE_ENABLED };

static uint8_t *sector9(void) { return disk + (START + BOOTSTAT_SECTOR) * 512; }
static void volume(bool descriptor)
{
    memset(disk, 0, sizeof(disk));
    if (descriptor) {
        uint8_t *d = disk + (START + BLACKBOX_DESCRIPTOR) * 512;
        memcpy(d, "CBB1", 4); bootstat_wr32(d + 4, 1); bootstat_wr32(d + 8, BLACKBOX_FIRST);
        bootstat_wr32(d + 12, BLACKBOX_SECTORS);
    }
}
static struct bootstat_record disk_record(void)
{
    struct bootstat_record r; memset(&r, 0, sizeof(r));
    CHECK(bootstat_decode(sector9(), &r));
    return r;
}
/* One start: loader (state 1, CBI_F_BOOT_FAILED if it was 1) then bind. */
static int boot(uint32_t extra_flags)
{
    struct bootstat_record r;
    uint32_t flags = extra_flags;
    if (bootstat_decode(sector9(), &r) && r.state) flags |= CBI_F_BOOT_FAILED;
    if (bootstat_decode(sector9(), &r)) flags |= (uint32_t)((r.disabled | r.skipped) & 0x7f) << CBI_F_SKIP_SHIFT;
    /* fx-ota: the loader's byte follows startup.inc (count, fallback bit, in progress). */
    if (!(flags & CBI_F_TEST_REQUEST) && bootstat_decode(sector9(), &r)) sector9()[BOOTSTAT_OFF_STATE] = bootstat_loader_state(sector9(), false);
    g_boot.flags = flags;
    logs[0] = 0;
    checking_bind=1;
    int e=bootstat_bind(&dev, START, 200);
    checking_bind=0;
    return e;
}

static void test_adoption_and_refusals(void)
{
    volume(false);
    CHECK(boot(0) == -FS_ENOENT && !bootstat_bound());          /* zero sector, no black box */
    volume(true);
    sector9()[100] = 1;
    CHECK(boot(0) == -FS_ENOENT && !bootstat_bound());          /* foreign data is never overwritten */
    CHECK(sector9()[100] == 1 && writes == 0);
    volume(true);
    CHECK(boot(CBI_F_TEST_REQUEST) == -FS_EOPNOTSUPP && !bootstat_bound());
    CHECK(boot(0) == 0 && bootstat_bound());
    struct bootstat_record r = disk_record();
    CHECK(r.state == 1 && r.boots == 1 && r.failures == 0 && strstr(logs, "adopt=1"));
    CHECK(writes == 1 && flushes == 1);
    /* A bad CRC is foreign. */
    sector9()[20] ^= 1;
    CHECK(boot(0) == -FS_ENOENT);
    sector9()[20] ^= 1;
    struct blkdev ro = dev; ro.flush = 0;
    g_boot.flags = 0;
    CHECK(bootstat_bind(&ro, START, 200) == -FS_EROFS);
}

static void test_two_failures_skip_a_class(void)
{
    volume(true);
    CHECK(boot(0) == 0);
    bootstat_begin(BOOTSTAT_SOUND);                   /* the start dies inside audio_init */
    CHECK(disk_record().active == 1u << BOOTSTAT_SOUND);
    CHECK(boot(0) == 0);                              /* failure 1 */
    struct bootstat_record r = disk_record();
    CHECK(r.failures == 1 && r.fail_count[BOOTSTAT_SOUND] == 1 && !r.skipped && r.blamed == 1u << BOOTSTAT_SOUND);
    CHECK(!bootstat_skip(BOOTSTAT_SOUND));
    bootstat_begin(BOOTSTAT_SOUND);
    CHECK(boot(0) == 0);                              /* failure 2: ASD skips sound */
    r = disk_record();
    CHECK(r.failures == 2 && r.fail_count[BOOTSTAT_SOUND] == 2 && r.skipped == 1u << BOOTSTAT_SOUND);
    CHECK(r.skipped_at[BOOTSTAT_SOUND] == 3 && bootstat_skip(BOOTSTAT_SOUND));
    CHECK(strstr(logs, "[asd] skip class=sound failures=2 boot=3"));
    struct ciuki_recovery_status s; bootstat_status(&s);
    CHECK(s.newly_skipped == 1u << BOOTSTAT_SOUND && s.skipped == s.newly_skipped && s.failures == 2);
    CHECK((s.boot_flags & CBI_F_BOOT_FAILED) && (s.boot_flags >> CBI_F_SKIP_SHIFT) == 1u << BOOTSTAT_SOUND);
    /* The next start skips it from the loader's flags, without new blame. */
    bootstat_begin(BOOTSTAT_NETWORK); bootstat_end(BOOTSTAT_NETWORK);
    bootstat_presented();
    CHECK(bootstat_service() == 0);
    r = disk_record();
    CHECK(r.state == 0 && r.failures == 0 && r.completed == 1 && r.skipped == 1u << BOOTSTAT_SOUND);
    CHECK(boot(0) == 0 && bootstat_skip(BOOTSTAT_SOUND));
    bootstat_status(&s);
    CHECK(!s.newly_skipped && !(s.boot_flags & CBI_F_BOOT_FAILED));
    /* Enable: the class loads again and its failures are forgotten. */
    CHECK(bootstat_enable(1u << BOOTSTAT_SOUND) == 0);
    r = disk_record();
    CHECK(!r.skipped && !r.fail_count[BOOTSTAT_SOUND] && !r.skipped_at[BOOTSTAT_SOUND]);
    CHECK(bootstat_enable(0x80) == -FS_EINVAL);
}

/* fx-glacc round 2: the display class's Automatic Skip Driver count is its
 * device record's (DM8, BOOTSTAT_KEYED_CLASSES): blamed, never counted or
 * skipped here; an older kernel's skip of it is handed over. */
static void test_keyed_display_class(void)
{
    volume(true);
    CHECK(boot(0) == 0);
    bootstat_begin(BOOTSTAT_DISPLAY);
    CHECK(boot(0) == 0);
    bootstat_begin(BOOTSTAT_DISPLAY);
    CHECK(boot(0) == 0);
    struct bootstat_record r = disk_record();
    CHECK(r.failures == 2 && r.blamed == 1u << BOOTSTAT_DISPLAY && !r.fail_count[BOOTSTAT_DISPLAY] && !r.skipped);
    CHECK(!bootstat_skip(BOOTSTAT_DISPLAY) && !strstr(logs, "[asd] skip"));
    /* An older kernel's record: display skipped at boot 3 with two failures. */
    r.skipped = 1u << BOOTSTAT_DISPLAY | 1u << BOOTSTAT_SOUND; r.fail_count[BOOTSTAT_DISPLAY] = 2; r.skipped_at[BOOTSTAT_DISPLAY] = 3;
    r.fail_count[BOOTSTAT_SOUND] = 2; r.state = 0;
    bootstat_encode(sector9(), &r);
    CHECK(boot(0) == 0);
    r = disk_record();
    CHECK(r.skipped == 1u << BOOTSTAT_SOUND && !r.fail_count[BOOTSTAT_DISPLAY] && !r.skipped_at[BOOTSTAT_DISPLAY]);
    CHECK(!bootstat_skip(BOOTSTAT_DISPLAY) && bootstat_skip(BOOTSTAT_SOUND));
    CHECK(strstr(logs, "[asd] class=display handed to its device record skipped=1 this_start=0 boot=4"));
    /* Selective startup and Step-by-step keep this start's bit. */
    r.skipped |= 1u << BOOTSTAT_DISPLAY; r.disabled = 1u << BOOTSTAT_DISPLAY;
    bootstat_encode(sector9(), &r);
    CHECK(boot(0) == 0 && bootstat_skip(BOOTSTAT_DISPLAY) && disk_record().disabled == 1u << BOOTSTAT_DISPLAY);
    CHECK(!(disk_record().skipped & 1u) && strstr(logs, "skipped=1 this_start=1"));
    r = disk_record(); r.skipped |= 1u << BOOTSTAT_DISPLAY; r.disabled = 0; bootstat_encode(sector9(), &r);
    CHECK(boot(CBI_F_STEP) == 0 && bootstat_skip(BOOTSTAT_DISPLAY) && !(disk_record().skipped & 1u));
    CHECK(boot(0) == 0 && !bootstat_skip(BOOTSTAT_DISPLAY));
}

static void test_failures_outside_classes_and_recovery(void)
{
    volume(true);
    CHECK(boot(0) == 0);
    CHECK(boot(0) == 0);                              /* died before any class */
    struct bootstat_record r = disk_record();
    CHECK(r.failures == 1 && !r.blamed && !r.skipped);
    bootstat_begin(BOOTSTAT_USB); bootstat_end(BOOTSTAT_USB);
    CHECK(disk_record().active == 1u << BOOTSTAT_USB);   /* end: no I/O in the caller */
    CHECK(bootstat_service() == 0);                   /* the writer task's next turn */
    CHECK(!disk_record().active);
    CHECK(boot(0) == 0);                              /* finished USB, died later */
    r = disk_record();
    CHECK(r.failures == 2 && !r.blamed && !r.fail_count[BOOTSTAT_USB]);
    /* A single failure is forgotten by a completed start that ran it. */
    bootstat_begin(BOOTSTAT_PORTS);
    CHECK(boot(0) == 0);
    CHECK(disk_record().fail_count[BOOTSTAT_PORTS] == 1);
    bootstat_begin(BOOTSTAT_PORTS); bootstat_end(BOOTSTAT_PORTS);
    bootstat_presented(); CHECK(bootstat_service() == 0);
    r = disk_record();
    CHECK(!r.fail_count[BOOTSTAT_PORTS] && !r.skipped && r.state == 0);
}

static void test_completion_waits_for_active_classes(void)
{
    volume(true);
    CHECK(boot(0) == 0);
    unsigned before = writes;
    bootstat_begin(BOOTSTAT_POWER);                   /* the ACPI thread */
    CHECK(writes == before + 1);
    bootstat_presented();
    CHECK(bootstat_service() == 0 && disk_record().state == 1);   /* not complete yet */
    bootstat_end(BOOTSTAT_POWER);
    CHECK(writes == before + 1);                      /* end does no I/O */
    CHECK(bootstat_service() == 0);
    struct bootstat_record r = disk_record();
    CHECK(r.state == 0 && r.completed == 1 && !r.active && strstr(logs, "start complete"));
    /* A late activation after completion: in progress again, then clean. */
    bootstat_begin(BOOTSTAT_DISPLAY);
    CHECK(disk_record().state == 1 && disk_record().active == 1);
    bootstat_end(BOOTSTAT_DISPLAY);
    CHECK(bootstat_service() == 0);
    r = disk_record();
    CHECK(r.state == 0 && !r.active && r.completed == 1);
    unsigned quiet = writes;
    CHECK(bootstat_service() == 0 && writes == quiet);
    bootstat_presented();                             /* every later frame: nothing */
    CHECK(writes == quiet);
    /* A failed write is retried by the writer task. */
    bootstat_begin(BOOTSTAT_DISPLAY); bootstat_end(BOOTSTAT_DISPLAY);
    fail_writes = 1;
    CHECK(bootstat_service() == -FS_EIO && strstr(logs, "write error"));
    CHECK(bootstat_service() == 0 && disk_record().state == 0);
}

static void test_configure_requests_and_menu_once(void)
{
    volume(true);
    CHECK(boot(0) == 0);
    CHECK(bootstat_configure(0x06, BOOTSTAT_REQ_MENU) == 0);
    struct bootstat_record r = disk_record();
    CHECK(r.disabled == 0x06 && r.request == BOOTSTAT_REQ_MENU);
    CHECK(bootstat_configure(0x80, 0) == -FS_EINVAL && bootstat_configure(0, 8) == -FS_EINVAL);
    CHECK(bootstat_schedule_scan(true) == 0);
    r = disk_record();
    CHECK(r.request == (BOOTSTAT_REQ_MENU | BOOTSTAT_REQ_SCANDISK | BOOTSTAT_REQ_THOROUGH));
    bootstat_presented(); CHECK(bootstat_service() == 0);
    /* Next start: disabled classes are this start's skips; requests are consumed. */
    CHECK(boot(0) == 0);
    CHECK(bootstat_skip(BOOTSTAT_SOUND) && bootstat_skip(BOOTSTAT_NETWORK) && !bootstat_skip(BOOTSTAT_USB));
    r = disk_record();
    CHECK(r.disabled == 0x06 && r.request == 0);
    struct ciuki_recovery_status s; bootstat_status(&s);
    CHECK(s.version == CIUKI_RECOVERY_VERSION && s.size == sizeof(s) && (s.flags & CIUKI_RECOVERY_VALID) &&
          !(s.flags & CIUKI_RECOVERY_COMPLETE) && s.disabled == 0x06 && s.boots == 2);
    bootstat_reset();
    bootstat_status(&s);
    CHECK(!s.flags && bootstat_configure(0, 0) == -FS_ENOENT && bootstat_enable(1) == -FS_ENOENT);
    bootstat_begin(BOOTSTAT_SOUND);                   /* unbound: no-ops */
    bootstat_presented();
    CHECK(bootstat_service() == 0);
}

static void test_record_codec(void)
{
    struct bootstat_record r = { .state = 1, .version = 1, .disabled = 0x41, .skipped = 2, .active = 4, .request = 5,
                                 .failures = 3, .blamed = 4, .boots = 0x01020304, .completed = 7 };
    r.fail_count[2] = 9; r.skipped_at[1] = 77;
    uint8_t b[512]; bootstat_encode(b, &r);
    struct bootstat_record back; CHECK(bootstat_decode(b, &back) && !memcmp(&r, &back, sizeof(r)));
    b[BOOTSTAT_OFF_STATE] = 0;                         /* the loader's byte is outside the CRC */
    CHECK(bootstat_decode(b, &back) && back.state == 0);
    b[BOOTSTAT_OFF_STATE] = 2; CHECK(bootstat_decode(b, &back) && back.auto_restarts == 1 && back.state == 0); /* fx-ota M5: bits 1-3 */
    b[BOOTSTAT_OFF_STATE] = 1; b[BOOTSTAT_OFF_SKIPPED] = 0x80; CHECK(!bootstat_decode(b, &back));
    bootstat_encode(b, &r); b[300] = 1; CHECK(!bootstat_decode(b, &back));
    CHECK(!strcmp(bootstat_class_name(BOOTSTAT_POWER), "power") && !strcmp(bootstat_class_name(9), "unknown"));
}

static void test_boot_identity_requires_durable_increment(void)
{
    struct ciuki_recovery_status s;
    volume(true); fail_writes=1;
    CHECK(boot(0)==-FS_EIO && !bootstat_bound());
    bootstat_status(&s); CHECK(!(s.flags&CIUKI_RECOVERY_VALID));
    CHECK(!boot(0)); bootstat_status(&s); CHECK((s.flags&CIUKI_RECOVERY_VALID) && s.boots==1);
    fail_flushes=1;
    CHECK(boot(0)==-FS_EIO && !bootstat_bound());
    bootstat_status(&s); CHECK(!(s.flags&CIUKI_RECOVERY_VALID));
    CHECK(!boot(0)); bootstat_status(&s); CHECK((s.flags&CIUKI_RECOVERY_VALID) && s.boots==3);
    struct bootstat_record r=disk_record(); r.boots=UINT32_MAX;
    bootstat_encode(sector9(),&r);
    CHECK(boot(0)==-FS_EIO && !bootstat_bound());
    bootstat_status(&s); CHECK(!(s.flags&CIUKI_RECOVERY_VALID));
    CHECK(disk_record().boots==UINT32_MAX);
    r.boots=UINT32_MAX-1; bootstat_encode(sector9(),&r);
    CHECK(boot(0)==-FS_EIO && !bootstat_bound());
    puts("PASS g32b boot identity: failed write/flush never VALID; next durable increment differs; saturation refused");
}


/* fx-ota: the update agent's bytes (docs/design/ciukios-update.md 5). */
static void test_update_codec_and_loader_byte(void)
{
    uint8_t b[512]; struct bootstat_record r, back;
    memset(&r, 0, sizeof(r));
    r.update_state = BOOTSTAT_UPDATE_ARMED; r.update_limit = 2; r.update_flags = BOOTSTAT_UPF_TRIAL | BOOTSTAT_UPF_ROLLBACK_SET;
    r.update_generation = 7; r.update_fails = 1; r.state = 1;
    bootstat_encode(b, &r);
    CHECK(b[BOOTSTAT_OFF_STATE] == 0x11 && b[BOOTSTAT_OFF_UPDATE_STATE] == 1 && b[BOOTSTAT_OFF_UPDATE_LIMIT] == 2 && b[63] == 3);
    CHECK(bootstat_decode(b, &back) && back.update_state == 1 && back.update_fails == 1 && back.update_limit == 2 &&
          back.update_flags == 3 && back.update_generation == 7 && back.state == 1);
    /* The loader's byte: counting toward the limit, the fallback bit, the key;
     * the record is a trial one, so bits 1-3 count the failed start too (M5). */
    CHECK(bootstat_loader_state(b, false) == 0xa3);                                      /* 1+1 >= limit 2, restarts 1 */
    b[BOOTSTAT_OFF_STATE] = 0x01; CHECK(bootstat_loader_state(b, false) == 0x13);         /* the first failure */
    b[BOOTSTAT_OFF_STATE] = 0x00; CHECK(bootstat_loader_state(b, false) == 0x01);         /* a completed start counts nothing */
    b[BOOTSTAT_OFF_STATE] = 0x71; CHECK(bootstat_loader_state(b, false) == 0xf3);         /* saturated fails, no wrap */
    b[BOOTSTAT_OFF_STATE] = 0x7f; CHECK(bootstat_loader_state(b, false) == 0xff);         /* both counters saturated */
    b[BOOTSTAT_OFF_STATE] = 0x00; CHECK(bootstat_loader_state(b, true) == 0x81);          /* the menu's 0 */
    /* bit 7 decodes as FALLBACK whatever byte 60 says; the CRC still holds (byte 4 excluded). */
    b[BOOTSTAT_OFF_STATE] = 0xa1;
    CHECK(bootstat_decode(b, &back) && back.update_state == BOOTSTAT_UPDATE_FALLBACK && back.update_fails == 2 && back.state == 1);
    /* Older records (zero bytes 60-67) decode with no update state; reserved bits in byte 4 are foreign. */
    memset(&r, 0, sizeof(r)); bootstat_encode(b, &r);
    CHECK(bootstat_decode(b, &back) && back.update_state == 0 && back.update_limit == 0);
    b[BOOTSTAT_OFF_STATE] = 0x0e; CHECK(bootstat_decode(b, &back) && back.auto_restarts == 7);
    b[BOOTSTAT_OFF_STATE] = 0x00; b[BOOTSTAT_OFF_UPDATE_STATE] = 3; bootstat_wr32(b + BOOTSTAT_OFF_CRC, bootstat_crc(b));
    CHECK(!bootstat_decode(b, &back));
}
static void test_update_arm_confirm_and_fallback(void)
{
    volume(true);
    CHECK(boot(0) == 0);
    /* The apply boot arms: state 0 (not a failure of the new version), ARMED, generation 1. */
    CHECK(bootstat_update_arm(2, true, true) == 0);
    struct bootstat_record r = disk_record();
    CHECK(r.state == 0 && r.update_state == BOOTSTAT_UPDATE_ARMED && r.update_fails == 0 && r.update_limit == 2 &&
          r.update_generation == 1 && (r.update_flags & BOOTSTAT_UPF_ROLLBACK_SET));
    CHECK(strstr(logs, "[update] armed limit=2 generation=1"));
    /* The new version boots; the loader marked it in progress; the desktop frame confirms it. */
    CHECK(boot(0) == 0);
    bootstat_presented();
    CHECK(bootstat_service() == 0);
    r = disk_record();
    CHECK(r.state == 0 && r.update_state == BOOTSTAT_UPDATE_NONE && (r.update_flags & BOOTSTAT_UPF_ROLLBACK_SET));
    CHECK(strstr(logs, "[update] confirmed generation=1"));
    /* The hold (update_confirm=manual): the frame does not settle it, confirm does. */
    CHECK(bootstat_update_arm(3, true, true) == 0);
    CHECK(boot(0) == 0);
    bootstat_hold_completion(true);
    bootstat_presented();
    CHECK(bootstat_service() == 0);
    r = disk_record();
    CHECK(r.state == 1 && r.update_state == BOOTSTAT_UPDATE_ARMED);
    bootstat_hold_completion(false);
    CHECK(bootstat_service() == 0);
    r = disk_record();
    CHECK(r.state == 0 && r.update_state == BOOTSTAT_UPDATE_NONE);
    /* The loader's count survives the kernel's own writes (bind, begin), and the
     * fallback it records is what the kernel reads at the next start. */
    CHECK(bootstat_update_arm(2, true, true) == 0);
    CHECK(boot(0) == 0);                              /* new version, start 1: never completes */
    bootstat_update_get(&r);
    CHECK(r.update_fails == 0 && r.update_state == BOOTSTAT_UPDATE_ARMED);
    CHECK(boot(0) == 0);                              /* start 2: the loader counted one failure */
    bootstat_update_get(&r);
    CHECK(r.update_fails == 1 && r.update_state == BOOTSTAT_UPDATE_ARMED && disk_record().update_fails == 1);
    bootstat_begin(BOOTSTAT_SOUND);
    CHECK(disk_record().update_fails == 1 && (sector9()[BOOTSTAT_OFF_STATE] & 0x70) == 0x10);
    CHECK(boot(0) == 0);                              /* start 3: the limit, the loader took the rollback kernel */
    bootstat_update_get(&r);
    CHECK(r.update_state == BOOTSTAT_UPDATE_FALLBACK && r.update_fails == 2 && (sector9()[BOOTSTAT_OFF_STATE] & 0x80));
    /* update_boot.c restored the set: settle clears the fallback and the count. */
    CHECK(bootstat_update_settle(false) == 0);
    r = disk_record();
    CHECK(r.update_state == BOOTSTAT_UPDATE_NONE && r.update_fails == 0 && !(r.update_flags & BOOTSTAT_UPF_ROLLBACK_SET) &&
          sector9()[BOOTSTAT_OFF_STATE] == 0x01);
    /* Software request (ciuki-update rollback): only with a rollback set. */
    CHECK(bootstat_update_request_fallback() == -FS_ENOENT);
    CHECK(bootstat_update_arm(2, true, true) == 0);
    CHECK(bootstat_update_request_fallback() == 0 && disk_record().update_state == BOOTSTAT_UPDATE_FALLBACK);
    /* H1: the pre-apply arm keeps this start in progress, so a death inside
     * the apply is counted; the post-apply arm completes it. */
    CHECK(boot(0) == 0);
    CHECK(bootstat_update_arm(2, true, false) == 0);
    r = disk_record();
    CHECK(r.state == 1 && r.update_state == BOOTSTAT_UPDATE_ARMED && r.update_fails == 0);
    uint32_t generation = r.update_generation;
    CHECK(boot(0) == 0);                              /* the apply boot died */
    bootstat_update_get(&r);
    CHECK(r.update_fails == 1 && r.update_state == BOOTSTAT_UPDATE_ARMED && disk_record().update_generation == generation);
    CHECK(bootstat_update_arm(2, true, false) == 0);  /* the resumed apply arms again: fails reset, still in progress */
    CHECK(boot(0) == 0);                              /* died again: 1 */
    CHECK(boot(0) == 0);                              /* and again: 2 >= limit: FALLBACK, the rollback kernel */
    bootstat_update_get(&r);
    CHECK(r.update_state == BOOTSTAT_UPDATE_FALLBACK);
    CHECK(bootstat_update_settle(false) == 0);
    CHECK(bootstat_update_arm(2, true, true) == 0);
    CHECK(disk_record().state == 0 && disk_record().update_generation == generation + 1);
    /* L2: an orderly shutdown of a held (unconfirmed) start ends it cleanly,
     * still ARMED; a shutdown of a start that was never presented does not. */
    CHECK(boot(0) == 0);
    bootstat_hold_completion(true);
    bootstat_clean_shutdown();
    CHECK(disk_record().state == 1);                  /* not presented: a real failure if it ends here */
    bootstat_presented();
    bootstat_clean_shutdown();
    r = disk_record();
    CHECK(r.state == 0 && r.update_state == BOOTSTAT_UPDATE_ARMED);
    CHECK(boot(0) == 0);
    bootstat_update_get(&r);
    CHECK(r.update_fails == 0 && r.update_state == BOOTSTAT_UPDATE_ARMED);   /* not counted */
    bootstat_hold_completion(true);
    bootstat_presented();
    CHECK(disk_record().update_state == BOOTSTAT_UPDATE_ARMED);
    bootstat_hold_completion(false);                  /* ciuki-update confirm */
    CHECK(bootstat_service() == 0 && disk_record().update_state == BOOTSTAT_UPDATE_NONE);
    /* M5: the trial restart count in bits 1-3 (loader), cleared by completion. */
    uint8_t b[512]; struct bootstat_record c; memset(&c, 0, sizeof(c)); c.state = 1; c.update_flags = BOOTSTAT_UPF_TRIAL;
    bootstat_encode(b, &c);
    CHECK(bootstat_loader_state(b, false) == 0x03 && !bootstat_loader_menu_cap(b));
    b[BOOTSTAT_OFF_STATE] = 0x07; CHECK(bootstat_loader_state(b, false) == 0x09 && !bootstat_loader_menu_cap(b));   /* 3 -> 4 */
    b[BOOTSTAT_OFF_STATE] = 0x09; CHECK(bootstat_loader_state(b, false) == 0x0b && bootstat_loader_menu_cap(b));    /* 4 -> 5: the menu */
    b[BOOTSTAT_OFF_STATE] = 0x0f; CHECK(bootstat_loader_state(b, false) == 0x0f && bootstat_loader_menu_cap(b));    /* saturated */
    CHECK(bootstat_decode(b, &c) && c.auto_restarts == 7 && c.state == 1);
    c.update_flags = 0; c.state = 1; bootstat_encode(b, &c); b[BOOTSTAT_OFF_STATE] = 0x01;
    CHECK(bootstat_loader_state(b, false) == 0x01);                     /* no trial: no count */
    bootstat_complete(&c, 0); CHECK(c.auto_restarts == 0);
    /* The trial flag is written only when it changes. */
    unsigned before = writes;
    CHECK(bootstat_update_set_trial(true) == 0 && writes == before + 1 && (disk_record().update_flags & BOOTSTAT_UPF_TRIAL));
    CHECK(bootstat_update_set_trial(true) == 0 && writes == before + 1);
    CHECK(bootstat_update_set_trial(false) == 0 && writes == before + 2);
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    test_record_codec();
    test_adoption_and_refusals();
    test_two_failures_skip_a_class();
    test_keyed_display_class();
    test_failures_outside_classes_and_recovery();
    test_completion_waits_for_active_classes();
    test_configure_requests_and_menu_once();
    test_boot_identity_requires_durable_increment();
    test_update_codec_and_loader_byte();
    test_update_arm_confirm_and_fallback();
    printf("bootstat: %u failures\n", failures);
    return failures != 0;
}
