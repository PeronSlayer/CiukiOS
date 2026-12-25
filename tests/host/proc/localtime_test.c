/* G1: production time-zone service (proc/timezone.c), clock seeding from
 * an RTC that keeps LOCAL time, daylight-saving changes while running and
 * while switched off, setting the clock and the zone with and without the
 * time authority, the syscall record, TZ for spawned programs, and FAT
 * timestamps (local on disk, UTC through stat) on the real FAT/VFS/posix
 * path of files_test.c. Europe/Rome 2026: CEST from 29 March 01:00 UTC to
 * 25 October 01:00 UTC.
 * SPDX-License-Identifier: GPL-2.0-only */
#define FD_TABLE_STACK_TEST
#include "files_test.c"
#include "../../../src/kernel/lib/tzrule.c"
#include "../../../src/kernel/proc/timezone.c"
#include "../../../src/kernel/lib/sntp_config.c"
#include "../../../src/kernel/proc/sntp.c"

static struct ciuki_sntp transport_state;
static bool transport_has_sample;
static int64_t transport_offset;
static int transport_update_error;
void sntp_transport_configure(const char *name,bool on)
{ memcpy(transport_state.server,name,strlen(name)+1);transport_state.flags=on ? CIUKI_SNTP_ENABLED : 0; }
void sntp_transport_snapshot(struct ciuki_sntp *q) { *q=transport_state; }
int sntp_transport_update(void) { return transport_update_error; }
bool sntp_transport_sample(int64_t *o)
{ bool ready=transport_has_sample;*o=transport_offset;transport_has_sample=false;return ready; }
void sntp_transport_complete(uint32_t result,int error,int64_t utc)
{ transport_state.result=result;transport_state.error=error;transport_state.last_utc=utc; }

static char klog_text[4096];
void klog(const char *fmt, ...)
{
    size_t n = strlen(klog_text);
    va_list a; va_start(a, fmt);
    if (n + 200 < sizeof(klog_text)) { vsnprintf(klog_text + n, sizeof(klog_text) - n - 1, fmt, a); strcat(klog_text, "\n"); }
    va_end(a);
}

static char store[512];
static char fresh_settings[512];
static size_t store_n;
static unsigned store_writes;
static int store_error;
static int store_read_error;
/* fx-e500boot: every read of the store, and those made while the caller
 * holds the namespace lock (in the kernel that read takes the same lock: the
 * task waits on itself; the host mutex would simply block the test). */
static unsigned store_reads, store_reads_locked;
static int mem_read(char *t, size_t cap, size_t *n)
{
    store_reads++;
    if (pthread_mutex_trylock(&vfs.lock)) store_reads_locked++;
    else pthread_mutex_unlock(&vfs.lock);
    if (store_read_error) return store_read_error;
    if (!store_n) return -ENOENT;
    CHECK(store_n <= cap); memcpy(t, store, store_n); *n = store_n; return 0;
}
static int mem_write(const char *t, size_t n)
{
    if (store_error) return store_error;
    CHECK(n < sizeof(store)); memcpy(store, t, n); store_n = n; store[n] = 0; store_writes++; return 0;
}
static int64_t civil(int y, unsigned mo, unsigned d, unsigned h, unsigned mi, unsigned s)
{ return tzr_days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + s; }
static void rtc_set(int64_t local)
{
    int64_t y; unsigned m, d; int64_t days = tzr_floor_div(local, 86400), rem = local - days * 86400;
    tzr_civil_from_days(days, &y, &m, &d);
    setup_rtc_date = (uint16_t)((y - 1980) << 9 | m << 5 | d);
    setup_rtc_time = (uint16_t)((rem / 3600) << 11 | ((rem / 60) % 60) << 5 | (rem % 60) / 2);
}
static int64_t rtc_get(void) { int64_t s; CHECK(clock_fat_civil(setup_rtc_date, setup_rtc_time, &s)); return s; }
static bool fake_rtc(uint16_t *date, uint16_t *time, uint8_t *tenths)
{ *date = setup_rtc_date; *time = setup_rtc_time; *tenths = 0; return true; }
static void configure(const char *zone, const char *tz, int rtc_local, int bias)
{
    struct tzr r; CHECK(tzr_parse(tz, &r));
    store_n = (size_t)snprintf(store, sizeof(store), "version=2\nrtc_local=%d\noffset_minutes=%d\nzone=%s\ntz=%s\nauto_dst=1\nrtc_bias_minutes=%d\n",
                               rtc_local, r.std_offset/60, zone, tz, bias);
}
#define ROME "CET-1CEST,M3.5.0,M10.5.0/3"
static void boot(int bias, int64_t rtc_local, int rtc_mode)
{
    configure("Europe/Rome", ROME, rtc_mode, bias);
    timezone_reset(); timezone_set_store(mem_read, mem_write);
    rtc_set(rtc_local); fs_set_calendar_clock(fake_rtc);
    g_ticks = 5000; file_clock_start(42, true);
}
static int64_t now(void) { struct ciuki_timespec t; CHECK(!file_clock_now(CLOCK_REALTIME, client, &t)); return t.tv_sec; }
static int op(uint32_t operation, struct ciuki_time_zone *q)
{
    q->version = CIUKI_TIME_VERSION; q->size = sizeof(*q); q->operation = operation;
    return timezone_call(client, q);
}
static void time_test_authority(bool admin)
{
    /* Fake account admission; production timezone_call queries credentials. */
    client->subject->credential=(struct ciuki_credential){.version=1,.size=64,.uid=1000,
        .primary_gid=545,.session_id=1,.flags=CIUKI_CRED_INTERACTIVE,
        .group_count=admin ? 2 : 1,.groups={admin ? 544 : 545,admin ? 545 : 0}};
    client->time_capability=!admin; /* stale compatibility flags are irrelevant */
}
static unsigned rtc_writes(void) { return setup_rtc_writes; }

