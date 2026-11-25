#include "../boot_buffers_fixture.h"
/* H07 sec-sysvc2: Registry Checker in the production SYSTEM registry broker
 * (apps/registry/broker.c, checker.c) driven through the production client
 * (apps/sysrecovery/regcheck.c, built with RC_REMOTE_TEST so root "" is a
 * broker request). argv[1] is an empty directory standing for C:. Peers:
 * an administrator, a standard user, Guest, the interim administrator session
 * (no committed profile) and SYSTEM. The broker's engine works on the real
 * files of the fixture; only the kernel binding (peer identities, the start
 * status and the clock) is a fake. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../../../apps/registry/broker.h"
#include "../../../apps/registry/checker.h"
#include "../../../apps/sysrecovery/recovery.h"
#include "../../../sdk/libreg/internal.h"
#include "../../../sdk/libreg/transport.h"

static unsigned failures, checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)
static const char *root;

/* ---- the kernel binding ---- */
enum { ADMIN, STANDARD, GUEST, INTERIM, SYSTEM, PEERS };
static const char *const peer_name[PEERS] = { "administrator", "standard user", "Guest", "interim session", "SYSTEM" };
static struct rb_identity peers[PEERS];
static int live[PEERS] = { 1, 1, 1, 1, 1 };
static int role(void *p) { (void)p; return 0; }
static int inspect(void *p, uintptr_t lease, struct rb_identity *out)
{ (void)p; if (!lease || lease > PEERS || !live[lease - 1]) return -ESRCH; *out = peers[lease - 1]; return 0; }
static int retain(void *p, uintptr_t lease) { (void)p; return !lease || lease > PEERS || !live[lease - 1] ? -ESRCH : 0; }
static void release(void *p, uintptr_t lease) { (void)p; (void)lease; }
static int storage_read(void *p, unsigned root_id, char **out, size_t *n) { (void)p; (void)root_id; (void)out; (void)n; return -EACCES; }
static int storage_write(void *p, unsigned root_id, const char *v, size_t n, uint64_t g) { (void)p; (void)root_id; (void)v; (void)n; (void)g; return -EACCES; }
static struct rb_broker broker;
static unsigned slot[PEERS];
static int client = ADMIN;
static void pause_ms(unsigned ms) { struct timespec t = { 0, (long)ms * 1000000L }; nanosleep(&t, NULL); }
/* fx-w32fix round 3: the service loop's part (apps/registry/server.c
 * resume_parked): a request parked behind the backup job (-EINPROGRESS) is
 * answered once rb_parked_next names its link. */
static int settle(unsigned link, int e, void *out, size_t cap, size_t *used)
{
    for (unsigned waited = 0; e == -EINPROGRESS && waited < 30000;) {
        int next = rb_parked_next(&broker);
        if (next < 0) { pause_ms(1); waited++; continue; }
        CHECK((unsigned)next == link);
        if ((unsigned)next != link) return -EIO;
        e = rb_resume(&broker, link, out, cap, used);
    }
    return e;
}
/* The client's transport (sdk/libreg/transport.h) reaches the broker on the
 * slot of the current peer. */
static unsigned checker_connections,checker_closes;
void reg_remote_close(struct reg_remote *r)
{ if(r->fd>=0){rb_disconnect(&broker,(unsigned)r->fd);checker_closes++;}r->fd=-1; }
int reg_registry_rpc(struct reg_remote *r, unsigned op, const void *in, size_t n, void *out, size_t cap, size_t *used)
{
    /* Every operation must start with a fresh authenticated link. A cached
     * startup lease would fail here before the later self-test backup. */
    CHECK(r->fd==-1);
    unsigned fresh=0;int e=rb_connect(&broker,(uintptr_t)client+1,&fresh);
    if(e)return reg_fail(-e);
    r->fd=(int)fresh;checker_connections++;
    e = rb_exchange(&broker, fresh, op, in, n, out, cap, used);
    e = settle(fresh, e, out, cap, used);
    return e ? reg_fail(-e) : 0;
}
struct rt *reg_hardware(uint64_t previous) { (void)previous; reg_fail(EROFS); return NULL; }
static int started = 1;
static int64_t clock_now = 1700000000; static int clock_offset;
static unsigned log_lines;
static int start_status(void *p) { (void)p; return started; }
static int64_t now(void *p, int *offset) { (void)p; *offset = clock_offset; return clock_now; }
static void log_line(void *p, const char *line) { (void)p; log_lines++; printf("%s\n", line); }
static struct rb_checker checker = { .started = start_status, .now = now, .log = log_line };

