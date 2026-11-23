/* SPDX-License-Identifier: GPL-2.0-only
 * fx-w32fix round 4 (lead decision 2): System Recovery's capture through the
 * production registry broker (apps/registry/broker.c, recovery.c) with the
 * production capture coordinator, set writer, archive engine and Registry
 * Checker engine on a fixture drive (argv[1], an empty directory). The broker
 * keeps a secured Win32 machine hive in memory; its slot files live in a fake
 * store, never on the drive, so the set's registry part can only come from
 * the broker's memory. The account service's ACCOUNTS ops 10-13 are a fake
 * (freeze, fetch, held, thaw) whose THAW can be held, to serve other links
 * while the capture is being written.
 *
 * Before round 4 the CAPTURE request committed the hives (fake store writes
 * and syncs) and the worker read the slot files of the drive, so the set had
 * no Win32 machine hive at all here; this test fails on that code. It builds
 * against it too: the round 4 entry points are weak references. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../../../apps/registry/broker.h"
#include "../../../apps/registry/recovery.h"
#include "../../../apps/sysrecovery/recovery_set.h"
#include "../../../apps/sysrecovery/recovery.h"
#include <ciuki/devices.h>
#include <ciuki/sha256.h>

int ciuki_devices(struct ciuki_devices_info *d) { (void)d; errno = ENOSYS; return -1; }
/* Round 4 entry points (absent before it). */
void rb_background_step(struct rb_broker *) __attribute__((weak));
int rb_recovery_wanted(struct rb_recovery *) __attribute__((weak));