static void machine_settings(const char *text)
{
    struct vfs_table *t;
    CHECK(!clock_table(&t));
    int e = vfs_mkdir(t, "C:\\system", 0);
    CHECK(!e || e == -FS_EEXIST);
    e = vfs_mkdir(t, "C:\\system\\settings", 0);
    CHECK(!e || e == -FS_EEXIST);
    int fd = vfs_open(t, "C:\\system\\settings\\desktop.cfg",
        VFS_WRITE | VFS_CREATE | VFS_TRUNCATE, VFS_DENY_NONE, 0);
    CHECK(fd >= 0);
    size_t n = 0;
    CHECK(!vfs_write(t, fd, text, strlen(text), &n) && n == strlen(text));
    CHECK(!vfs_close(t, fd));
    vfs_table_destroy(t); desktop_buffer_free(t, sizeof(*t), MM_IO_REQUEST);
}

static void test_default_migration(void)
{
    struct ciuki_time_zone q = {0};
    char env[96], id[48];
    /* Give the real store its own mounted VFS/volume. Never attach the
     * same mounted FAT instance to two VFS owners at once. */
    CHECK(!vfs_detach(&vfs, 3));
    CHECK(!fat_mount(&volumes[1], &cache, &disk[1].dev, 0, disk[1].dev.capacity, true));
    vfs_init(&media_observation.vfs);
    CHECK(!vfs_attach(&media_observation.vfs, 2, &volumes[1]));
    /* The actual file staged in a fresh image: English UI, Italian region. */
    machine_settings(fresh_settings);
    CHECK(!timezone_store_default(id, sizeof(id)) && !strcmp(id, "Europe/Rome"));
    CHECK(timezone_store_default(id, 2) == -E2BIG);
    /* The real FAT store, as used at the first package-update boot. */
    timezone_set_store(0, 0); timezone_reset();
    rtc_set(civil(2026, 11, 13, 21, 29, 58)); fs_set_calendar_clock(fake_rtc);
    unsigned writes = rtc_writes(); file_clock_start(42, true);
    CHECK(now() == civil(2026, 11, 13, 20, 29, 58) && rtc_writes() == writes);
    char persisted[512]; size_t persisted_n;
    CHECK(!timezone_store_read(persisted, sizeof(persisted), &persisted_n));
    struct tzr_config persisted_config;
    CHECK(tzr_config_parse(persisted, persisted_n, &persisted_config));
    CHECK(!strcmp(persisted_config.zone, "Europe/Rome") && persisted_config.rtc_local && persisted_config.rtc_bias_minutes == 60);
    timezone_reset(); file_clock_start(42, true);
    CHECK(now() == civil(2026, 11, 13, 20, 29, 58) && rtc_writes() == writes);
    /* Control Panel's zone operation through the real FAT configuration
     * store, including a restart and a return to the original zone. */
    time_test_authority(true);
    strcpy(q.zone, "Asia/Kolkata"); strcpy(q.rule, "IST-5:30");
    CHECK(!op(CIUKI_TIME_SET_ZONE, &q) && q.offset_minutes == 330);
    CHECK(q.utc_seconds == civil(2026, 11, 13, 20, 29, 58));
    CHECK(q.local_seconds == civil(2026, 11, 14, 1, 59, 58) && rtc_get() == q.local_seconds);
    timezone_reset(); file_clock_start(42, true);
    CHECK(!op(CIUKI_TIME_GET, &q) && !strcmp(q.zone, "Asia/Kolkata"));
    CHECK(q.utc_seconds == civil(2026, 11, 13, 20, 29, 58) && q.rtc_bias_minutes == 330);
    q = (struct ciuki_time_zone){.flags = CIUKI_TIME_AUTO_DST};
    strcpy(q.zone, "Europe/Rome"); strcpy(q.rule, ROME);
    CHECK(!op(CIUKI_TIME_SET_ZONE, &q) && q.local_seconds == civil(2026, 11, 13, 21, 29, 58));
    time_test_authority(false);
    timezone_set_store(mem_read, mem_write);
    static const int dates[][5] = {
        {1, 15, 12, 0, 60}, {7, 1, 12, 0, 120},
        {3, 29, 1, 59, 60}, {3, 29, 3, 0, 120},
        {10, 25, 2, 30, 120}, {10, 25, 3, 0, 60},
        {11, 13, 21, 29, 60}
    };
    for (unsigned i = 0; i < sizeof(dates)/sizeof(dates[0]); i++) {
        int64_t wall = civil(2026, dates[i][0], dates[i][1], dates[i][2], dates[i][3], 58);
        store_n = 0; store_writes = 0; timezone_reset(); rtc_set(wall);
        unsigned w = rtc_writes();
        file_clock_start(42, true);
        CHECK(now() == wall - dates[i][4]*60 && rtc_get() == wall);
        CHECK(!op(CIUKI_TIME_GET, &q) && q.utc_seconds == now() && q.local_seconds == wall);
        CHECK(!strcmp(q.zone, "Europe/Rome") && !strcmp(q.rule, ROME));
        CHECK(q.rtc_bias_minutes == dates[i][4] && (q.flags & CIUKI_TIME_RTC_LOCAL));
        CHECK(!(q.flags & CIUKI_TIME_ADJUSTED) && rtc_writes() == w && store_writes == 1);
        CHECK(timezone_env(env, sizeof(env)) && !strcmp(env, "TZ=" ROME));
        /* The saved bias is applied once, including the next boot. */
        timezone_reset(); file_clock_start(42, true);
        CHECK(now() == wall - dates[i][4]*60 && !op(CIUKI_TIME_GET, &q) && q.local_seconds == wall);
        CHECK(store_writes == 1 && rtc_writes() == w);
    }
    /* Package update of old Setup's anonymous zero-zone configuration. */
    configure("", "UTC0", 1, 0); store_writes = 0;
    timezone_reset(); rtc_set(civil(2026, 11, 13, 21, 29, 58)); file_clock_start(42, true);
    CHECK(now() == civil(2026, 11, 13, 20, 29, 58) && store_writes == 1);
    CHECK(strstr(store, "zone=Europe/Rome\n") && strstr(store, "rtc_bias_minutes=60\n"));
    /* An explicit zone/RTC convention must never be guessed over. */
    static const char *const saved[] = {
        "version=2\nrtc_local=1\nzone=Etc/UTC\ntz=UTC0\n",
        "version=2\nrtc_local=0\nzone=\ntz=UTC0\n",
        "version=2\nrtc_local=1\ntz=UTC0\nauto_dst=0\n",
        "version=1\nrtc_local=1\noffset_minutes=60\n",
        "version=2\nrtc_local=1\ntz=CET-1\n",
        "version=3\nrtc_local=1\ntz=UTC0\n"
    };
    for (unsigned i = 0; i < sizeof(saved)/sizeof(saved[0]); i++) {
        strcpy(store, saved[i]); store_n = strlen(store); store_writes = 0;
        timezone_reset(); file_clock_start(42, true);
        CHECK(!store_writes && !strcmp(store, saved[i]));
        if (i == sizeof(saved)/sizeof(saved[0]) - 1) {
            int64_t utc = now(); unsigned writes = rtc_writes();
            CHECK(timezone_discipline(-3600000) == -EAGAIN && now() == utc);
            CHECK(!store_writes && rtc_writes() == writes);
        }
    }
    /* Fresh read-only Setup media retains the fallback interpretation but
     * reports that its RTC convention is unset, unlike explicit RTC UTC. */
    int64_t wall = rtc_get(); unsigned w = rtc_writes();
    const int errors[] = {-EIO, -EROFS};
    for (unsigned i = 0; i < sizeof(errors)/sizeof(*errors); i++) {
        store_n = 0; store_writes = 0; store_error = errors[i];
        timezone_reset(); file_clock_start(42, true);
        CHECK(now() == wall && !store_writes && rtc_writes() == w && strstr(klog_text, "result=deferred"));
        CHECK(!op(CIUKI_TIME_GET, &q) && (q.flags & CIUKI_TIME_RTC_UNSET));
        CHECK(!(q.flags & CIUKI_TIME_RTC_LOCAL) && q.local_seconds == wall);
        CHECK(timezone_discipline(-3600000) == -EAGAIN && now() == wall);
        CHECK(!store_writes && rtc_writes() == w && !tz_busy);
        transport_has_sample = true; transport_offset = -3600000; service_step();
        CHECK(transport_state.result == CIUKI_SNTP_IO && transport_state.error == -EAGAIN);
        CHECK(now() == wall && !store_writes && rtc_writes() == w);
    }
    /* A read error cannot be mistaken for an explicit UTC-RTC setting. */
    store_error = 0; store_read_error = -EIO; timezone_reset(); file_clock_start(42, true);
    CHECK(timezone_discipline(-3600000) == -EAGAIN && now() == wall);
    CHECK(!store_writes && rtc_writes() == w);
    store_read_error = 0;
    store_error = 0; timezone_reset(); file_clock_start(42, true);
    CHECK(now() == wall - 3600 && store_writes == 1);
    CHECK(!op(CIUKI_TIME_GET, &q) && !(q.flags & CIUKI_TIME_RTC_UNSET));
    configure("Etc/UTC", "UTC0", 0, 0);
    timezone_reset(); file_clock_start(42, true);
    CHECK(!op(CIUKI_TIME_GET, &q) && !(q.flags & (CIUKI_TIME_RTC_LOCAL | CIUKI_TIME_RTC_UNSET)));
    store_n = 0; store_error = -EROFS; timezone_reset(); file_clock_start(42, true);
    store_error = 0; time_test_authority(true);
    q = (struct ciuki_time_zone){.flags = CIUKI_TIME_AUTO_DST};
    strcpy(q.zone, "Etc/UTC"); strcpy(q.rule, "UTC0");
    CHECK(!op(CIUKI_TIME_SET_ZONE, &q) && !(q.flags & CIUKI_TIME_RTC_UNSET));
    time_test_authority(false);
    /* A bad RTC cannot persist a bias derived from the build epoch. */
    store_n = 0; store_writes = 0; timezone_reset(); file_clock_start(42, false);
    CHECK(!store_writes);
    /* An older machine with language but no regional line also migrates. */
    machine_settings("ui_language=it\nkeyboard=us\n");
    timezone_reset(); file_clock_start(42, true);
    CHECK(!op(CIUKI_TIME_GET, &q) && !strcmp(q.zone, "Europe/Rome"));
    machine_settings("regional_locale=en_US\nui_language=it\nkeyboard=it\n");
    CHECK(!timezone_store_default(id, sizeof(id)) && !strcmp(id, "Etc/UTC"));
    store_n = 0; timezone_reset(); file_clock_start(42, true);
    CHECK(now() == wall && !op(CIUKI_TIME_GET, &q) && !strcmp(q.zone, "Etc/UTC"));
    /* Reproduce the fresh-image failure before the region was seeded:
     * SNTP correctly supplies UTC, but the UTC zone displays one hour less. */
    rtc_set(civil(2026, 11, 16, 12, 45, 0));
    store_n = 0; timezone_reset(); file_clock_start(42, true);
    CHECK(!timezone_discipline(-3600000) && !op(CIUKI_TIME_GET, &q));
    CHECK(q.local_seconds == civil(2026, 11, 16, 11, 45, 0));
    /* With the staged region the same local RTC already seeds true UTC;
     * a small network correction cannot remove the CET hour. */
    machine_settings(fresh_settings);
    rtc_set(civil(2026, 11, 16, 12, 45, 0));
    store_n = 0; timezone_reset(); file_clock_start(42, true);
    CHECK(now() == civil(2026, 11, 16, 11, 45, 0));
    CHECK(!op(CIUKI_TIME_GET, &q) && q.local_seconds == civil(2026, 11, 16, 12, 45, 0));
    transport_has_sample = true; transport_offset = 2000; service_step();
    CHECK(transport_state.result == CIUKI_SNTP_STEP && !transport_state.error);
    CHECK(!op(CIUKI_TIME_GET, &q) && q.local_seconds == civil(2026, 11, 16, 12, 45, 2));
    CHECK(rtc_get() == q.local_seconds && q.rtc_bias_minutes == 60);
    timezone_reset(); file_clock_start(42, true);
    CHECK(!op(CIUKI_TIME_GET, &q) && q.local_seconds == civil(2026, 11, 16, 12, 45, 2));
    machine_settings("");
    CHECK(!vfs_detach(&media_observation.vfs, 2));
    vfs_destroy(&media_observation.vfs);
    CHECK(!fat_mount(&volumes[1], &cache, &disk[1].dev, 0, disk[1].dev.capacity, true));
    CHECK(!vfs_attach(&vfs, 3, &volumes[1]));
    puts("localtime defaults: Italian locale/language, package migration, CET/CEST boundaries, unchanged RTC/wall clock, reboot once, explicit choices, persistence failure and unqualified RTC PASS");
}