/* ---- the fixture drive ---- */
static void path_of(char *out, const char *p) { snprintf(out, 600, "%s%s", root, p); }
static void put(const char *p, const char *text)
{
    char f[600]; path_of(f, p);
    FILE *o = fopen(f, "wb"); CHECK(o); if (!o) return;
    fputs(text, o); fclose(o);
}
static char *get(const char *p)
{
    char f[600]; path_of(f, p);
    FILE *i = fopen(f, "rb"); if (!i) return NULL;
    static char buf[65536]; size_t n = fread(buf, 1, sizeof(buf) - 1, i); buf[n] = 0; fclose(i);
    return buf;
}
static int exists(const char *p) { char f[600]; struct stat st; path_of(f, p); return !stat(f, &st); }
static uint32_t crc(const uint8_t *p, size_t n)
{
    uint32_t c = ~0u;
    for (size_t i = 0; i < n; i++) { c ^= p[i]; for (unsigned k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & -(c & 1)); }
    return ~c;
}
/* A committed Win32 machine hive slot (apps/w32srv/storage.c CRG1). */
static size_t slot_bytes(uint8_t *b, uint32_t sequence, const char *text)
{
    size_t n = strlen(text); memset(b, 0, 40);
    memcpy(b, "CRG1", 4); rb_put32(b + 4, 1); rb_put32(b + 12, sequence); rb_put32(b + 20, (uint32_t)n);
    memcpy(b + 40, text, n); rb_put32(b + 24, crc(b + 40, n)); rb_put32(b + 28, crc(b, 28)); rb_put32(b + 32, 0x43524731u);
    return 40 + n;
}
static void put_slot(const char *p, uint32_t sequence, const char *text)
{
    uint8_t b[256]; size_t n = slot_bytes(b, sequence, text); char f[600]; path_of(f, p);
    FILE *o = fopen(f, "wb"); CHECK(o); if (!o) return;
    CHECK(fwrite(b, 1, n, o) == n); fclose(o);
}
static int slot_is(const char *p, uint32_t sequence, const char *text)
{
    uint8_t want[256], got[300]; size_t n = slot_bytes(want, sequence, text); char f[600]; path_of(f, p);
    FILE *i = fopen(f, "rb"); if (!i) return 0;
    size_t k = fread(got, 1, sizeof(got), i); fclose(i);
    return k == n && !memcmp(got, want, n);
}
static void dir(const char *p) { char f[600]; path_of(f, p); mkdir(f, 0755); }
static unsigned backups(void)
{
    unsigned n = 0; char f[600];
    for (unsigned i = 0; i < 100; i++) { snprintf(f, sizeof(f), "/System/SysBckup/RB%03u.CRB", i); n += exists(f); }
    return n;
}
static void tree(void)
{
    dir("/System"); dir("/System/Security"); dir("/System/Security/Registry"); dir(RC_MACHINE);
    dir("/system"); dir("/system/settings");
    put(RC_MACHINE "/System.reg", "; ciuki-registry generation=3\n[System\\Version]\nname = \"CiukiOS\"\n");
    put(RC_MACHINE "/Programs.reg", "; ciuki-registry generation=1\n[Programs\\Notepad]\nfont = \"Courier\"\n");
    put_slot(RC_MACHINE "/SYSTEM.CRG.0", 4, "[HKLM]\nhive\n");
    put("/system/BOOT.CFG", "safe=0 serial=1\n");
    put("/system/HWPROF.CFG", "0:name=Original Configuration\n");
    put("/system/settings/performance.cfg", "version=1\nrole=0\n");
}
static int request(int who, unsigned op, const void *tail, size_t tail_bytes, uint8_t *out, size_t cap, size_t *used)
{
    uint8_t in[32 + 64]; memset(in, 0, sizeof(in)); rb_put32(in, 1);
    if (tail_bytes) memcpy(in + 32, tail, tail_bytes);
    size_t got = 0;
    int e = rb_exchange(&broker, slot[who], op, in, 32 + tail_bytes, out, cap, &got);
    if (used) *used = got;
    return e;
}

static void test_administrator_only(void)
{
    struct rc_backup list[8], made;
    unsigned restored = 0; char from[16];
    /* Listing, backups, restores and repairs: administrators (the interim
     * session is one) and SYSTEM; never a standard user or Guest. */
    for (int who = 0; who < PEERS; who++) {
        client = who; int admin = who == ADMIN || who == INTERIM || who == SYSTEM;
        int n = rc_list("", list, 8);
        CHECK(admin ? n >= 0 : n == -EPERM);
        CHECK(admin || rc_backup("", "user", 0, true, &made) == -EPERM);
        CHECK(admin || rc_restore("", "RB000.CRB") == -EPERM);
        CHECK(admin || rc_autorestore("", &restored, from) == -EPERM);
        if (!admin) printf("H07 checker %s: LIST/BACKUP/RESTORE/FIX EPERM\n", peer_name[who]);
    }
    CHECK(!backups());
    puts("H07 sec-sysvc2 checker: Registry Checker's list, backup, restore and repair are refused to standard users and Guest (EPERM) PASS");
}

static void test_daily_job(void)
{
    int made = 0; struct rc_backup list[8];
    /* The daily backup is a SYSTEM job: a Guest's desktop asks, the broker
     * makes it by its own clock (the request carries no time). */
    const int64_t day = 1700006400;                                              /* 00:00 UTC */
    client = GUEST; clock_now = day + 10 * 3600; clock_offset = 0;
    CHECK(!rc_daily("", 5, 999, &made) && made == 1 && backups() == 1);
    client = STANDARD; clock_now = day + 20 * 3600;
    CHECK(!rc_daily("", 0, 0, &made) && made == 0);                             /* once a local day */
    client = INTERIM; CHECK(!rc_daily("", 0, 0, &made) && made == 0);
    client = SYSTEM; CHECK(!rc_daily("", 0, 0, &made) && made == 0);
    clock_now = day + 86400 + 10 * 3600; client = STANDARD;
    CHECK(!rc_daily("", 0, 0, &made) && made == 1 && backups() == 2);
    client = ADMIN; CHECK(rc_list("", list, 8) == 2 && !strcmp(list[0].comment, "Daily backup") && list[0].started &&
                          list[0].created == clock_now && list[0].files == 6 && list[0].valid);
    /* The local day is the broker's: at 23:00 UTC it is the same day in UTC,
     * the next one at UTC+2. */
    clock_now = day + 86400 + 23 * 3600; clock_offset = 0; client = GUEST;
    CHECK(!rc_daily("", 0, 0, &made) && made == 0);
    clock_offset = 120; CHECK(!rc_daily("", 0, 0, &made) && made == 1 && backups() == 3);
    puts("H07 sec-sysvc2 checker: the daily backup is the broker's SYSTEM job for Guest, standard user, interim and SYSTEM requests, once per local day by the broker's clock PASS");
}

