/* SPDX-License-Identifier: LGPL-2.1-or-later
 * fx-regcase: the names of the production hives under the Windows comparison.
 *
 * Builds, with the production w32srv code (apps/w32srv registry.c, storage.c,
 * defaults.c, ...), the hives a T23-style installation holds: the machine
 * hive with every component default (wr_init -> wr_load -> wr_defaults), the
 * hardware branch with a secondary-master CD-ROM (wr_hardware), and the user
 * hives of two profiles (wr_select_profile, as the desktop selects them at
 * logon), and on a secured server (wr_init_secure) the console user's
 * HKU\<SID> hive (wr_switch_profile) and a second user's mounted hive
 * (wr_mount_profile), as apps/registry/broker.c binds them. It then checks, with wr_equal (sdk/libreg/upcase.h):
 *  - no two sibling keys and no two values of one key are the same name;
 *  - every key and value name is found again under its ASCII upper-case,
 *    lower-case and swapped-case spellings, and only as itself (wr_child for
 *    a sample of keys, the same predicate for every key and value);
 * and writes every key path and value name to argv[3] (one record per line,
 * "K\t<server><hive>\t<path>" and "V\t<server><hive>\t<path>\t<name>",
 * server p single-user or s secured, bytes below 0x20 and
 * '%' as %HH), which tests/host/test_registry_names.py compares under the
 * retired Unicode full folding and the Windows comparison. */