static void test_boot_and_dst(void)
{
    struct ciuki_time_zone q = {0};
    /* Winter boot: the RTC says 12:00 CET. */
    boot(60, civil(2026, 1, 15, 12, 0, 0), 1);
    CHECK(now() == civil(2026, 1, 15, 11, 0, 0));
    unsigned w = rtc_writes();
    CHECK(!op(CIUKI_TIME_GET, &q) && q.offset_minutes == 60 && q.local_seconds == civil(2026, 1, 15, 12, 0, 0));
    CHECK(q.flags == (CIUKI_TIME_AUTO_DST | CIUKI_TIME_RTC_LOCAL) && rtc_writes() == w);
    CHECK(q.standard_minutes == 60 && q.daylight_minutes == 120 && q.rtc_bias_minutes == 60);
    CHECK(!strcmp(q.zone, "Europe/Rome") && !strcmp(q.rule, ROME) && !strcmp(q.standard_name, "CET") && !strcmp(q.daylight_name, "CEST"));
    CHECK(q.next_change == civil(2026, 3, 29, 1, 0, 0));
    /* Summer boot: the RTC says 12:00 CEST. */
    boot(120, civil(2026, 7, 1, 12, 0, 0), 1);
    CHECK(now() == civil(2026, 7, 1, 10, 0, 0));
    CHECK(!op(CIUKI_TIME_GET, &q) && q.offset_minutes == 120 && (q.flags & CIUKI_TIME_DAYLIGHT) && rtc_writes() == w);
    /* Switched off across the spring change: the RTC still holds CET. */
    boot(60, civil(2026, 4, 1, 12, 0, 0), 1);
    CHECK(now() == civil(2026, 4, 1, 11, 0, 0));
    store_writes = 0;
    CHECK(!op(CIUKI_TIME_GET, &q) && (q.flags & CIUKI_TIME_ADJUSTED) && q.rtc_bias_minutes == 120);
    CHECK(rtc_writes() == w + 1 && rtc_get() == civil(2026, 4, 1, 13, 0, 0) && store_writes == 1);
    CHECK(strstr(store, "rtc_bias_minutes=120\n"));
    CHECK(!op(CIUKI_TIME_GET, &q) && rtc_writes() == w + 1 && (q.flags & CIUKI_TIME_ADJUSTED));
    time_test_authority(false);
    CHECK(op(CIUKI_TIME_ACKNOWLEDGE, &q) == -EPERM);
    time_test_authority(true);
    CHECK(!op(CIUKI_TIME_ACKNOWLEDGE, &q) && !(q.flags & CIUKI_TIME_ADJUSTED) && (q.flags & CIUKI_TIME_AUTHORITY));
    w = rtc_writes();
    /* Running across the spring change: 01:59 CET -> 03:00 CEST. */
    boot(60, civil(2026, 3, 29, 1, 59, 0), 1);
    CHECK(now() == civil(2026, 3, 29, 0, 59, 0));
    CHECK(!op(CIUKI_TIME_GET, &q) && !(q.flags & CIUKI_TIME_ADJUSTED) && rtc_writes() == w);
    g_ticks += 60000;
    CHECK(!op(CIUKI_TIME_GET, &q) && (q.flags & CIUKI_TIME_ADJUSTED) && (q.flags & CIUKI_TIME_DAYLIGHT));
    CHECK(q.local_seconds == civil(2026, 3, 29, 3, 0, 0) && rtc_get() == civil(2026, 3, 29, 3, 0, 0) && q.rtc_bias_minutes == 120);
    CHECK(q.next_change == civil(2026, 10, 25, 1, 0, 0));
    /* Running across the autumn change: 02:59 CEST -> 02:00 CET. */
    boot(120, civil(2026, 10, 25, 2, 59, 0), 1);
    CHECK(now() == civil(2026, 10, 25, 0, 59, 0));
    w = rtc_writes();
    CHECK(!op(CIUKI_TIME_GET, &q) && rtc_writes() == w);
    g_ticks += 60000;
    CHECK(!op(CIUKI_TIME_GET, &q) && (q.flags & CIUKI_TIME_ADJUSTED) && !(q.flags & CIUKI_TIME_DAYLIGHT));
    CHECK(q.local_seconds == civil(2026, 10, 25, 2, 0, 0) && rtc_get() == civil(2026, 10, 25, 2, 0, 0) && q.rtc_bias_minutes == 60);
    /* RTC kept in UTC: no correction at either change. */
    boot(0, civil(2026, 3, 29, 0, 59, 0), 0);
    CHECK(now() == civil(2026, 3, 29, 0, 59, 0));
    w = rtc_writes(); g_ticks += 60000;
    CHECK(!op(CIUKI_TIME_GET, &q) && rtc_writes() == w && q.offset_minutes == 120 && !(q.flags & CIUKI_TIME_RTC_LOCAL));
    /* No clock.cfg: the historical UTC convention. */
    store_n = 0; timezone_reset(); rtc_set(civil(2026, 7, 1, 12, 0, 0)); file_clock_start(42, true);
    CHECK(now() == civil(2026, 7, 1, 12, 0, 0) && !op(CIUKI_TIME_GET, &q) && !q.offset_minutes && !strcmp(q.rule, "UTC0"));
    char env[96];
    CHECK(timezone_env(env, sizeof(env)) && !strcmp(env, "TZ=UTC0"));
    /* Version 1 file (f9-04b Setup): fixed offset, RTC local. */
    store_n = (size_t)snprintf(store, sizeof(store), "version=1\nrtc_local=1\noffset_minutes=60\n");
    timezone_reset(); rtc_set(civil(2026, 7, 1, 12, 0, 0)); file_clock_start(42, true);
    CHECK(now() == civil(2026, 7, 1, 11, 0, 0) && !op(CIUKI_TIME_GET, &q) && q.offset_minutes == 60 && !(q.flags & CIUKI_TIME_ADJUSTED));
    puts("localtime boot/DST: RTC local in CET and CEST, change while off (adjusted once, acknowledged), both 2026 change days while running, RTC in UTC, no file, version 1 PASS");
}