static void test_backup_and_restore(void)
{
    struct rc_backup made, list[8];
    client = ADMIN; started = 0; clock_now += 60;
    CHECK(!rc_backup("", "Before the game", 0, true, &made) && !made.started && made.files == 6 && made.created == clock_now);
    CHECK(rc_list("", list, 8) == 4 && !strcmp(list[0].name, made.name) && !strcmp(list[0].comment, "Before the game"));
    started = 1;
    /* The comment is checked by the broker: printable, terminated. */
    uint8_t out[256]; char tail[RC_COMMENT]; memset(tail, 'a', sizeof(tail));
    CHECK(request(ADMIN, RB_CHECKER_BACKUP, tail, sizeof(tail), out, sizeof(out), NULL) == -EINVAL);
    memset(tail, 0, sizeof(tail)); tail[0] = 7; CHECK(request(ADMIN, RB_CHECKER_BACKUP, tail, sizeof(tail), out, sizeof(out), NULL) == -EINVAL);
    CHECK(backups() == 4);
    /* A restore is recorded for the next start; nothing changes now. */
    put("/system/BOOT.CFG", "safe=1\n");
    put(RC_MACHINE "/System.reg", "; ciuki-registry generation=9\n[System\\Version]\nname = \"Changed\"\n");
    put_slot(RC_MACHINE "/SYSTEM.CRG.1", 8, "[HKLM]\nnewer\n");             /* would win at the next load */
    client = GUEST; CHECK(rc_restore("", made.name) == -EPERM && !exists("/System/SysBckup/RESTORE.PND"));
    client = ADMIN;
    CHECK(rc_restore("", "../RB000.CRB") == -EINVAL && rc_restore("", "RB077.CRB") == -ENOENT);
    char name[16]; memset(name, 'x', sizeof(name));
    CHECK(request(ADMIN, RB_CHECKER_RESTORE, name, sizeof(name), out, sizeof(out), NULL) == -EINVAL);
    CHECK(!rc_restore("", made.name) && exists("/System/SysBckup/RESTORE.PND"));
    CHECK(!strcmp(get("/system/BOOT.CFG"), "safe=1\n") && strstr(get(RC_MACHINE "/System.reg"), "Changed"));
    struct rc_status st;
    client = GUEST; CHECK(!rc_status("", &st) && !strcmp(st.pending, made.name) && !st.applied[0] && !st.damaged);
    /* The broker's next start applies it before anything is loaded. */
    rb_checker_boot(&checker);
    CHECK(!strcmp(checker.applied, made.name) && !checker.restored && !checker.boot_error);
    CHECK(!strcmp(get("/system/BOOT.CFG"), "safe=0 serial=1\n") && strstr(get(RC_MACHINE "/System.reg"), "CiukiOS"));
    CHECK(slot_is(RC_MACHINE "/SYSTEM.CRG.0", 4, "[HKLM]\nhive\n") && !exists(RC_MACHINE "/SYSTEM.CRG.1"));
    CHECK(!strcmp(get("/system/HWPROF.CFG"), "0:name=Original Configuration\n"));
    client = STANDARD; CHECK(!rc_status("", &st) && !strcmp(st.applied, made.name) && !st.pending[0]);
    /* The restored root's generation passed the replaced one (9). */
    char *text = NULL; size_t n = 0; char p[600]; path_of(p, RC_MACHINE "/System.reg");
    CHECK(!reg_file_read(p, &text, &n)); struct rt *t = text ? reg_parse("System", text, n) : NULL;
    CHECK(t && t->generation == 10); reg_tree_free(t); free(text);
    rb_checker_boot(&checker); CHECK(!checker.applied[0]);                     /* once */
    puts("H07 sec-sysvc2 checker: administrator backup (broker's started flag, checked comment), restore recorded for the next start and applied by the broker before loading (roots at a higher generation, hive slots, BOOT.CFG, HWPROF.CFG), once PASS");
}

static void test_damaged_roots(void)
{
    struct rc_status st; unsigned restored = 0; char from[16];
    struct rc_backup list[8];
    client = ADMIN; CHECK(rc_list("", list, 8) >= 1);
    /* A damaged root at the start: restored from the newest good backup,
     * reported to every session's desktop through STATUS. */
    put(RC_MACHINE "/System.reg", "[System\\Version\nbroken");
    client = GUEST; CHECK(!rc_status("", &st) && st.damaged == 1);
    unsigned damaged = 0; CHECK(!rc_scan("", &damaged) && damaged == 1);
    rb_checker_boot(&checker);
    CHECK(checker.restored == 1 && !strcmp(checker.from, list[0].name));
    client = STANDARD; CHECK(!rc_status("", &st) && !st.damaged && st.restored == 1 && !strcmp(st.from, list[0].name));
    CHECK(exists(RC_MACHINE "/System.reg.bad") && strstr(get(RC_MACHINE "/System.reg"), "CiukiOS"));
    /* SCANREG /FIX: administrators and SYSTEM, at once. */
    put(RC_MACHINE "/Programs.reg", "\x01 not a registry");
    client = GUEST; CHECK(rc_autorestore("", &restored, from) == -EPERM);
    client = SYSTEM; CHECK(!rc_autorestore("", &restored, from) && restored == 2 && !strcmp(from, list[0].name));
    CHECK(strstr(get(RC_MACHINE "/Programs.reg"), "Courier"));
    /* A Win32 machine hive without a valid slot would stop the broker's
     * loader: it is restored at the broker's start, never under a running one. */
    put(RC_MACHINE "/SYSTEM.CRG.0", "damaged"); put(RC_MACHINE "/SYSTEM.CRG.1", "damaged too");
    client = SYSTEM; CHECK(!rc_autorestore("", &restored, from) && !restored && !strcmp(get(RC_MACHINE "/SYSTEM.CRG.0"), "damaged"));
    rb_checker_boot(&checker);
    CHECK(checker.restored == RC_HIVE && !strcmp(checker.from, list[0].name) && !checker.boot_error);
    CHECK(slot_is(RC_MACHINE "/SYSTEM.CRG.0", 4, "[HKLM]\nhive\n") && !exists(RC_MACHINE "/SYSTEM.CRG.1") && exists(RC_MACHINE "/SYSTEM.CRG.1.bad"));
    client = GUEST; CHECK(!rc_status("", &st) && st.restored == RC_HIVE);
    puts("H07 sec-sysvc2 checker: a damaged root is restored by the broker at its start and reported to every session (STATUS); SCANREG /FIX for administrators and SYSTEM only; a Win32 machine hive without a valid slot is restored at the broker's start only PASS");
}

static void test_wire(void)
{
    uint8_t out[RB_BODY_MAX]; size_t used = 0;
    uint8_t in[32]; memset(in, 0, sizeof(in));
    rb_put32(in, 2); CHECK(rb_exchange(&broker, slot[ADMIN], RB_CHECKER_LIST, in, 32, out, sizeof(out), &used) == -EINVAL);
    rb_put32(in, 1); in[20] = 1; CHECK(rb_exchange(&broker, slot[ADMIN], RB_CHECKER_LIST, in, 32, out, sizeof(out), &used) == -EINVAL);
    in[20] = 0; CHECK(rb_exchange(&broker, slot[ADMIN], RB_CHECKER_LIST, in, 31, out, sizeof(out), &used) == -EINVAL);
    CHECK(rb_exchange(&broker, slot[ADMIN], RB_CHECKER_DAILY, in, 33, out, sizeof(out), &used) == -EINVAL);
    CHECK(rb_exchange(&broker, slot[ADMIN], RB_CHECKER_STATUS, in, 32, out, 40, &used) == -EINVAL);
    CHECK(!rb_exchange(&broker, slot[ADMIN], RB_CHECKER_LIST, in, 32, out, sizeof(out), &used) && used == 32 + rb_get32(out + 4) * RC_WIRE);
    /* A revoked peer is refused before any work. */
    live[GUEST] = 0; CHECK(rb_exchange(&broker, slot[GUEST], RB_CHECKER_STATUS, in, 32, out, sizeof(out), &used) == -ESRCH); live[GUEST] = 1;
    /* Without Registry Checker the broker refuses the operations. */
    struct rb_checker *saved = broker.checker; broker.checker = NULL;
    CHECK(rb_exchange(&broker, slot[ADMIN], RB_CHECKER_STATUS, in, 32, out, sizeof(out), &used) == -EOPNOTSUPP);
    broker.checker = saved;
    /* The backups stay with the broker: nothing of them crossed to a client but records. */
    puts("H07 sec-sysvc2 checker: wire header/tail validation, reply capacity, revoked peer, broker without Registry Checker PASS");
}