static unsigned failures, checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)
static const char *root;
static void pause_ms(unsigned ms) { struct timespec t = { 0, (long)ms * 1000000L }; nanosleep(&t, NULL); }
static void path_of(char *out, const char *p) { snprintf(out, 700, "%s%s", root, p); }
static void put(const char *p, const char *text)
{
    char f[700], dir[700]; path_of(f, p); snprintf(dir, sizeof(dir), "%s", f);
    for (char *q = dir + strlen(root) + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(dir, 0700); *q = '/'; }
    FILE *o = fopen(f, "wb"); CHECK(o); if (!o) return;
    fputs(text, o); fclose(o);
}
static int exists(const char *p) { char f[700]; struct stat st; path_of(f, p); return !stat(f, &st); }
static uint32_t crc(const uint8_t *p, size_t n)
{
    uint32_t c = ~0u;
    for (size_t i = 0; i < n; i++) { c ^= p[i]; for (unsigned k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & -(c & 1)); }
    return ~c;
}
static void put32(uint8_t *p, uint32_t v) { for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void put64(uint8_t *p, uint64_t v) { put32(p, (uint32_t)v); put32(p + 4, (uint32_t)(v >> 32)); }
static uint32_t get32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* ---- the kernel binding of the broker ---- */
enum { ADMIN, STANDARD, SYSTEM, PEERS };
static struct rb_identity peers[PEERS];
static int role(void *p) { (void)p; return 0; }
static int inspect(void *p, uintptr_t lease, struct rb_identity *out)
{ (void)p; if (!lease || lease > PEERS) return -ESRCH; *out = peers[lease - 1]; return 0; }
static int retain(void *p, uintptr_t lease) { (void)p; return !lease || lease > PEERS ? -ESRCH : 0; }
static void release(void *p, uintptr_t lease) { (void)p; (void)lease; }
static int storage_read(void *p, unsigned id, char **out, size_t *n) { (void)p; (void)id; (void)out; (void)n; return -EACCES; }
static int storage_write(void *p, unsigned id, const char *v, size_t n, uint64_t g) { (void)p; (void)id; (void)v; (void)n; (void)g; return -EACCES; }
static struct rb_broker broker;
static unsigned slot[PEERS];

/* ---- the broker's hive slot files: a fake store ---- */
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

/* ---- the account service's ACCOUNTS ops 10-13 (REGISTRY role) ---- */
static uint8_t account_blob[160], owner_blob[96 + 96];
static int frozen, freezes, thaw_open = 1, thaw_reached, frozen_at_copy = -1;
static uint64_t barrier_token;
static int account_rpc(void *c, uint32_t op, const void *in, uint32_t n, void *out, uint32_t cap, uint32_t *used)
{
    (void)c; const uint8_t *b = in; *used = 0;
    if (n != 32 || get32(b) != 1) return EINVAL;
    if (op == 10) {
        if (frozen || cap < 64) return EBUSY;
        frozen = 1; freezes++; barrier_token = 0x5000u + (uint64_t)freezes;
        uint8_t *h = out; memset(h, 0, 64);
        put32(h, 1); put32(h + 4, sizeof(account_blob)); put32(h + 8, sizeof(owner_blob));
        put64(h + 16, barrier_token); put64(h + 24, 7); put64(h + 32, 9); put64(h + 40, 42);
        put32(h + 48, 1); put32(h + 52, 2); put32(h + 56, 3);
        *used = 64; return 0;
    }
    uint64_t token = get32(b + 16) | (uint64_t)get32(b + 20) << 32;
    if (!frozen || token != barrier_token) return EINVAL;
    if (op == 11) {
        uint32_t part = get32(b + 4), at = get32(b + 8), length = get32(b + 12);
        const uint8_t *from = part == 1 ? account_blob : part == 2 ? owner_blob : NULL;
        size_t size = part == 1 ? sizeof(account_blob) : sizeof(owner_blob);
        if (!from || at > size || length > size - at || length > cap) return EINVAL;
        memcpy(out, from + at, length); *used = length; return 0;
    }
    if (op == 12) return 0;
    if (op == 13) {
        __atomic_store_n(&thaw_reached, 1, __ATOMIC_RELEASE);
        while (!__atomic_load_n(&thaw_open, __ATOMIC_ACQUIRE)) pause_ms(1);
        frozen = 0; return 0;
    }
    return EOPNOTSUPP;
}
static int entropy(void *c, void *out, size_t n)
{ (void)c; static uint8_t next = 0x30; uint8_t *p = out; for (size_t i = 0; i < n; i++) p[i] = ++next; return 0; }
static void log_line(void *c, const char *line) { (void)c; printf("%s\n", line); }

/* The sealed OWNER map (apps/accounts: CIUKIORS, SHA-256 over the header with
 * a zero digest and the entries) naming CiukiUser's profile root. */
static void owner_map(void)
{
    memset(owner_blob, 0, sizeof(owner_blob));
    memcpy(owner_blob, "CIUKIORS", 8); put32(owner_blob + 8, 1); put32(owner_blob + 16, 1);
    put32(owner_blob + 96, 1000); snprintf((char *)owner_blob + 96 + 32, 64, "/Windows/Profiles/u000003e8");
    static const uint8_t zero[32]; struct sha256_ctx h;
    sha256_init(&h); sha256_update(&h, owner_blob, 64); sha256_update(&h, zero, 32); sha256_update(&h, owner_blob + 96, 96);
    sha256_final(&h, owner_blob + 64);
    for (unsigned i = 0; i < sizeof(account_blob); i++) account_blob[i] = (uint8_t)(i * 7 + 1);
}

static int status(struct rb_recovery *r, uint8_t *out, int serve)
{
    uint8_t in[32] = { 0 }; size_t used = 0; put32(in, 1);
    for (unsigned waited = 0; waited < 60000; waited++) {
        if (serve) {
            if (rb_recovery_wanted && rb_recovery_wanted(r) && frozen_at_copy < 0) frozen_at_copy = frozen;
            if (rb_background_step) rb_background_step(&broker);   /* the service loop's pass */
        }
        int e = rb_exchange(&broker, slot[ADMIN], RB_RECOVERY_STATUS, in, 32, out, 64, &used);
        CHECK(!e && used == 64); if (e) return e;
        if (get32(out + 4) != RB_RECOVERY_RUNNING) return 0;
        if (__atomic_load_n(&thaw_reached, __ATOMIC_ACQUIRE) && !__atomic_load_n(&thaw_open, __ATOMIC_ACQUIRE)) return 1;
        pause_ms(1);
    }
    return -ETIMEDOUT;
}
/* The stream `part` of the set, whole (malloc-owned). */
static uint8_t *stream(const char *set_path, unsigned part, size_t *bytes)
{
    struct sr_set_file set; struct sr_source src; *bytes = 0;
    if (sr_set_open(&set, set_path, &src)) return NULL;
    size_t n = (size_t)set.manifest.stream[part].bytes; uint8_t *b = malloc(n ? n : 1);
    for (size_t at = 0; b && at < n;) {
        unsigned take = n - at > SR_CHUNK ? SR_CHUNK : (unsigned)(n - at);
        if (src.read(src.ctx, part, at, b + at, take)) { free(b); b = NULL; break; }
        at += take;
    }
    sr_set_close(&set);
    if (b) *bytes = n;
    return b;
}
static const uint8_t *crb_entry(const uint8_t *b, size_t n, const char *prefix, uint32_t *bytes)
{
    if (n < 68 || memcmp(b, "CRB1", 4) || crc(b, n - 4) != get32(b + n - 4)) return NULL;
    uint32_t count = get32(b + 16); size_t off = 64 + (size_t)count * 104;
    for (uint32_t e = 0; e < count; e++) {
        const uint8_t *en = b + 64 + e * 104; uint32_t size = get32(en + 96);
        if (!strncmp((const char *)en, prefix, strlen(prefix)) && off + size <= n - 4) { *bytes = size; return b + off; }
        off += size;
    }
    return NULL;
}
static int has(const uint8_t *p, uint32_t n, const char *text)
{ size_t k = strlen(text); for (uint32_t i = 0; i + k <= n; i++) if (!memcmp(p + i, text, k)) return 1; return 0; }

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc != 2) return 2;
    root = argv[1];
    /* The drive: the native roots, the configuration files and one profile;
     * no Win32 hive slot file (that hive lives in the broker's store). */
    put(RC_MACHINE "/System.reg", "; ciuki-registry generation=3\n[System\\Version]\nname = \"CiukiOS\"\n");
    put(RC_MACHINE "/Programs.reg", "; ciuki-registry generation=1\n[Programs\\Notepad]\nfont = \"Courier\"\n");
    put("/system/BOOT.CFG", "safe=0 serial=1\n");
    put("/system/settings/desktop.cfg", "wallpaper=Ciuki\n");
    put("/System/SysBckup/.placeholder", "");
    put("/Windows/Profiles/u000003e8/Documents/letter.txt", "CiukiUser's letter");
    owner_map();
    const struct { uint32_t uid, session, groups[2], count; } who[PEERS] = {
        { 1000, 1, { 544, 545 }, 2 }, { 1001, 2, { 545 }, 1 }, { 0, 0, { 0 }, 0 } };
    for (int i = 0; i < PEERS; i++) {
        peers[i] = (struct rb_identity){ .uid = who[i].uid, .session = who[i].session, .group_count = who[i].count,
            .process_generation = 1, .machine_sid = { 1, 2, 3 }, .volume = 42, .account_generation = 1 };
        memcpy(peers[i].groups, who[i].groups, sizeof(who[i].groups));
    }
    struct rb_authority a = { NULL, role, retain, release, inspect, NULL, NULL, NULL, NULL };
    struct rb_storage s = { .read = storage_read, .write = storage_write };
    struct wr_server w; struct wr_io io = { NULL, mem_read, mem_write, mem_patch, mem_sync, mem_log };
    CHECK(wr_init_secure(&w, &io, 0));
    CHECK(!rb_init(&broker, &a, &s, &w));
    struct rb_recovery r; memset(&r, 0, sizeof(r));
    r.root = root; r.rpc = account_rpc; r.entropy = entropy; r.log = log_line;
    CHECK(!rb_recovery_init(&r));
    broker.recovery = &r;
    for (int i = 0; i < PEERS; i++) CHECK(!rb_connect(&broker, (uintptr_t)i + 1, &slot[i]));

    /* The machine hive: one committed value, then one change not yet committed. */
    uint32_t key = 0;
    CHECK(!w32(SYSTEM, W32R_CREATE, W32R_HKLM, "Software\\Ciuki", "", NULL, &key) && key);
    CHECK(!w32(SYSTEM, W32R_SET, key, "", "Before", "one", NULL) && !rb_flush(&broker) && !w.hive[0].dirty);
    uint64_t sequence = w.hive[0].sequence;
    CHECK(!w32(SYSTEM, W32R_SET, key, "", "Dirty", "two", NULL) && w.hive[0].dirty);
    unsigned writes = mem_writes, syncs = mem_syncs, failed = failures;

    /* 1. The CAPTURE request commits nothing and returns at once. */
    __atomic_store_n(&thaw_open, 0, __ATOMIC_RELEASE);
    uint8_t in[32] = { 0 }, out[64]; size_t used = 0; put32(in, 1); put32(in + 4, 2);
    CHECK(rb_exchange(&broker, slot[STANDARD], RB_RECOVERY_CAPTURE, in, 32, out, sizeof(out), &used) == -EPERM);
    CHECK(!rb_exchange(&broker, slot[ADMIN], RB_RECOVERY_CAPTURE, in, 32, out, sizeof(out), &used) && used == 32);
    CHECK(mem_writes == writes && mem_syncs == syncs);
    CHECK(rb_parked_waiting(&broker));   /* the service loop polls until the copy is given */
    /* 2. The service loop's passes: the copy is given while the worker holds
     * the ACCOUNT/OWNER barrier; the worker stops at THAW, after REGISTRY and
     * FILES. */
    CHECK(status(&r, out, 1) == 1);
    CHECK(frozen_at_copy == 1);
    CHECK(!rb_parked_waiting(&broker));  /* nothing more to give */
    /* 3. While the set is being written every other link is served, and a
     * Win32 change after the copy is not in the set. */
    uint8_t id[32]; size_t got = 0;
    CHECK(!rb_exchange(&broker, slot[STANDARD], RB_MACHINE_ID, NULL, 0, id, sizeof(id), &got) && got == 32);
    CHECK(!w32(SYSTEM, W32R_SET, key, "", "After", "three", NULL));
    CHECK(mem_writes == writes && mem_syncs == syncs);
    __atomic_store_n(&thaw_open, 1, __ATOMIC_RELEASE);
    CHECK(status(&r, out, 1) == 0 && get32(out + 4) == RB_RECOVERY_DONE && !get32(out + 8));
    CHECK(mem_writes == writes && mem_syncs == syncs && !frozen);
    /* 4. The set's registry stream: the broker's hive as it was in memory
     * at the copy (the record its next commit writes), the native roots and
     * the configuration files. */
    char set_path[700]; path_of(set_path, SR_SET_PATH);
    CHECK(exists(SR_SET_PATH));
    size_t n = 0; uint8_t *crb = stream(set_path, SR_REGISTRY, &n);
    CHECK(crb && n > 68);
    uint32_t size = 0;
    const uint8_t *hive = crb ? crb_entry(crb, n, RC_MACHINE "/SYSTEM.CRG.", &size) : NULL;
    CHECK(hive && size > 40 && !memcmp(hive, "CRG1", 4) && get32(hive + 32) == 0x43524731u && get32(hive + 12) == sequence + 1);
    CHECK(hive && get32(hive + 20) == size - 40 && get32(hive + 24) == crc(hive + 40, size - 40) && get32(hive + 28) == crc(hive, 28));
    CHECK(hive && has(hive, size, "Before") && has(hive, size, "Dirty") && !has(hive, size, "After"));
    CHECK(crb && crb_entry(crb, n, RC_MACHINE "/System.reg", &size) && crb_entry(crb, n, RC_MACHINE "/Programs.reg", &size));
    CHECK(crb && crb_entry(crb, n, "/system/BOOT.CFG", &size) && crb_entry(crb, n, "/system/settings/desktop.cfg", &size));
    free(crb);
    printf("fx-w32fix round 4 recovery: the CAPTURE request commits no hive (%u writes, %u syncs), the registry copy is given by the broker's thread while the barrier is held, other links are served while the set is written, and the set's registry holds the broker's in-memory hive (uncommitted change in, later one out) %s\n",
           mem_writes - writes, mem_syncs - syncs, failures == failed ? "PASS" : "FAIL");
    failed = failures;

    /* 5. An orderly stop ends a worker waiting for its copy. */
    if (rb_recovery_wanted) {
        CHECK(!rb_exchange(&broker, slot[ADMIN], RB_RECOVERY_CAPTURE, in, 32, out, sizeof(out), &used));
        unsigned waited = 0;
        while (!rb_recovery_wanted(&r) && waited++ < 10000) pause_ms(1);
        CHECK(rb_recovery_wanted(&r) && frozen);
        struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
        broker.recovery = NULL;
        rb_recovery_destroy(&r);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        long ms = (long)(t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
        CHECK(ms < 5000 && !frozen);       /* the coordinator thawed the barrier */
        printf("fx-w32fix round 4 recovery: an orderly stop ends a capture waiting for its registry copy (%ld ms) and releases the barrier %s\n",
               ms, failures == failed ? "PASS" : "FAIL");
    } else rb_recovery_destroy(&r);
    for (int i = 0; i < PEERS; i++) rb_disconnect(&broker, slot[i]);
    rb_destroy(&broker); wr_destroy(&w);
    for (unsigned i = 0; i < 8; i++) free(mem[i].bytes);
    printf("fx-w32fix recovery broker: checks=%u failures=%u\n", checks, failures);
    if (!failures) puts("fx-w32fix recovery broker: PASS");
    return failures != 0;
}