static void test_set(void)
{
    struct ciuki_time_zone q = {0};
    boot(120, civil(2026, 10, 24, 20, 0, 0), 1);
    time_test_authority(false);
    unsigned w = rtc_writes();
    q.local_seconds = civil(2026, 12, 24, 18, 0, 0);
    CHECK(op(CIUKI_TIME_SET_LOCAL, &q) == -EPERM && rtc_writes() == w);
    CHECK(op(CIUKI_TIME_SET_UTC, &q) == -EPERM && op(CIUKI_TIME_SET_ZONE, &q) == -EPERM);
    CHECK(!op(CIUKI_TIME_GET, &q) && !(q.flags & CIUKI_TIME_AUTHORITY));
    time_test_authority(true);
    /* Repeated hour: first occurrence (CEST). */
    q.local_seconds = civil(2026, 10, 25, 2, 30, 0);
    CHECK(!op(CIUKI_TIME_SET_LOCAL, &q) && now() == civil(2026, 10, 25, 0, 30, 0));
    CHECK(rtc_get() == civil(2026, 10, 25, 2, 30, 0) && q.rtc_bias_minutes == 120 && q.offset_minutes == 120);
    /* Into winter: the RTC bias follows the new date at once. */
    q.local_seconds = civil(2026, 12, 24, 18, 0, 0);
    uint32_t gen = q.generation;
    CHECK(!op(CIUKI_TIME_SET_LOCAL, &q) && now() == civil(2026, 12, 24, 17, 0, 0) && q.generation == gen + 1);
    CHECK(rtc_get() == civil(2026, 12, 24, 18, 0, 0) && q.rtc_bias_minutes == 60 && strstr(store, "rtc_bias_minutes=60\n"));
    CHECK(!(q.flags & CIUKI_TIME_ADJUSTED));
    /* Skipped hour reads as standard time. */
    q.local_seconds = civil(2026, 3, 29, 2, 30, 0);
    CHECK(!op(CIUKI_TIME_SET_LOCAL, &q) && now() == civil(2026, 3, 29, 1, 30, 0) && rtc_get() == civil(2026, 3, 29, 3, 30, 0));
    q.utc_seconds = civil(2026, 8, 1, 6, 0, 0);
    CHECK(!op(CIUKI_TIME_SET_UTC, &q) && now() == civil(2026, 8, 1, 6, 0, 0) && rtc_get() == civil(2026, 8, 1, 8, 0, 0));
    q.local_seconds = civil(1979, 12, 31, 23, 0, 0);
    CHECK(op(CIUKI_TIME_SET_LOCAL, &q) == -EINVAL && now() == civil(2026, 8, 1, 6, 0, 0));
    q.local_seconds = civil(2080, 1, 1, 0, 0, 0);
    CHECK(op(CIUKI_TIME_SET_LOCAL, &q) == -EINVAL);
    /* Zone change: New York; the RTC moves to New York time. */
    memset(&q, 0, sizeof(q));
    strcpy(q.zone, "America/New_York"); strcpy(q.rule, "EST5EDT,M3.2.0,M11.1.0"); q.flags = CIUKI_TIME_AUTO_DST;
    CHECK(!op(CIUKI_TIME_SET_ZONE, &q) && q.offset_minutes == -240 && now() == civil(2026, 8, 1, 6, 0, 0));
    CHECK(rtc_get() == civil(2026, 8, 1, 2, 0, 0) && strstr(store, "zone=America/New_York\n") && strstr(store, "offset_minutes=-300\n"));
    char env[96];
    CHECK(timezone_env(env, sizeof(env)) && !strcmp(env, "TZ=EST5EDT,M3.2.0,M11.1.0"));
    /* Rome without automatic adjustment: standard time all year. */
    strcpy(q.zone, "Europe/Rome"); strcpy(q.rule, ROME); q.flags = 0;
    CHECK(!op(CIUKI_TIME_SET_ZONE, &q) && q.offset_minutes == 60 && !(q.flags & CIUKI_TIME_AUTO_DST) && !q.next_change);
    CHECK(rtc_get() == civil(2026, 8, 1, 7, 0, 0) && timezone_env(env, sizeof(env)) && !strcmp(env, "TZ=CET-1"));
    CHECK(strstr(store, "auto_dst=0\n") && !strcmp(q.rule, ROME));
    /* Refusals leave everything unchanged. */
    w = rtc_writes(); unsigned sw = store_writes;
    static const char *const bad_rules[] = {"CET", "CET-1CEST,M3.5.0", "x"};
    for (unsigned i = 0; i < 3; i++) {
        strcpy(q.rule, bad_rules[i]); q.flags = CIUKI_TIME_AUTO_DST;
        CHECK(op(CIUKI_TIME_SET_ZONE, &q) == -EINVAL);
    }
    strcpy(q.rule, ROME); strcpy(q.zone, "Europe/Rome;"); CHECK(op(CIUKI_TIME_SET_ZONE, &q) == -EINVAL);
    strcpy(q.zone, "Europe/Rome"); q.flags = 64; CHECK(op(CIUKI_TIME_SET_ZONE, &q) == -EINVAL);
    memset(q.rule, 'A', sizeof(q.rule)); q.flags = 1; CHECK(op(CIUKI_TIME_SET_ZONE, &q) == -EINVAL);
    q.operation = 9; q.version = 1; q.size = sizeof(q); CHECK(timezone_call(client, &q) == -EINVAL);
    q.version = 2; q.operation = 0; CHECK(timezone_call(client, &q) == -EINVAL);
    CHECK(rtc_writes() == w && store_writes == sw);
    /* Syscall record through user memory. */
    struct ciuki_time_zone u = {.version = 1, .size = sizeof(u), .operation = CIUKI_TIME_GET};
    CHECK(!ua_write(client->memory, USER, &u, sizeof(u)));
    struct trap_frame tf = {.eax = CIUKI_SYS_TIME, .ebx = USER, .ecx = sizeof(u)};
    CHECK(time_syscall(&tf) == 0 && !ua_read(client->memory, &u, USER, sizeof(u)));
    CHECK(u.offset_minutes == 60 && u.utc_seconds == civil(2026, 8, 1, 6, 0, 0) && u.local_seconds == civil(2026, 8, 1, 7, 0, 0));
    tf.ecx = sizeof(u) - 1; CHECK(time_syscall(&tf) == -EINVAL);
    tf.ecx = sizeof(u); tf.ebx = 16; CHECK(time_syscall(&tf) == -EFAULT);
    puts("localtime set: authority refusals, SET_LOCAL on both change days and into winter, SET_UTC, range, zone change moves the RTC, auto-DST off, TZ env, malformed records, syscall copy PASS");
}

