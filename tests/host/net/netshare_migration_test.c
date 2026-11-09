/* SPDX-License-Identifier: MIT
 * fx-netnbhd: a v1 sharing.cfg whose migration fails is not retried at every
 * 2 s reload. The real ns_load/ns_save (apps/netshare/config.c) and the real
 * password list (secrets.c) run; only the clock is simulated and the lock
 * directory creations are counted (one per migration attempt).
 *
 * The migration fails as it does for a session that cannot write the
 * password list of a password-protected share (no security directory). The
 * daemon reloads every 2 s for 600 s: the code before fx-netnbhd makes 301
 * attempts (lock directory, owner file, unlink, rmdir each) and logs nothing;
 * now the attempts follow the 30 s doubling backoff (0, 30, 90, 210, 450 s)
 * and one record is logged. A changed file is retried at once, and the
 * migration succeeds once the password list is writable. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../../../apps/netshare/share.h"

static uint64_t sim_ms;
static unsigned locks;
static int fixture_clock_gettime(clockid_t clock, struct timespec *t)
{ (void)clock; t->tv_sec = (time_t)(sim_ms / 1000); t->tv_nsec = (long)(sim_ms % 1000) * 1000000L; return 0; }
static int fixture_mkdir(const char *path, mode_t mode)
{ size_t n = strlen(path); if (n > 5 && !strcmp(path + n - 5, ".lock")) locks++; return mkdir(path, mode); }
#define clock_gettime fixture_clock_gettime
#define mkdir fixture_mkdir
#include "../../../apps/netshare/config.c"
#undef clock_gettime
#undef mkdir

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
/* A pre-integration v1 record (9788 bytes: no owner and WINS fields),
 * replaced by rename as an editor or Setup would. */
static void write_v1(const char *path, const char *comment)
{
    struct ns_config c; ns_defaults(&c); strcpy(c.comment, comment);
    struct ns_share *s = &c.shares[0]; s->present = 1; s->access = NS_PASSWORD; strcpy(s->name, "GAMES"); strcpy(s->path, "/Games");
    ns_lm_hash("lan", s->full_hash); s->full_set = 1; assert(ns_config_valid(&c));
    uint8_t *old = malloc(9788); assert(old);
    memcpy(old, &c, 12); put32(old + 4, 1); memcpy(old + 12, (const uint8_t *)&c + 24, 9788 - 12);
    char temp[NS_PATH + 8]; snprintf(temp, sizeof(temp), "%s.new", path);
    FILE *f = fopen(temp, "wb"); assert(f && fwrite(old, 1, 9788, f) == 9788 && !fclose(f)); free(old);
    assert(!rename(temp, path));
}
static unsigned logged(const char *log)
{
    fflush(stderr); FILE *f = fopen(log, "r"); assert(f); char line[1024]; unsigned n = 0;
    while (fgets(line, sizeof(line), f)) n += strstr(line, "[netshare]") && strstr(line, "not migrated") ? 1u : 0u;
    fclose(f); return n;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    assert(argc == 2);
    char path[NS_PATH], log[NS_PATH], security[NS_PATH];
    snprintf(path, sizeof(path), "%s/sharing.cfg", argv[1]);
    snprintf(log, sizeof(log), "%s/stderr.log", argv[1]);
    snprintf(security, sizeof(security), "%s/profile", argv[1]);
    assert(freopen(log, "w", stderr));
    assert(!unsetenv("NS_TEST_SECURITY"));      /* the password list cannot be written */
    write_v1(path, "first");

    struct ns_config c; unsigned attempts_at[6] = {0};
    for (sim_ms = 1000; sim_ms <= 601000; sim_ms += 2000) {
        errno = 0; assert(ns_load(path, &c) == -1 && errno == EACCES);
        /* A refused record is never served: defaults only. */
        assert(c.version == 2 && !c.shares[0].present && !strcmp(c.workgroup, "WORKGROUP"));
        for (unsigned k = 0; k < 6; k++) if (sim_ms <= 1000 + k * 120000u) attempts_at[k] = locks;
    }
    printf("600 s of 2 s reloads: %u migration attempts (one per reload before fx-netnbhd: 301), %u log record(s)\n", locks, logged(log));
    assert(locks == 5 && "attempts at 0, 30, 90, 210 and 450 s");
    assert(logged(log) == 1);
    assert(attempts_at[1] == 3 && attempts_at[5] == 5);
    struct stat st; assert(!stat(path, &st) && st.st_size == 9788);   /* unchanged v1 */

    /* A changed file is retried at once and logged once more. */
    write_v1(path, "second"); unsigned before = locks;
    assert(ns_load(path, &c) == -1 && errno == EACCES && locks == before + 1 && logged(log) == 2);
    sim_ms += 2000; assert(ns_load(path, &c) == -1 && locks == before + 1);

    /* Writable password list: the change-triggered retry migrates it. */
    assert(!mkdir(security, 0700) && !setenv("NS_TEST_SECURITY", security, 1));
    write_v1(path, "third");
    assert(!ns_load(path, &c) && c.version == 2 && c.shares[0].present && c.shares[0].full_set && !strcmp(c.comment, "third"));
    assert(!stat(path, &st) && st.st_size == sizeof(struct ns_config));
    before = locks; sim_ms += 2000; assert(!ns_load(path, &c) && locks == before);   /* v2 now: no migration */
    printf("changed file: retried at once; writable password list: migrated, then no further attempts\n");
    printf("PASS netshare migration: a failed v1 migration is retried on change or with a bounded backoff, logged once\n");
    return 0;
}