static void test_immutable_snapshot(void)
{
    uint8_t in[32]={0},out[RB_BODY_MAX];size_t used=0;
    /* The export never rotates ScanReg's recovery points: the same backup
     * set (names and times) exists before and after every BEGIN. */
    struct rc_backup before[8],after[8];int listed=rc_list(root,before,8);CHECK(listed>=1);
    rb_put32(in,1);
    CHECK(rb_exchange(&broker,slot[STANDARD],RB_SNAPSHOT_BEGIN,in,32,out,sizeof(out),&used)==-EPERM);
    CHECK(!settle(slot[ADMIN],rb_exchange(&broker,slot[ADMIN],RB_SNAPSHOT_BEGIN,in,32,out,sizeof(out),&used),out,sizeof(out),&used));
    CHECK(used==RB_SNAPSHOT_HEADER && rb_get32(out)==1 && rb_get64(out+24)==42);
    uint64_t token=rb_get64(out+16);uint32_t bytes=rb_get32(out+4);
    CHECK(token && bytes>68 && broker.links[slot[ADMIN]].snapshot);
    uint8_t *expected=malloc(bytes);CHECK(expected);memcpy(expected,broker.links[slot[ADMIN]].snapshot,bytes);
    /* Mutating the live hive after capture cannot alter exported bytes. */
    put(RC_MACHINE "/System.reg","; ciuki-registry generation=100\n[System]\n");
    rb_put64(in+16,token);rb_put32(in+8,1);
    CHECK(rb_exchange(&broker,slot[SYSTEM],RB_SNAPSHOT_READ,in,32,out,sizeof(out),&used)==-EAGAIN);
    rb_put32(in+4,1);
    CHECK(rb_exchange(&broker,slot[ADMIN],RB_SNAPSHOT_READ,in,32,out,sizeof(out),&used)==-EINVAL);
    uint32_t at=0;
    while(at<bytes) {
        uint32_t take=bytes-at;if(take>97)take=97;
        rb_put32(in+4,at);rb_put32(in+8,take);
        CHECK(!rb_exchange(&broker,slot[ADMIN],RB_SNAPSHOT_READ,in,32,out,sizeof(out),&used));
        CHECK(used==RB_SNAPSHOT_HEADER+take && !memcmp(out+RB_SNAPSHOT_HEADER,expected+at,take));
        at+=take;
    }
    rb_put32(in+4,0);rb_put32(in+8,0);
    CHECK(!rb_exchange(&broker,slot[ADMIN],RB_SNAPSHOT_END,in,32,out,sizeof(out),&used));
    CHECK(!broker.links[slot[ADMIN]].snapshot);
    rb_put64(in+16,0);
    CHECK(!settle(slot[ADMIN],rb_exchange(&broker,slot[ADMIN],RB_SNAPSHOT_BEGIN,in,32,out,sizeof(out),&used),out,sizeof(out),&used));
    rb_put64(in+16,rb_get64(out+16));rb_put32(in+8,1);
    peers[ADMIN].account_generation++;
    CHECK(rb_exchange(&broker,slot[ADMIN],RB_SNAPSHOT_READ,in,32,out,sizeof(out),&used)==-EAGAIN);
    CHECK(!broker.links[slot[ADMIN]].snapshot);peers[ADMIN].account_generation--;
    memset(in,0,32);rb_put32(in,1);
    CHECK(!settle(slot[ADMIN],rb_exchange(&broker,slot[ADMIN],RB_SNAPSHOT_BEGIN,in,32,out,sizeof(out),&used),out,sizeof(out),&used));
    rb_put64(in+16,rb_get64(out+16));rb_put32(in+8,1);live[ADMIN]=0;
    CHECK(rb_exchange(&broker,slot[ADMIN],RB_SNAPSHOT_READ,in,32,out,sizeof(out),&used)==-ESRCH);
    CHECK(!broker.links[slot[ADMIN]].snapshot);live[ADMIN]=1;
    CHECK(rc_list(root,after,8)==listed);
    for(int i=0;i<listed && i<8;i++)CHECK(!strcmp(before[i].name,after[i].name) && before[i].created==after[i].created);
    free(expected);
    puts("ST-14 registry export: retained administrator, immutable pages, link-bound token, generation/revocation wipe PASS");
}
/* ---- fx-w32fix round 3 (lead decision 2): backups as a background job ----
 * The broker keeps a secured Win32 machine hive in memory (its slot files
 * live in this fake store, not on the fixture drive), so a backup's hive
 * entry can only come from the broker's memory (wr_hive_image). The worker
 * is held at its gate while other links are served. */