static int sntp_test_call(uint32_t op,struct ciuki_sntp *q)
{ q->version=1;q->size=sizeof(*q);q->operation=op;return sntp_call(client,q); }
static void test_sntp_control(void)
{
    /* Real FAT file, service codec, authority and asynchronous syscall path. */
    struct storage *st=storage_get();
    CHECK(!vfs_detach(&vfs,3));
    CHECK(!fat_mount(&volumes[1],&cache,&disk[1].dev,0,disk[1].dev.capacity,true));
    vfs_init(&st->vfs);CHECK(!vfs_attach(&st->vfs,2,&volumes[1]));
    machine_settings("");
    service=(struct task *)(uintptr_t)1;
    CHECK(!sntp_store_write("version=1\nenabled=1\nserver=pool.ntp.org\n",40));
    service_load();CHECK(loaded && !strcmp(transport_state.server,"pool.ntp.org"));
    time_test_authority(false);
    struct ciuki_sntp q={0};
    CHECK(!sntp_test_call(CIUKI_SNTP_GET,&q) && !(q.flags&CIUKI_SNTP_AUTHORITY));
    CHECK(sntp_test_call(CIUKI_SNTP_UPDATE,&q)==-EPERM);
    CHECK(sntp_test_call(CIUKI_SNTP_SET,&q)==-EPERM);
    time_test_authority(true);memset(&q,0,sizeof(q));q.flags=CIUKI_SNTP_ENABLED;strcpy(q.server,"time.windows.com");
    CHECK(!sntp_test_call(CIUKI_SNTP_SET,&q) && (q.flags&CIUKI_SNTP_PENDING));
    CHECK(!strcmp(transport_state.server,"pool.ntp.org"));
    CHECK(sntp_test_call(CIUKI_SNTP_UPDATE,&q)==-EBUSY);
    service_step();CHECK(!settings_pending && !strcmp(transport_state.server,"time.windows.com"));
    memset(transport_state.server,0,sizeof(transport_state.server));service_load();
    CHECK(!strcmp(transport_state.server,"time.windows.com"));
    transport_update_error=-ENETDOWN;CHECK(sntp_test_call(CIUKI_SNTP_UPDATE,&q)==-ENETDOWN);
    memset(&q,0,sizeof(q));memset(q.server,'x',sizeof(q.server));CHECK(sntp_test_call(CIUKI_SNTP_SET,&q)==-EINVAL);
    strcpy(q.server,"pool.ntp.org");q.flags=0x80000000;CHECK(sntp_test_call(CIUKI_SNTP_SET,&q)==-EINVAL);
    char text[161],name[128]={0};size_t bytes=0;bool on=true;
    CHECK(!sntp_store_read(text,sizeof(text),&bytes) && sntp_config_parse(text,bytes,name,&on) && on && !strcmp(name,"time.windows.com"));
    CHECK(!sntp_config_parse("version=1\nenabled=1\nserver=bad\nname\n",35,name,&on));
    memset(&q,0,sizeof(q));q.version=1;q.size=sizeof(q);q.operation=CIUKI_SNTP_GET;
    CHECK(!ua_write(client->memory,USER,&q,sizeof(q)));
    struct trap_frame tf={.ebx=USER,.ecx=sizeof(q)};
    CHECK(!time_syscall(&tf) && !ua_read(client->memory,&q,USER,sizeof(q)) && (q.flags&CIUKI_SNTP_AUTHORITY));
    tf.ebx=16;CHECK(time_syscall(&tf)==-EFAULT);
    service=0;
    CHECK(!vfs_detach(&st->vfs,2));vfs_destroy(&st->vfs);
    CHECK(!fat_mount(&volumes[1],&cache,&disk[1].dev,0,disk[1].dev.capacity,true));
    CHECK(!vfs_attach(&vfs,3,&volumes[1]));
    puts("PASS SNTP control: admin-only, nonblocking SET, busy/offline, hostname validation, real FAT atomic store and reboot persistence");
}