#include "registry.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static unsigned failures;
#define FAIL(...) do { if (failures++ < 16) { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static void put_text(FILE *f, const char *s)
{
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20 || c == '%') fprintf(f, "%%%02X", c); else fputc(c, f);
    }
}
static void put_path(FILE *f, const struct wr_key *k)
{
    if (!k) return;
    if (k->parent) { put_path(f, k->parent); fputc('\\', f); }
    put_text(f, k->name);
}
/* ASCII case variants of s in out (cap bytes): 0 upper, 1 lower, 2 swapped. */
static void variant(const char *s, unsigned how, char *out, size_t cap)
{
    size_t i = 0;
    for (; s[i] && i + 1 < cap; i++) {
        char c = s[i];
        int lower = c >= 'a' && c <= 'z', upper = c >= 'A' && c <= 'Z';
        out[i] = how == 0 && lower ? (char)(c - 32) : how == 1 && upper ? (char)(c + 32) :
                 how == 2 && lower ? (char)(c - 32) : how == 2 && upper ? (char)(c + 32) : c;
    }
    out[i] = 0;
}
static int by_parent(const void *a, const void *b)
{
    const struct wr_key *x = *(struct wr_key *const *)a, *y = *(struct wr_key *const *)b;
    uintptr_t p = (uintptr_t)x->parent, q = (uintptr_t)y->parent;
    return p < q ? -1 : p > q;
}
static unsigned keys, values, lookups;
/* Every live key of s (its key list and each mount's stash) and its values: dumped as `mode` records, checked. */
static void walk(struct wr_server *s, FILE *dump, char mode)
{
    size_t n = 0, cap = 1024; struct wr_key **all = malloc(cap * sizeof(*all));
    if (!all) exit(1);
    for (unsigned l = 0; l <= s->mount_count; l++)
        for (struct wr_key *k = !l ? s->keys : s->mounts && s->mounts[l - 1].used ? s->mounts[l - 1].stash : NULL; k; k = k->next) {
            if (k->deleted) continue;
            if (n == cap) { struct wr_key **grown = realloc(all, 2 * cap * sizeof(*all)); if (!grown) exit(1); all = grown; cap *= 2; }
            all[n++] = k;
        }
    for (size_t i = 0; i < n; i++) {
        fprintf(dump, "K\t%c%u\t", mode, all[i]->hive); put_path(dump, all[i]); fputc('\n', dump); keys++;
        for (struct wr_value *v = all[i]->values; v; v = v->next) {
            fprintf(dump, "V\t%c%u\t", mode, all[i]->hive); put_path(dump, all[i]); fputc('\t', dump); put_text(dump, v->name); fputc('\n', dump); values++;
            char spelled[W32R_NAME + 1];
            for (unsigned how = 0; how < 3; how++) {
                variant(v->name, how, spelled, sizeof(spelled));
                unsigned found = 0;
                for (struct wr_value *u = all[i]->values; u; u = u->next) if (wr_equal(u->name, spelled)) { found++; if (u != v) FAIL("value %s matches %s", v->name, u->name); }
                if (found != 1) FAIL("value %s found %u times as %s", v->name, found, spelled);
                lookups++;
            }
        }
    }
    qsort(all, n, sizeof(*all), by_parent);
    for (size_t lo = 0; lo < n;) {
        size_t hi = lo; while (hi < n && all[hi]->parent == all[lo]->parent) hi++;
        for (size_t i = lo; i < hi; i++) {
            char spelled[W32R_NAME + 1];
            for (unsigned how = 0; how < 3; how++) {
                variant(all[i]->name, how, spelled, sizeof(spelled));
                for (size_t j = lo; j < hi; j++) {
                    int same = wr_equal(all[j]->name, spelled);
                    if (j == i && !same) FAIL("key %s not found as %s", all[i]->name, spelled);
                    if (j != i && same && all[j]->hive == all[i]->hive) FAIL("sibling keys %s and %s are one name", all[i]->name, all[j]->name);
                }
                lookups++;
                if (i % 97 == 0 && all[i]->parent && all[i]->hive == all[i]->parent->hive && wr_child(s, all[i]->parent, spelled) != all[i])
                    FAIL("wr_child(%s) did not find its key", spelled);
            }
        }
        lo = hi;
    }
    free(all);
}
static void folders(const char *disk, const char *const *profiles, unsigned count)
{
    char path[400];
    snprintf(path, sizeof(path), "%s/Windows", disk); mkdir(path, 0700);
    snprintf(path, sizeof(path), "%s/Windows/Profiles", disk); mkdir(path, 0700);
    for (unsigned i = 0; i < count; i++) {
        snprintf(path, sizeof(path), "%s%s", disk, profiles[i]); mkdir(path, 0700);
        snprintf(path, sizeof(path), "%s%s/Settings", disk, profiles[i]); mkdir(path, 0700);
        snprintf(path, sizeof(path), "%s%s/Settings/Registry", disk, profiles[i]); mkdir(path, 0700);
    }
    static const char *const machine[] = {"/System", "/System/Security", "/System/Security/Registry", "/System/Security/Registry/Machine"};
    for (unsigned i = 0; i < sizeof(machine) / sizeof(*machine); i++) { snprintf(path, sizeof(path), "%s%s", disk, machine[i]); mkdir(path, 0700); }
}
static void hardware(struct wr_server *s)
{
    struct wr_cd_drive cd[1]; memset(cd, 0, sizeof(cd));
    cd[0].channel = 1; cd[0].unit = 0; cd[0].letter = 3;
    memcpy(cd[0].vendor, "TOSHIBA ", 9); memcpy(cd[0].product, "CD-ROM XM-6702B ", 17); memcpy(cd[0].revision, "1005", 5);
    if (!wr_hardware(s, cd, 1)) FAIL("wr_hardware failed");
}
int main(int argc, char **argv)
{
    if (argc != 4) { fprintf(stderr, "usage: %s PLAIN-DISK SECURE-DISK DUMP\n", argv[0]); return 2; }
    FILE *dump = fopen(argv[3], "w");
    if (!dump) { perror(argv[3]); return 1; }
    /* Single-user server: the machine hive and the profile hive the desktop selects (p records). */
    static const char *const plain[] = {"/Windows/Profiles/u00000001", "/Windows/Profiles/u00000002"};
    folders(argv[1], plain, 2);
    struct wr_io io; wr_posix_io(&io, argv[1]);
    struct wr_server s;
    if (!wr_init(&s, &io, 0)) { fprintf(stderr, "wr_init failed\n"); return 1; }
    hardware(&s);
    uint32_t e = wr_select_profile(&s, "Ciuki", plain[0]);
    if (e) FAIL("wr_select_profile Ciuki: %u", (unsigned)e);
    walk(&s, dump, 'p');
    if ((e = wr_select_profile(&s, "Guest", plain[1]))) FAIL("wr_select_profile Guest: %u", (unsigned)e);
    walk(&s, dump, 'p');
    wr_destroy(&s);
    /* Secured server (user security, the broker's calls): the console user's HKU\<SID> hive and a second
     * user's mounted hive (s records), as apps/registry/broker.c binds and mounts them. */
    static const char *const secure[] = {"/Windows/Profiles/u000003e8", "/Windows/Profiles/u000003e9"};
    folders(argv[2], secure, 2);
    wr_posix_io(&io, argv[2]);
    if (!wr_init_secure(&s, &io, 0)) { fprintf(stderr, "wr_init_secure failed\n"); return 1; }
    hardware(&s);
    if ((e = wr_switch_profile(&s, "u000003e8", secure[0], "S-1-5-21-1-2-3-1000", s.subject.uid, s.user_branch)))
        FAIL("wr_switch_profile: %u", (unsigned)e);
    unsigned slot = 0;
    if ((e = wr_mount_profile(&s, 1001, "S-1-5-21-1-2-3-1001", secure[1], &slot))) FAIL("wr_mount_profile: %u", (unsigned)e);
    walk(&s, dump, 's');
    wr_destroy(&s);
    fclose(dump);
    if (failures) { fprintf(stderr, "%u failures\n", failures); return 1; }
    printf("PASS registry names: %u keys, %u values, %u case-variant lookups in the machine, hardware and user hives "
           "(single-user and secured servers)\n", keys, values, lookups);
    return 0;
}