static struct { char path[160]; uint8_t *bytes; size_t size; } mem[8];
static unsigned mem_writes, mem_syncs;
static unsigned mem_find(const char *name, int create)
{
    for (unsigned i = 0; i < 8; i++) if (!strcmp(mem[i].path, name)) return i;
    if (create) for (unsigned i = 0; i < 8; i++) if (!mem[i].path[0]) { snprintf(mem[i].path, sizeof(mem[i].path), "%s", name); return i; }
    return 8;
}
static int mem_read(void *p, const char *name, uint8_t **out, size_t *n)
{ (void)p; unsigned i = mem_find(name, 0); if (i == 8) return 0; *out = malloc(mem[i].size + 1); if (!*out) return -1; memcpy(*out, mem[i].bytes, mem[i].size); *n = mem[i].size; return 1; }
static int mem_write(void *p, const char *name, const void *v, size_t n)
{ (void)p; unsigned i = mem_find(name, 1); if (i == 8) return -1; free(mem[i].bytes); mem[i].bytes = malloc(n + 1); if (!mem[i].bytes) return -1; memcpy(mem[i].bytes, v, n); mem[i].size = n; mem_writes++; return 0; }
static int mem_patch(void *p, const char *name, size_t at, const void *v, size_t n)
{
    (void)p; unsigned i = mem_find(name, 0); if (i == 8) return -1;
    if (at + n > mem[i].size) { uint8_t *b = realloc(mem[i].bytes, at + n); if (!b) return -1; mem[i].bytes = b; mem[i].size = at + n; }
    memcpy(mem[i].bytes + at, v, n); if (at == 0) mem_writes++; return 0;
}
static int mem_sync(void *p, const char *name) { (void)p; (void)name; mem_syncs++; return 0; }
static void mem_log(void *p, const char *line) { (void)p; (void)line; }
static int gate_open = 1, gate_reached;
static void gate(void *p) { (void)p; __atomic_store_n(&gate_reached, 1, __ATOMIC_RELEASE); while (!__atomic_load_n(&gate_open, __ATOMIC_ACQUIRE)) pause_ms(1); }
static void gate_set(int open) { __atomic_store_n(&gate_open, open, __ATOMIC_RELEASE); if (!open) __atomic_store_n(&gate_reached, 0, __ATOMIC_RELEASE); }
static uint32_t w32(int who, unsigned op, uint32_t key, const char *path, const char *name, const char *text, uint32_t *out_key)
{
    size_t pl = strlen(path) + 1, nl = strlen(name) + 1, dl = text ? strlen(text) + 1 : 0, n = sizeof(struct w32r_request) + pl + nl + dl;
    uint8_t in[512], out[2048]; size_t used = 0;
    struct w32r_request r = { .version = 1, .op = op, .key = key, .access = 0xf003f, .path_bytes = (uint32_t)pl, .name_bytes = (uint32_t)nl,
                              .type = op == W32R_SET ? 1 : 0, .data_bytes = (uint32_t)dl };
    memcpy(in, &r, sizeof(r)); memcpy(in + sizeof(r), path, pl); memcpy(in + sizeof(r) + pl, name, nl); if (dl) memcpy(in + sizeof(r) + pl + nl, text, dl);
    int e = rb_exchange(&broker, slot[who], RB_WIN32, in, n, out, sizeof(out), &used);
    CHECK(!e && used >= sizeof(struct w32r_reply)); if (e) return 1016;
    struct w32r_reply reply; memcpy(&reply, out, sizeof(reply)); if (out_key) *out_key = reply.key; return reply.error;
}
static int job_wait(int state) { for (unsigned i = 0; i < 30000; i++) { if (rb_checker_job(&checker) == state) return 1; pause_ms(1); } return 0; }
/* The archive's entry `path` (pointing into a static copy of the CRB). */
static const uint8_t *crb_entry(const char *name, const char *path, uint32_t *bytes)
{
    char f[600]; snprintf(f, sizeof(f), "%s/System/SysBckup/%s", root, name);
    FILE *i = fopen(f, "rb"); if (!i) return NULL;
    static uint8_t b[1 << 20]; size_t n = fread(b, 1, sizeof(b), i); fclose(i);
    if (n < 64) return NULL;
    uint32_t count = rb_get32(b + 16), off = 64 + count * 104;
    for (uint32_t e = 0; e < count; e++) {
        const uint8_t *en = b + 64 + e * 104; uint32_t size = rb_get32(en + 96);
        if (!strcmp((const char *)en, path) && off + size <= n) { *bytes = size; return b + off; }
        off += size;
    }
    return NULL;
}
static int has(const uint8_t *p, uint32_t n, const char *text)
{ size_t k = strlen(text); for (uint32_t i = 0; i + k <= n; i++) if (!memcmp(p + i, text, k)) return 1; return 0; }
/* A valid backup with this comment exists (several share the fixture's second). */
static int listed_with(const char *comment)
{
    struct rc_backup list[8]; int n = rc_list(root, list, 8), seen = 0;
    for (int i = 0; i < n; i++) seen |= list[i].valid && !strcmp(list[i].comment, comment);
    return seen;
}
/* fx-w32fix round 4 (lead decision 2): System Backup's export (RB_SNAPSHOT_BEGIN)
 * is a Registry Checker job too. BEGIN copies the hive from the broker's
 * memory and parks; the worker (held at its gate) adds the configuration
 * files and builds the CRB while other links are served; nothing is
 * committed. Before round 4 BEGIN committed the hives (fake store writes and
 * syncs) and read the slot file of the fixture drive, so the image held the
 * drive's old slot instead of the broker's hive, and BEGIN answered at once. */