static void test_sntp_discipline(void)
{
    int64_t start = civil(2026,11,14,10,0,0);
    boot(60,start+3600,1);
    struct ciuki_timespec rt, mono, waits;
    g_ticks += 123;
    CHECK(!file_clock_now(CLOCK_REALTIME,client,&rt));
    CHECK(!file_clock_now(CLOCK_MONOTONIC,client,&mono));
    unsigned writes=rtc_writes();
    CHECK(!timezone_discipline(-250) && rtc_writes()==writes+1);
    CHECK(file_clock_realtime_wait(10000)==10005);
    CHECK(!file_clock_now(CLOCK_REALTIME,client,&waits) && waits.tv_sec==rt.tv_sec && waits.tv_nsec==rt.tv_nsec);
    g_ticks += 2000;
    CHECK(!file_clock_now(CLOCK_REALTIME,client,&rt) && rt.tv_sec==start+2 && rt.tv_nsec==122000000);
    CHECK(!proc_clock_now(CLOCK_REALTIME,&waits) && waits.tv_sec==rt.tv_sec && waits.tv_nsec==rt.tv_nsec);
    g_ticks += 498000;
    CHECK(!file_clock_now(CLOCK_REALTIME,client,&rt) && rt.tv_sec==start+499 && rt.tv_nsec==873000000);
    CHECK(!file_clock_now(CLOCK_MONOTONIC,client,&waits) && waits.tv_sec==mono.tv_sec+500 && waits.tv_nsec==mono.tv_nsec);
    CHECK(!timezone_discipline(120123));
    CHECK(!file_clock_now(CLOCK_REALTIME,client,&rt) && rt.tv_sec==start+619 && rt.tv_nsec==996000000);
    CHECK(rtc_get()+setup_rtc_hundredths/100==start+619+3600);
    uint32_t generation=file_clock_generation(); /* fx-ndis round 11: slews do not step the clock */
    CHECK(!timezone_discipline(1000) && file_clock_generation()==generation);
    g_ticks+=2000000;
    CHECK(!file_clock_now(CLOCK_REALTIME,client,&rt) && rt.tv_sec==start+2620 && rt.tv_nsec==996000000);
    file_clock_set_utc(start);
    CHECK(file_clock_generation()==generation+1);
    CHECK(!file_clock_now(CLOCK_REALTIME,client,&rt) && rt.tv_sec==start && !rt.tv_nsec);
    store_error=-EIO;
    CHECK(timezone_discipline(60000)==-EIO && now()==start);
    store_error=0;
    transport_has_sample=true;transport_offset=-60000;service_step();
    CHECK(transport_state.result==CIUKI_SNTP_STEP && !transport_state.error && now()==start-60);
    CHECK(file_clock_generation()==generation+2); /* an SNTP step is a set: \Callback\SetSystemTime */
    file_clock_set_utc(start);
    CHECK(timezone_discipline(-start*1000)==-EINVAL && now()==start);
    puts("PASS SNTP discipline: negative/positive 500ppm slew, millisecond steps, shared realtime deadlines, monotonic unchanged, local RTC and persistence failure");
}

static void test_sync_conventions(void)
{
    /* A real service sample across each DST boundary, in each RTC mode.
     * Confirm the persisted bias by reseeding from the written RTC. */
    const int64_t before[] = {civil(2026, 3, 29, 0, 59, 58), civil(2026, 10, 25, 0, 59, 58)};
    const int bias[] = {60, 120}, after_bias[] = {120, 60};
    for (int local = 0; local <= 1; local++) for (unsigned i = 0; i < 2; i++) {
        boot(bias[i], before[i] + (local ? bias[i]*60 : 0), local);
        uint64_t tick = g_ticks;
        transport_has_sample = true; transport_offset = 4000; service_step();
        CHECK(transport_state.result == CIUKI_SNTP_STEP && !transport_state.error);
        CHECK(now() == before[i] + 4 && g_ticks == tick);
        CHECK(rtc_get() == before[i] + 4 + (local ? after_bias[i]*60 : 0));
        struct ciuki_time_zone q = {0};
        unsigned writes = rtc_writes();
        CHECK(!op(CIUKI_TIME_GET, &q) && q.offset_minutes == after_bias[i]);
        CHECK(q.rtc_bias_minutes == (local ? after_bias[i] : 0) && rtc_writes() == writes);
        timezone_reset(); file_clock_start(42, true);
        CHECK(now() == before[i] + 4 && !op(CIUKI_TIME_GET, &q));
        CHECK(q.local_seconds == before[i] + 4 + after_bias[i]*60 && rtc_writes() == writes);
        CHECK(!!(q.flags & CIUKI_TIME_RTC_LOCAL) == local);
        /* Control Panel's SET_ZONE operation applies immediately without
         * moving UTC, and its half-hour offset survives the next boot. */
        time_test_authority(true);
        q = (struct ciuki_time_zone){0};
        strcpy(q.zone, "Asia/Kolkata"); strcpy(q.rule, "IST-5:30");
        CHECK(!op(CIUKI_TIME_SET_ZONE, &q) && q.utc_seconds == before[i] + 4);
        CHECK(q.local_seconds == before[i] + 4 + 19800);
        CHECK(rtc_get() == before[i] + 4 + (local ? 19800 : 0));
        timezone_reset(); file_clock_start(42, true);
        CHECK(!op(CIUKI_TIME_GET, &q) && !strcmp(q.zone, "Asia/Kolkata"));
        CHECK(q.utc_seconds == before[i] + 4 && q.local_seconds == before[i] + 4 + 19800);
        CHECK(q.rtc_bias_minutes == (local ? 330 : 0));
        time_test_authority(false);
    }
    puts("PASS clocktz: SNTP across both DST changes, local/UTC RTC write and reboot, instant zone change and persistence");
}

static void test_fat(void)
{
    time_test_authority(true); /* Creating files at the volume root needs admin. */
    struct ciuki_time_zone q = {0};
    boot(120, civil(2026, 7, 1, 12, 0, 0), 1);
    int fd = file_open(client, "/summer.txt", O_CREAT | O_EXCL | O_RDWR, 0666); CHECK(fd >= 0);
    CHECK(io(fd, "s", 1, true, true, 0) == 1);
    struct px_node *summer = file_fd(client, fd)->node;
    CHECK((summer->entry.times.write_time >> 11) == 12 && (summer->entry.times.write_date & 31) == 1);
    CHECK((summer->entry.times.create_time >> 11) == 12);
    struct ciuki_stat st; CHECK(!locked_stat(summer, &st) && st.st_mtim.tv_sec == civil(2026, 7, 1, 10, 0, 0));
    CHECK(!file_close(client, fd));
    time_test_authority(true);
    q.local_seconds = civil(2026, 12, 1, 9, 0, 0);
    CHECK(!op(CIUKI_TIME_SET_LOCAL, &q));
    fd = file_open(client, "/winter.txt", O_CREAT | O_EXCL | O_RDWR, 0666); CHECK(fd >= 0);
    CHECK(io(fd, "w", 1, true, true, 0) == 1);
    struct px_node *winter = file_fd(client, fd)->node;
    CHECK((winter->entry.times.write_time >> 11) == 9 && ((winter->entry.times.write_date >> 5) & 15) == 12);
    CHECK(!locked_stat(winter, &st) && st.st_mtim.tv_sec == civil(2026, 12, 1, 8, 0, 0));
    /* The summer stamp keeps its wall-clock value in winter (FAT local). */
    fd = file_open(client, "/summer.txt", O_RDONLY, 0); CHECK(fd >= 0);
    CHECK(!locked_stat(file_fd(client, fd)->node, &st) && st.st_mtim.tv_sec == civil(2026, 7, 1, 10, 0, 0));
    /* G6 inverse: writing a summer stamp in winter uses the summer rule. */
    uint16_t date, time; int64_t utc;
    CHECK(clock_utc_fat(civil(2026,7,1,10,0,2), &date, &time) && (time>>11)==12);
    CHECK(clock_fat_utc(date,time,&utc) && utc==civil(2026,7,1,10,0,2));
    CHECK(clock_utc_fat(civil(2026,12,1,8,0,2), &date, &time) && (time>>11)==9);
    CHECK(clock_fat_utc(date,time,&utc) && utc==civil(2026,12,1,8,0,2));
    CHECK(!clock_utc_fat(INT64_MIN,&date,&time) && !clock_utc_fat(INT64_MAX,&date,&time));
    /* POSIX rules may carry seconds as well as minutes. Creation's odd
     * second belongs to the local stamp, not the UTC input. */
    strcpy(q.zone,"Etc/Custom"); strcpy(q.rule,"XST-0:00:01"); q.flags=0;
    CHECK(!op(CIUKI_TIME_SET_ZONE,&q));
    struct ciuki_file_info created={.created=civil(2026,7,1,10,0,2),.created_ms=500},result;
    CHECK(!info_set("/summer.txt",CIUKI_FILE_INFO_CREATED,created));
    CHECK(!info_get("/summer.txt",&result) && result.created==created.created && result.created_ms==500);
    all_closed();
    CHECK(!remove_path_native("/summer.txt", false) && !remove_path_native("/winter.txt", false));
    fs_set_timestamp_clock(0); fs_set_calendar_clock(0);
    puts("localtime FAT: stamps in local time (CEST and CET), stat in UTC through the stamp's own rule PASS");
}