static const uint8_t *image_entry(const uint8_t *b, size_t n, const char *prefix, uint32_t *bytes)
{
    if (n < 68 || memcmp(b, "CRB1", 4) || crc(b, n - 4) != rb_get32(b + n - 4)) return NULL;
    uint32_t count = rb_get32(b + 16); size_t off = 64 + (size_t)count * 104;
    for (uint32_t e = 0; e < count; e++) {
        const uint8_t *en = b + 64 + e * 104; uint32_t size = rb_get32(en + 96);
        if (!strncmp((const char *)en, prefix, strlen(prefix)) && off + size <= n - 4) { *bytes = size; return b + off; }
        off += size;
    }
    return NULL;
}
static void test_background_export(struct wr_server *w, uint32_t key)
{
    uint8_t in[32] = { 0 }, out[RB_BODY_MAX]; size_t used = 0; rb_put32(in, 1);
    unsigned failed = failures;
    /* A fresh link: the orderly stop before (rb_checker_join) left the "Stop"
     * request parked, as the service ends there. */
    rb_disconnect(&broker, slot[ADMIN]); CHECK(!rb_connect(&broker, (uintptr_t)ADMIN + 1, &slot[ADMIN]));
    CHECK(!w32(SYSTEM, W32R_SET, key, "", "Export", "four", NULL) && w->hive[0].dirty);   /* uncommitted at the copy */
    unsigned writes = mem_writes, syncs = mem_syncs;
    gate_set(0); checker.job_gate = gate;
    CHECK(rb_exchange(&broker, slot[ADMIN], RB_SNAPSHOT_BEGIN, in, 32, out, sizeof(out), &used) == -EINPROGRESS && !used);
    CHECK(broker.links[slot[ADMIN]].parked == 2 && rb_checker_job(&checker) == 1 && rb_parked_waiting(&broker));
    CHECK(!broker.links[slot[ADMIN]].snapshot && mem_writes == writes && mem_syncs == syncs);   /* no hive commit */
    for (unsigned i = 0; i < 5000 && !__atomic_load_n(&gate_reached, __ATOMIC_ACQUIRE); i++) pause_ms(1);
    CHECK(__atomic_load_n(&gate_reached, __ATOMIC_ACQUIRE));
    /* While the worker builds the image every other link is served. */
    CHECK(!rb_exchange(&broker, slot[STANDARD], RB_MACHINE_ID, NULL, 0, out, sizeof(out), &used) && used == 32);
    CHECK(!w32(SYSTEM, W32R_SET, key, "", "Later", "five", NULL));                       /* after the copy */
    /* A backup and a second export asked meanwhile queue behind it. */
    char comment[RC_COMMENT] = "Behind the export";
    CHECK(request(INTERIM, RB_CHECKER_BACKUP, comment, sizeof(comment), out, sizeof(out), &used) == -EINPROGRESS);
    CHECK(rb_exchange(&broker, slot[SYSTEM], RB_SNAPSHOT_BEGIN, in, 32, out, sizeof(out), &used) == -EINPROGRESS);
    CHECK(broker.links[slot[INTERIM]].parked == 1 && broker.links[slot[SYSTEM]].parked == 1 && rb_parked_next(&broker) == -1);
    CHECK(mem_writes == writes && mem_syncs == syncs);
    gate_set(1); CHECK(job_wait(2));
    /* The export's own request first: the 64-byte header, then its pages. */
    CHECK(rb_parked_next(&broker) == (int)slot[ADMIN]);
    CHECK(!rb_resume(&broker, slot[ADMIN], out, sizeof(out), &used) && used == RB_SNAPSHOT_HEADER && rb_get32(out) == 1);
    uint32_t bytes = rb_get32(out + 4); uint64_t token = rb_get64(out + 16);
    CHECK(token && bytes > 68 && rb_get32(out + 8) == 0 && rb_get32(out + 12) == 0 && rb_get64(out + 24) == 42);
    CHECK(broker.links[slot[ADMIN]].snapshot && broker.links[slot[ADMIN]].snapshot_bytes == bytes);
    uint8_t *image = calloc(1, bytes ? bytes : 1); CHECK(image);
    for (uint32_t at = 0; image && at < bytes;) {
        uint32_t take = bytes - at; if (take > RB_BODY_MAX - RB_SNAPSHOT_HEADER) take = RB_BODY_MAX - RB_SNAPSHOT_HEADER;
        memset(in, 0, 32); rb_put32(in, 1); rb_put32(in + 4, at); rb_put32(in + 8, take); rb_put64(in + 16, token);
        int e = rb_exchange(&broker, slot[ADMIN], RB_SNAPSHOT_READ, in, 32, out, sizeof(out), &used);
        CHECK(!e && used == RB_SNAPSHOT_HEADER + take); if (e) break;
        memcpy(image + at, out + RB_SNAPSHOT_HEADER, take); at += take;
    }
    memset(in, 0, 32); rb_put32(in, 1); rb_put64(in + 16, token);
    CHECK(!rb_exchange(&broker, slot[ADMIN], RB_SNAPSHOT_END, in, 32, out, sizeof(out), &used) && !broker.links[slot[ADMIN]].snapshot);
    /* Its hive entry is the broker's memory when BEGIN was taken: the
     * uncommitted value in, the later one out, as the record the next commit
     * writes (CRG1 header and text CRCs valid). The worker added the files. */
    uint32_t size = 0;
    const uint8_t *hive = image ? image_entry(image, bytes, RC_MACHINE "/SYSTEM.CRG.", &size) : NULL;
    CHECK(hive && size > 40 && !memcmp(hive, "CRG1", 4) && rb_get32(hive + 32) == 0x43524731u);
    CHECK(hive && rb_get32(hive + 20) == size - 40 && rb_get32(hive + 24) == crc(hive + 40, size - 40) && rb_get32(hive + 28) == crc(hive, 28));
    CHECK(hive && has(hive, size, "Export") && has(hive, size, "Dirty") && !has(hive, size, "Later"));
    CHECK(hive && rb_get32(hive + 12) == w->hive[0].sequence + 1);
    CHECK(image && image_entry(image, bytes, "/system/BOOT.CFG", &size) && image_entry(image, bytes, RC_MACHINE "/System.reg", &size));
    free(image);
    /* Then the queued requests in arrival order: the backup (its own job),
     * then the second export. */
    CHECK(rb_parked_next(&broker) == (int)slot[INTERIM]);
    CHECK(rb_resume(&broker, slot[INTERIM], out, sizeof(out), &used) == -EINPROGRESS);
    CHECK(settle(slot[INTERIM], -EINPROGRESS, out, sizeof(out), &used) == 0 && used == 32 + RC_WIRE);
    CHECK(rb_parked_next(&broker) == (int)slot[SYSTEM]);
    CHECK(rb_resume(&broker, slot[SYSTEM], out, sizeof(out), &used) == -EINPROGRESS);
    CHECK(settle(slot[SYSTEM], -EINPROGRESS, out, sizeof(out), &used) == 0 && used == RB_SNAPSHOT_HEADER && broker.links[slot[SYSTEM]].snapshot);
    rb_disconnect(&broker, slot[SYSTEM]); CHECK(!rb_connect(&broker, (uintptr_t)SYSTEM + 1, &slot[SYSTEM]));
    /* A requester that leaves: its image is dropped. */
    gate_set(0); memset(in, 0, 32); rb_put32(in, 1);
    CHECK(rb_exchange(&broker, slot[ADMIN], RB_SNAPSHOT_BEGIN, in, 32, out, sizeof(out), &used) == -EINPROGRESS);
    rb_disconnect(&broker, slot[ADMIN]); CHECK(!broker.job_link && rb_parked_waiting(&broker));
    gate_set(1); CHECK(job_wait(2) && rb_parked_next(&broker) == -1 && !rb_checker_job(&checker));
    CHECK(!rb_connect(&broker, (uintptr_t)ADMIN + 1, &slot[ADMIN]));
    CHECK(mem_writes == writes && mem_syncs == syncs);   /* no export committed anything */
    printf("fx-w32fix round 4 checker: System Backup's export copies the hive from the broker's memory when BEGIN is taken (uncommitted change in, later one out), commits nothing, is built by the worker while other links are served, answers BEGIN by its header, queues a backup and a second export behind it, and drops the image of a requester that left %s\n",
           failures == failed ? "PASS" : "FAIL");
}
static void test_background_backup(const struct rb_authority *a, const struct rb_storage *storage)
{
    for (int i = 0; i < PEERS; i++) rb_disconnect(&broker, slot[i]);
    rb_destroy(&broker);
    struct wr_server w; struct wr_io io = { NULL, mem_read, mem_write, mem_patch, mem_sync, mem_log };
    CHECK(wr_init_secure(&w, &io, 0));
    CHECK(!rb_init(&broker, a, storage, &w)); broker.checker = &checker;
    for (int i = 0; i < PEERS; i++) CHECK(!rb_connect(&broker, (uintptr_t)i + 1, &slot[i]));
    /* The machine hive: one committed value, then one change not yet committed. */
    uint32_t key = 0;
    CHECK(!w32(SYSTEM, W32R_CREATE, W32R_HKLM, "Software\\Ciuki", "", NULL, &key) && key);
    CHECK(!w32(SYSTEM, W32R_SET, key, "", "Before", "one", NULL) && !rb_flush(&broker) && !w.hive[0].dirty);
    unsigned committed = w.hive[0].slot; uint64_t sequence = w.hive[0].sequence;
    CHECK(sequence >= 1);
    CHECK(!w32(SYSTEM, W32R_SET, key, "", "Dirty", "two", NULL) && w.hive[0].dirty);
    unsigned writes = mem_writes, syncs = mem_syncs;
    /* The administrator's backup: parked, the worker held at its gate. */
    gate_set(0); checker.job_gate = gate; started = 1;
    char comment[RC_COMMENT] = "Background"; uint8_t out[RB_BODY_MAX]; size_t used = 0;
    CHECK(request(ADMIN, RB_CHECKER_BACKUP, comment, sizeof(comment), out, sizeof(out), &used) == -EINPROGRESS && !used);
    CHECK(broker.links[slot[ADMIN]].parked == 2 && rb_checker_job(&checker) == 1 && rb_parked_waiting(&broker));
    for (unsigned i = 0; i < 5000 && !__atomic_load_n(&gate_reached, __ATOMIC_ACQUIRE); i++) pause_ms(1);
    CHECK(__atomic_load_n(&gate_reached, __ATOMIC_ACQUIRE));
    /* Every other link is served meanwhile, without waiting for the disk. */
    uint8_t in[32] = { 0 }; rb_put32(in, 1);
    CHECK(!rb_exchange(&broker, slot[STANDARD], RB_MACHINE_ID, NULL, 0, out, sizeof(out), &used) && used == 32);
    CHECK(!rb_exchange(&broker, slot[GUEST], RB_CHECKER_STATUS, in, 32, out, sizeof(out), &used) && used == 80);
    CHECK(!w32(SYSTEM, W32R_SET, key, "", "After", "three", NULL) && w.hive[0].dirty);   /* after the copy */
    CHECK(mem_writes == writes && mem_syncs == syncs);   /* the backup committed nothing */
    /* Requests that use the backup directory queue behind the job. */
    CHECK(rb_exchange(&broker, slot[INTERIM], RB_CHECKER_LIST, in, 32, out, sizeof(out), &used) == -EINPROGRESS);
    CHECK(rb_exchange(&broker, slot[GUEST], RB_CHECKER_DAILY, in, 32, out, sizeof(out), &used) == -EINPROGRESS);
    CHECK(broker.links[slot[INTERIM]].parked == 1 && broker.links[slot[GUEST]].parked == 1);
    CHECK(rb_exchange(&broker, slot[GUEST], RB_CHECKER_STATUS, in, 32, out, sizeof(out), &used) == -EBUSY);   /* one at a time per link */
    CHECK(rb_parked_next(&broker) == -1);
    gate_set(1); CHECK(job_wait(2));
    /* The job's own request first, then the queued ones in arrival order. */
    CHECK(rb_parked_next(&broker) == (int)slot[ADMIN]);
    CHECK(!rb_resume(&broker, slot[ADMIN], out, sizeof(out), &used) && used == 32 + RC_WIRE && rb_get32(out + 4) == 1);
    struct rc_backup made; rc_wire_get(&made, out + 32);
    CHECK(made.valid && made.started && !strcmp(made.comment, "Background") && made.created == clock_now && made.files == 6);
    CHECK(rb_parked_next(&broker) == (int)slot[INTERIM]);
    CHECK(!rb_resume(&broker, slot[INTERIM], out, sizeof(out), &used) && rb_get32(out + 4) >= 1);
    { int seen = 0; for (uint32_t i = 0; i < rb_get32(out + 4); i++) { struct rc_backup b; rc_wire_get(&b, out + 32 + i * RC_WIRE); seen |= !strcmp(b.name, made.name); }
      CHECK(seen); }   /* the listing ran after the job: it holds the new backup */
    CHECK(rb_parked_next(&broker) == (int)slot[GUEST]);
    CHECK(rb_resume(&broker, slot[GUEST], out, sizeof(out), &used) == -EINPROGRESS && rb_checker_job(&checker));   /* the daily job */
    CHECK(job_wait(2) && rb_parked_next(&broker) == (int)slot[GUEST]);
    CHECK(!rb_resume(&broker, slot[GUEST], out, sizeof(out), &used) && used == 32 && rb_get32(out + 4) == 0);   /* today's backup exists */
    CHECK(rb_parked_next(&broker) == -1 && !rb_parked_waiting(&broker));
    CHECK(backups() <= RC_MAX_BACKUPS);
    /* The archive's hive is the broker's memory at the copy: the uncommitted
     * change, not the later one; as the record the next commit writes. */
    char next[64], same[64];
    snprintf(next, sizeof(next), RC_MACHINE "/SYSTEM.CRG.%u", 1 - committed);
    snprintf(same, sizeof(same), RC_MACHINE "/SYSTEM.CRG.%u", committed);
    uint32_t size = 0;
    const uint8_t *image = crb_entry(made.name, next, &size);
    CHECK(image && size > 40 && !memcmp(image, "CRG1", 4) && rb_get32(image + 12) == sequence + 1 && rb_get32(image + 32) == 0x43524731u);
    CHECK(image && has(image, size, "Before") && has(image, size, "Dirty") && !has(image, size, "After"));
    CHECK(image && rb_get32(image + 20) == size - 40 && rb_get32(image + 24) == crc(image + 40, size - 40) && rb_get32(image + 28) == crc(image, 28));
    CHECK(!crb_entry(made.name, same, &size));
    /* A clean hive's entry is its committed record, slot and sequence. */
    CHECK(!rb_flush(&broker) && !w.hive[0].dirty && w.hive[0].slot == 1 - committed);
    strcpy(comment, "Clean");
    CHECK(settle(slot[ADMIN], request(ADMIN, RB_CHECKER_BACKUP, comment, sizeof(comment), out, sizeof(out), &used), out, sizeof(out), &used) == 0);
    rc_wire_get(&made, out + 32);
    size = 0; image = crb_entry(made.name, next, &size);
    uint8_t *clean = malloc(size + 1); CHECK(image && clean); if (image && clean) memcpy(clean, image, size);
    { char live[96]; snprintf(live, sizeof(live), "/System/Security/Registry/Machine/SYSTEM.CRG.%u", 1 - committed); unsigned m = mem_find(live, 0);
      CHECK(image && m < 8 && size <= mem[m].size && !memcmp(clean, mem[m].bytes, size) && has(clean, size, "After")); }
    /* The restore of that archive at the next start installs the slot. */
    char name[16] = { 0 }; memcpy(name, made.name, sizeof(name));
    CHECK(request(ADMIN, RB_CHECKER_RESTORE, name, sizeof(name), out, sizeof(out), &used) == 0);
    rb_checker_boot(&checker);
    CHECK(!strcmp(checker.applied, made.name) && !checker.boot_error && !exists(same));
    { char f[600]; path_of(f, next); FILE *i = fopen(f, "rb"); uint8_t *b = malloc(size + 64); size_t n = i && b ? fread(b, 1, size + 64, i) : 0; if (i) fclose(i);
      CHECK(n == size && b && clean && !memcmp(b, clean, n)); free(b); }
    free(clean);
    /* A requester that leaves: the backup is still written, its reply dropped. */
    gate_set(0); strcpy(comment, "Orphan");
    CHECK(request(ADMIN, RB_CHECKER_BACKUP, comment, sizeof(comment), out, sizeof(out), &used) == -EINPROGRESS);
    rb_disconnect(&broker, slot[ADMIN]); CHECK(!broker.job_link && rb_parked_waiting(&broker));
    gate_set(1); CHECK(job_wait(2) && rb_parked_next(&broker) == -1 && !rb_checker_job(&checker));
    CHECK(listed_with("Orphan"));
    CHECK(!rb_connect(&broker, (uintptr_t)ADMIN + 1, &slot[ADMIN]));
    /* An orderly stop waits for a backup being written. */
    strcpy(comment, "Stop");
    CHECK(request(ADMIN, RB_CHECKER_BACKUP, comment, sizeof(comment), out, sizeof(out), &used) == -EINPROGRESS);
    rb_checker_join(&checker); CHECK(!rb_checker_job(&checker));
    CHECK(listed_with("Stop"));
    test_background_export(&w, key);   /* fx-w32fix round 4 */
    checker.job_gate = NULL;
    for (int i = 0; i < PEERS; i++) rb_disconnect(&broker, slot[i]);
    rb_destroy(&broker); wr_destroy(&w);
    for (unsigned i = 0; i < 8; i++) free(mem[i].bytes);
    memset(mem, 0, sizeof(mem));
    CHECK(!rb_init(&broker, a, storage, NULL)); broker.checker = &checker;
    for (int i = 0; i < PEERS; i++) CHECK(!rb_connect(&broker, (uintptr_t)i + 1, &slot[i]));
    puts("fx-w32fix round 3 checker: a backup is copied from the broker's memory (uncommitted hive changes in, later ones out; a clean hive as its committed record) and written by a worker while other links are served; queued checker requests answered in order; a leaving requester's backup still written; an orderly stop waits for it PASS");
}
int main(int argc, char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    if (argc != 2) return 2;
    setvbuf(stdout, NULL, _IONBF, 0);
    root = argv[1]; checker.root = root;
    tree();
    const struct { uint32_t uid, session, groups[2], count; } who[PEERS] = {
        { 1000, 1, { 544, 545 }, 2 }, { 1001, 2, { 545 }, 1 }, { 501, 3, { 546 }, 1 }, { 1000, 4, { 544, 545 }, 2 }, { 0, 0, { 0 }, 0 } };
    for (int i = 0; i < PEERS; i++) {
        peers[i] = (struct rb_identity){ .uid = who[i].uid, .session = who[i].session, .group_count = who[i].count,
            .process_generation = 1, .machine_sid = { 1, 2, 3 }, .volume = 42, .account_generation = 1 };
        memcpy(peers[i].groups, who[i].groups, sizeof(who[i].groups));
        if (i == ADMIN) strcpy(peers[i].profile, "/Windows/Profiles/u000003e8");
        if (i == STANDARD) strcpy(peers[i].profile, "/Windows/Profiles/u000003e9");
        if (i == GUEST) strcpy(peers[i].profile, "/Windows/Profiles/u000001f5");
    }
    struct rb_authority a = { NULL, role, retain, release, inspect, NULL, NULL, NULL, NULL };
    struct rb_storage s = { .read = storage_read, .write = storage_write };
    CHECK(!rb_init(&broker, &a, &s, NULL));
    broker.checker = &checker;
    rb_checker_boot(&checker);
    CHECK(!checker.restored && !checker.applied[0] && !checker.boot_error && log_lines == 1);
    for (int i = 0; i < PEERS; i++) CHECK(!rb_connect(&broker, (uintptr_t)i + 1, &slot[i]));
    test_administrator_only();
    test_daily_job();
    test_backup_and_restore();
    test_damaged_roots();
    test_wire();
    test_immutable_snapshot();
    test_background_backup(&a, &s);
    CHECK(checker_connections==checker_closes);
    for (int i = 0; i < PEERS; i++) rb_disconnect(&broker, slot[i]);
    rb_destroy(&broker);
    printf("H07 sec-sysvc2 Registry Checker broker: checks=%u failures=%u\n", checks, failures);
    if (!failures) puts("H07 sec-sysvc2 Registry Checker broker: PASS");
    return failures != 0;
}