/* fx-e500boot: the trial disk in a Compaq Armada E500 (2026-12-04). With an
 * invalid RTC sample the boot never loaded clock.cfg; the first path lookup
 * converted a FAT stamp under the namespace lock, read the store there and
 * waited for the namespace it held ("[sched] donation_cycle waiter=8
 * owner=8", storage writer stalled, no desktop). The zone is loaded at boot
 * whatever the RTC says, and no conversion ever reads the store. */
static bool invalid_rtc(uint16_t *date, uint16_t *time, uint8_t *tenths)
{ (void)date; (void)time; (void)tenths; return false; }
static void test_invalid_rtc(void)
{
    time_test_authority(true);
    boot(60, civil(2026, 12, 4, 21, 15, 0), 1);
    int fd = file_open(client, "/e500.txt", O_CREAT | O_EXCL | O_RDWR, 0666); CHECK(fd >= 0);
    CHECK(io(fd, "e", 1, true, true, 0) == 1 && !file_close(client, fd));
    /* The next start: same disk and clock.cfg, an RTC that gives no sample. */
    timezone_reset(); fs_set_timestamp_clock(0); fs_set_calendar_clock(invalid_rtc);
    store_reads = store_reads_locked = 0;
    /* Before the load a conversion answers UTC and leaves the store alone. */
    CHECK(!timezone_offset_at(civil(2026, 12, 4, 20, 15, 0)) && !store_reads);
    char env[64]; CHECK(timezone_env(env, sizeof(env)) && !strcmp(env, "TZ=UTC0") && !store_reads);
    g_ticks = 9000; file_clock_start(42, true);
    struct clock_seed seed; file_clock_snapshot(&seed);
    CHECK(!seed.source && !seed.valid && seed.utc == 42);
    CHECK(store_reads == 1 && !store_reads_locked);
    /* The lookup and the stat convert the stamp under the namespace lock. */
    fd = file_open(client, "/e500.txt", O_RDONLY, 0); CHECK(fd >= 0);
    struct ciuki_stat st; CHECK(!locked_stat(file_fd(client, fd)->node, &st));
    CHECK(store_reads == 1 && !store_reads_locked);
    CHECK(st.st_mtim.tv_sec == civil(2026, 12, 4, 20, 15, 0));       /* Rome, from clock.cfg */
    CHECK(timezone_env(env, sizeof(env)) && !strcmp(env, "TZ=" ROME));
    struct ciuki_time_zone q = {0};
    CHECK(!op(CIUKI_TIME_GET, &q) && !strcmp(q.zone, "Europe/Rome") && store_reads == 1 && !store_reads_locked);
    CHECK(!file_close(client, fd));
    all_closed();
    CHECK(!remove_path_native("/e500.txt", false));
    fs_set_timestamp_clock(0); fs_set_calendar_clock(0);
    time_test_authority(false);
    puts("localtime invalid RTC: clock.cfg loaded at boot, no store read under the namespace lock PASS");
}

#ifndef CIUKI_LOCALTIME_HOST_MAIN
#define CIUKI_LOCALTIME_HOST_MAIN main
#endif
int CIUKI_LOCALTIME_HOST_MAIN(int argc, char **argv)
{
    setvbuf(stdout,NULL,_IOLBF,0);
    CHECK(argc == 4);
    FILE *defaults = fopen(argv[3], "rb"); CHECK(defaults);
    size_t defaults_n = fread(fresh_settings, 1, sizeof(fresh_settings) - 1, defaults);
    CHECK(defaults_n && defaults_n < sizeof(fresh_settings) - 1 && !ferror(defaults));
    CHECK(!fclose(defaults)); fresh_settings[defaults_n] = 0;
    ram = calloc(HOST_PAGES, PAGE_SIZE); CHECK(ram);
    controller.state = T_RUNNING; g_current = &controller; proc_init();
    CHECK(!fake_open(&disk[0], argv[1]) && !fake_open(&disk[1], argv[2]));
    CHECK(!cache_init(&cache, 0)); vfs_init(&vfs);
    for (unsigned i = 0; i < 2; i++) { CHECK(!fat_mount(&volumes[i], &cache, &disk[i].dev, 0, disk[i].dev.capacity, true)); CHECK(!vfs_attach(&vfs, i + 2, &volumes[i])); }
    CHECK(!files_attach(&vfs, &space));
    client_thread = make_process(proc_supervisor(), &client); g_current = client_thread->task; g_current->state = T_RUNNING;
    client->cwd = space->root; px_retain(client->cwd); client->cwd_retain = px_retain; client->cwd_release = px_release;
    time_test_authority(false);
    test_default_migration(); test_boot_and_dst(); test_set(); test_sntp_control(); test_sntp_discipline(); test_sync_conventions(); test_fat(); test_invalid_rtc();
    all_closed(); stop_collect(client);
    for (unsigned i = 0; i < 2; i++) CHECK(!vfs_detach(&vfs, i + 2));
    vfs_destroy(&vfs); cache_destroy(&cache);
    for (unsigned i = 0; i < 2; i++) { fake_reset(&disk[i]); fake_close(&disk[i]); }
    printf("PASS localtime: checks=%u\n", checks);
    free(ram); return 0;
}
