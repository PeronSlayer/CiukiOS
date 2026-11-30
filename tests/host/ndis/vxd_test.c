/* SPDX-License-Identifier: GPL-2.0-only
 * fx-ndis round 33: LE VxD loading (src/kernel/ndis/le.c, vxd.c) and the
 * production NT-image path for a converted VxD (ntimage.c). Usage:
 *   vxd_test [<Windows 98 SE VxD folder> <NIC list file> <log file>]
 * Without arguments only the model and the fuzz run; with them every
 * .vxd/.386 of the folder is parsed and each NIC VxD of the list (one base
 * name per line) is checked against the host's exports; the log keeps one
 * line per file (bounded: 4096 files). */
#define _XOPEN_SOURCE 700
#include <assert.h>
#include <dirent.h>
#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "src/kernel/ndis/le.h"
#include "src/kernel/ndis/vxd.h"
#include "src/kernel/ndis/ntimage.h"
#include "src/kernel/ndis/flags.h"
#include "tests/host/ndis/vxd_model.h"

static uint32_t r32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
/* Allocations are counted and capped (fuzzing never takes more than 16 MiB). */
static size_t live, peak;
static void *heap_take(void *ctx, uint32_t bytes)
{ (void)ctx; if (bytes > 16u << 20 || live + bytes > 32u << 20) return 0; live += bytes; if (live > peak) peak = live; return calloc(1, bytes); }
static void heap_give(void *ctx, void *p, uint32_t bytes) { (void)ctx; assert(live >= bytes); live -= bytes; free(p); }
static const struct vxd_allocator heap = { 0, heap_take, heap_give };
/* The host's export table, as ntimage.c asks it. */
static int host_served(void *ctx, const char *module, const char *name)
{
    (void)ctx; size_t n; const struct ndis_export *t = ndis_exports(&n);
    const struct ndis_export *e = ndis_export_find(t, n, module, name, NDIS_NO_ORDINAL);
    return e && e->implemented && e->kind == NDIS_FUNCTION;
}
static int none_served(void *ctx, const char *module, const char *name) { (void)ctx; (void)module; (void)name; return 0; }

static void model_layout(void)
{
    static uint8_t file[8192];
    uint32_t n = vxd_model_build(file, 0);
    struct le_info l; const char *why = 0;
    assert(le_is(file, n));
    assert(le_parse(&l, file, n, 0x1000, &why) || (fprintf(stderr, "%s\n", why), 0));
    assert(l.objects == 4 && l.object[0].loaded && l.object[1].loaded && !l.object[2].loaded && l.object[3].loaded);
    assert(l.object[0].rva == 0x1000 && l.object[1].rva == 0x2000 && l.object[3].rva == 0x3000 && l.image_size == 0x4000);
    assert(!strcmp(l.module, "MODEL") && !strcmp(l.ddb_export, "MODEL_DDB") && l.ddb_rva == 0x2000 && l.ddk_version == 0x400);
    assert(l.fixups == 10);  /* 7 records in pages 1 and 2 (one with two sources), 2 in page 4; page 3 is not loaded */
    static uint8_t image[0x4000];
    memset(image, 0xcc, sizeof(image));
    assert(le_load(&l, image, sizeof(image), 0x10000, 0, 0, &why));
    assert(r32(image + 0x1016) == 0x12180);                       /* additive */
    assert(r32(image + 0x101c) == 0x12100 && r32(image + 0x1035) == 0x12100); /* source list */
    assert(r32(image + 0x1025) == 0x12000);                       /* entry ordinal 1 */
    assert(r32(image + 0x102b) == 0x12188 && r32(image + 0x1048) == 0x12184);
    assert(r32(image + 0x103a) == 0x3000u - (0x103au + 4u));      /* self-relative across objects */
    assert(r32(image + 0x300c) == 0x1050u - (0x300cu + 4u) && r32(image + 0x3014) == 0x105cu - (0x3014u + 4u));
    assert(r32(image + 0x2018) == 0x11000);                       /* DDB_Control_Proc */
    assert(image[0x1062] == 0 && image[0x2200] == 0);             /* spans zero-filled past the data */
    struct le_ddb d;
    assert(le_ddb(&l, image, 0x10000, &d, &why));
    assert(!strcmp(d.name, "MODEL") && d.control_rva == 0x1000 && d.sdk_version == 0x400 && !d.service_count);
    /* The census: Get_Version inline, two thunks reached, one not. */
    struct vxd_census c;
    assert(vxd_check(file, n, host_served, 0, &heap, &c, &why));
    assert(c.sites == 4 && c.links == 4 && c.referenced == 3 && c.imported == 1 && c.in_image == 2 && c.trapped == 1);
    assert(!c.missing && !c.ndis_mac && c.dynamic && !strcmp(c.ddb_name, "MODEL"));
    assert(vxd_check(file, n, none_served, 0, &heap, &c, &why));
    assert(c.missing == 1 && c.first[0].device == 0x28 && c.first[0].service == 0x0b &&
           !strcmp(c.first[0].name, "NdisFreeMemory") && !strcmp(c.first[0].reason, "vxd-ndis-not-implemented"));
    n = vxd_model_build(file, VXD_MODEL_MAC);
    assert(vxd_check(file, n, host_served, 0, &heap, &c, &why));
    assert(c.ndis_mac && c.missing == 1 && c.first[0].service == 0x33 && !strcmp(c.first[0].reason, "vxd-ndis-mac-interface"));
    uint8_t *pe; uint32_t pe_bytes;
    assert(!vxd_convert(file, n, host_served, 0, &heap, &pe, &pe_bytes, &c, &why) && !strcmp(why, "vxd-links-not-provided") && !pe);
    assert(!live);
    /* The tables the census names come from. */
    assert(!strcmp(vxd_ndis_service(0x00)->name, "NdisGetVersion") && vxd_ndis_service(0x00)->kind == VXD_REGISTER);
    assert(vxd_ndis_service(0x33)->mac && !strcmp(vxd_ndis_service(0x33)->name, "NdisRegisterMac"));
    assert(vxd_ndis_service(0x0b)->kind == VXD_SHARED && vxd_ndis_service(0x4f)->kind == VXD_TRIVIAL);
    assert(!vxd_ndis_service(VXD_NDIS_SERVICES) && !strcmp(vxd_device_name(0x0028), "NDIS") && !strcmp(vxd_device_name(1), "VMM"));
    unsigned shared = 0;
    for (unsigned i = 0; i < VXD_NDIS_SERVICES; i++) { assert(vxd_ndis_service((uint16_t)i)->number == i); shared += vxd_ndis_service((uint16_t)i)->kind == VXD_SHARED; }
    assert(shared == 98);
    printf("PASS round 33 LE model layout, fixups, DDB and link census\n");
}

/* Malformed files: every refusal is clean (sanitizers), nothing leaks. */
static void model_refusals(void)
{
    static uint8_t file[8192], bad[8192];
    uint32_t n = vxd_model_build(file, 0);
    struct le_info l; const char *why = 0;
    struct { uint32_t at; uint8_t value; const char *reason; } cases[] = {
        { 0x80 + 0x0a, 1, "le-not-windows-386" }, { 0x80 + 0x12, 0, "le-not-vxd" },
        { 0x80 + 0x28 + 1, 0x03, "le-page-size" }, { 0x80 + 0x44, 0, "le-object-count" },
        { 0x80 + 0x74, 1, "le-import-modules" }, { 0x80 + 0x64, 1, "le-module-directives" },
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        memcpy(bad, file, n); bad[cases[i].at] = cases[i].value; why = 0;
        assert(!le_parse(&l, bad, n, 0x1000, &why));
        if (strcmp(why, cases[i].reason)) { fprintf(stderr, "case %u: %s\n", i, why); assert(0); }
    }
    /* A fixup to the 16-bit object from a loaded one; an import target; a truncated file. */
    memcpy(bad, file, n);
    uint32_t frt = 0x80 + r32(file + 0x80 + 0x6c);
    bad[frt + 4] = 3; why = 0;  /* the additive record's object: 2 -> 3 (real mode) */
    assert(!le_parse(&l, bad, n, 0x1000, &why) && !strcmp(why, "le-fixup-real-mode-target"));
    memcpy(bad, file, n); bad[frt + 1] = 0x05; why = 0;  /* additive + imported by ordinal */
    assert(!le_parse(&l, bad, n, 0x1000, &why) && !strcmp(why, "le-fixup-import"));
    why = 0; assert(!le_parse(&l, file, n - 1, 0x1000, &why) && !strcmp(why, "le-page-truncated"));
    memcpy(bad, file, n); bad[frt + 2] = 0xfe; bad[frt + 3] = 0xff; why = 0;  /* source offset -2: before the object */
    assert(!le_parse(&l, bad, n, 0x1000, &why) && !strcmp(why, "le-fixup-source-offset"));
    memcpy(bad, file, n); bad[frt + 2] = 0xfe; bad[frt + 3] = 0x0f; why = 0;  /* FFEh: the doubleword ends past the 4 KiB span */
    assert(!le_parse(&l, bad, n, 0x1000, &why) && !strcmp(why, "le-fixup-source-offset"));
    printf("PASS round 33 LE refusals\n");
}

/* Bounded mutation run: deterministic PRNG, 30000 mutants of the model and,
 * when given, of one original VxD; counts only. */
static uint32_t rng = 0x12345678u;
static uint32_t next_rand(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static void fuzz(const uint8_t *seed, uint32_t n, unsigned rounds, const char *label)
{
    uint8_t *m = malloc(n); assert(m);
    unsigned parsed = 0, checked = 0, converted = 0;
    for (unsigned i = 0; i < rounds; i++) {
        memcpy(m, seed, n);
        unsigned edits = 1 + next_rand() % 8;
        for (unsigned k = 0; k < edits; k++) {
            uint32_t at = next_rand() % n;
            /* Bias toward the header and tables, where structure lives. */
            if (next_rand() & 1) at = 0x80 + next_rand() % (n > 0x400 ? 0x380 : n - 0x80);
            if (at >= n) at = n - 1;
            m[at] = (uint8_t)next_rand();
        }
        uint32_t size = (next_rand() % 16) ? n : next_rand() % n;
        struct le_info l; const char *why = 0;
        if (le_parse(&l, m, size, 0x1000, &why)) parsed++;
        struct vxd_census c;
        if (vxd_check(m, size, host_served, 0, &heap, &c, &why)) checked++;
        uint8_t *pe = 0; uint32_t pe_bytes = 0;
        if (vxd_convert(m, size, host_served, 0, &heap, &pe, &pe_bytes, &c, &why)) { converted++; vxd_release(&heap, pe, pe_bytes); }
        assert(!live);
    }
    free(m);
    printf("PASS round 33 LE fuzz %s: %u mutants, %u parsed, %u checked, %u converted, peak %zu bytes\n",
           label, rounds, parsed, checked, converted, peak);
}

/* The converted model through the production NT-image loader in its
 * user-host form (originals_load_test.c's platform). */
static struct ndis_flag_table flag_table;
static struct ndis_flag_workspace flag_workspace;
static void *grow(void *ctx, uint32_t bytes) { (void)ctx; return malloc(bytes); }
static void shrink(void *ctx, void *p, uint32_t bytes) { (void)ctx; (void)bytes; free(p); }
static void *allocate(void *ctx, uint32_t preferred, uint32_t n, uint32_t *base) { (void)ctx; (void)preferred; *base = 0x00400000u; return calloc(1, n); }
static void release(void *ctx, void *p, uint32_t n) { (void)ctx; (void)n; free(p); }
static int resident(void *ctx, void *p, uint32_t n, uint32_t base) { (void)ctx; (void)p; (void)n; (void)base; return 1; }
static int user_import(void *ctx, const struct ndis_export *e, uint32_t *address) { (void)ctx; *address = 0x10000000u + (uint32_t)(e->address & 0x0fffffffu); return 1; }
static int seal_code(void *ctx, const struct pe_image *p) { (void)ctx; (void)p; return 1; }
static char recorded[8][128]; static unsigned records;
static void record(void *ctx, const char *file, const char *module, const char *name, uint16_t ordinal, const char *reason)
{ (void)ctx; (void)file; if (records < 8) snprintf(recorded[records++], 128, "%s|%s|%u|%s", module ? module : "", name ? name : "", ordinal, reason); }
static int no_dependency(void *ctx, const char *module) { (void)ctx; (void)module; assert(0); return 0; }
static void production_loader(void)
{
    static uint8_t file[8192];
    uint32_t n = vxd_model_build(file, 0);
    flag_workspace.allocate = grow; flag_workspace.release = shrink;
    struct ntimage_platform p = { .memory = { .allocate = allocate, .release = release }, .resident = resident, .record = record,
        .image_budget = NDIS_IMAGE_LIMIT, .user_host = true, .user_import = user_import, .flag_table = &flag_table,
        .flag_workspace = &flag_workspace, .seal_code = seal_code };
    struct ntimage d; memset(&d, 0, sizeof(d));
    if (!ntimage_load(&d, file, n, "model.vxd", &p)) { fprintf(stderr, "refused: %s (%s)\n", d.error.reason, records ? recorded[0] : ""); assert(0); }
    assert(d.loaded && d.pe.base == 0x00400000u && d.pe.subsystem == 1);
    uint32_t entry, exit_rva;
    /* The image keeps the converted header (its file bytes are released). */
    assert(vxd_routines(d.pe.image, d.pe.size, &entry, &exit_rva) && entry == d.pe.entry);
    /* Relocated: DDB_Control_Proc and the imported NdisFreeMemory slot. */
    assert(r32(d.pe.image + 0x2018) == 0x00401000u);
    uint32_t iat = d.pe.dirs[12].rva;
    assert(d.pe.dirs[12].size == 8 && r32(d.pe.image + iat) >= 0x10000000u);
    /* The thunk T0 became jmp [IAT], the inline Get_Version call [slot]. */
    assert(d.pe.image[0x1050] == 0xff && d.pe.image[0x1051] == 0x25 && r32(d.pe.image + 0x1052) == 0x00400000u + iat);
    assert(d.pe.image[0x100c] == 0xff && d.pe.image[0x100d] == 0x15);
    assert(ntimage_unload(&d));
    /* A VxD whose referenced link is not served: refused, the link recorded. */
    records = 0; memset(&d, 0, sizeof(d)); flag_table = (struct ndis_flag_table){0};
    n = vxd_model_build(file, VXD_MODEL_MAC);
    assert(!ntimage_load(&d, file, n, "mac.vxd", &p));
    assert(!strcmp(d.error.reason, "vxd-links-not-provided") && records >= 1);
    assert(!strcmp(recorded[0], "NDIS|NdisRegisterMac|51|vxd-ndis-mac-interface"));
    /* Dependencies: none (links name host services). */
    assert(ntimage_dependencies(file, n, no_dependency, 0));
    printf("PASS round 33 converted VxD through the production NT-image loader\n");
}

/* Windows 98 SE: every LE file parses or is refused with a reason; every
 * NIC VxD of the list is checked against the host's exports. */
static int listed(char names[][32], unsigned count, const char *leaf)
{ for (unsigned i = 0; i < count; i++) if (!strcasecmp(names[i], leaf)) return 1; return 0; }
static void windows98(const char *folder, const char *list, const char *logname)
{
    static char nics[128][32]; unsigned nic_count = 0;
    FILE *lf = fopen(list, "r"); assert(lf);
    char line[64];
    while (nic_count < 128 && fgets(line, sizeof(line), lf)) { line[strcspn(line, "\r\n")] = 0; if (*line) snprintf(nics[nic_count++], 32, "%s", line); }
    fclose(lf);
    FILE *log = fopen(logname, "w"); assert(log);
    DIR *dir = opendir(folder); assert(dir);
    struct dirent *e; unsigned files = 0, parsed = 0, nic_seen = 0, nic_mac = 0, nic_served = 0, lines = 0;
    unsigned miss_count[VXD_NDIS_SERVICES] = {0};
    while ((e = readdir(dir)) && files < 4096) {
        const char *x = strrchr(e->d_name, '.');
        if (!x || (strcasecmp(x, ".vxd") && strcasecmp(x, ".386"))) continue;
        char path[4096]; snprintf(path, sizeof(path), "%s/%s", folder, e->d_name);
        FILE *f = fopen(path, "rb"); if (!f) continue;
        fseek(f, 0, SEEK_END); long size = ftell(f); fseek(f, 0, SEEK_SET);
        if (size <= 0 || size > (long)LE_IMAGE_MAX) { fclose(f); continue; }
        uint8_t *b = malloc((size_t)size); assert(b);
        assert(fread(b, 1, (size_t)size, f) == (size_t)size); fclose(f);
        files++;
        struct le_info l; const char *why = 0;
        int ok = le_parse(&l, b, (uint32_t)size, 0x1000, &why);
        parsed += ok;
        char base[32]; snprintf(base, sizeof(base), "%.*s", (int)(x - e->d_name), e->d_name);
        if (listed(nics, nic_count, base)) {
            nic_seen++;
            struct vxd_census c;
            if (!vxd_check(b, (uint32_t)size, host_served, 0, &heap, &c, &why)) {
                if (lines++ < 4096) fprintf(log, "NIC %s refused-structure %s\n", e->d_name, why);
            } else {
                nic_mac += c.ndis_mac; nic_served += !c.missing;
                if (lines++ < 4096) {
                    fprintf(log, "NIC %s module %s ddk %04x sites %u links %u referenced %u imported %u in-image %u trapped %u mac %d missing %u:",
                            e->d_name, c.module, c.ddk_version, c.sites, c.links, c.referenced, c.imported, c.in_image, c.trapped, c.ndis_mac, c.missing);
                    for (unsigned i = 0; i < c.missing && i < VXD_MISSING_MAX; i++)
                        fprintf(log, " %04X:%04X %s (%s)", c.first[i].device, c.first[i].service, c.first[i].name ? c.first[i].name : "?", c.first[i].reason);
                    fputc('\n', log);
                }
                for (unsigned i = 0; i < c.missing && i < VXD_MISSING_MAX; i++)
                    if (c.first[i].device == 0x28 && c.first[i].service < VXD_NDIS_SERVICES) miss_count[c.first[i].service]++;
            }
        } else if (lines++ < 4096) fprintf(log, "LE %s %s%s\n", e->d_name, ok ? "parsed " : "refused ", ok ? l.module : why);
        free(b);
        assert(!live);
    }
    closedir(dir);
    fprintf(log, "TOTAL files %u parsed %u nic %u mac %u served %u\n", files, parsed, nic_seen, nic_mac, nic_served);
    fclose(log);
    assert(files >= 200 && parsed + 8 >= files && nic_seen >= 30);
    /* Every Windows 98 SE NIC VxD is an NDIS 3 full MAC driver: none is served yet. */
    assert(nic_mac == nic_seen && !nic_served);
    printf("PASS round 33 Windows 98 SE VxDs: %u LE files, %u parsed, %u NIC VxDs, %u NDIS 3 full MAC drivers, %u served\n",
           files, parsed, nic_seen, nic_mac, nic_served);
}

/* The owner's driver pack (read-only, CIUKI_DRIVER_PACK): every .vxd/.386
 * parses; none links NDIS (no LE network adapter driver in the pack: its
 * Windows 98 NIC drivers are all .sys miniports). */
static unsigned pack_files, pack_parsed, pack_ndis;
static FILE *pack_log;
static int pack_visit(const char *path, const struct stat *st, int flag, struct FTW *ftw)
{
    (void)st; (void)ftw;
    if (flag != FTW_F) return 0;
    const char *x = strrchr(path, '.');
    if (!x || (strcasecmp(x, ".vxd") && strcasecmp(x, ".386"))) return 0;
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long size = ftell(f); fseek(f, 0, SEEK_SET);
    if (size <= 0 || size > (long)LE_IMAGE_MAX) { fclose(f); return 0; }
    uint8_t *b = malloc((size_t)size); assert(b);
    assert(fread(b, 1, (size_t)size, f) == (size_t)size); fclose(f);
    pack_files++;
    struct vxd_census c; const char *why = 0;
    int ok = vxd_check(b, (uint32_t)size, host_served, 0, &heap, &c, &why);
    pack_parsed += ok;
    bool ndis = false;
    for (unsigned i = 0; ok && i < c.missing && i < VXD_MISSING_MAX; i++) ndis |= c.first[i].device == VXD_DEVICE_NDIS;
    pack_ndis += ndis || (ok && c.imported);
    const char *leaf = strrchr(path, '/');
    if (pack_files < 256) fprintf(pack_log, "PACK %s %s %s sites %u links %u missing %u\n", leaf ? leaf + 1 : path,
                                  ok ? "parsed" : "refused", ok ? c.module : why, ok ? c.sites : 0, ok ? c.links : 0, ok ? c.missing : 0);
    free(b);
    assert(!live);
    return 0;
}
static void driver_pack(const char *root, const char *logname)
{
    pack_log = fopen(logname, "w"); assert(pack_log);
    assert(!nftw(root, pack_visit, 16, FTW_PHYS));
    fprintf(pack_log, "TOTAL %u parsed %u ndis %u\n", pack_files, pack_parsed, pack_ndis);
    fclose(pack_log);
    assert(pack_files >= 10 && pack_parsed == pack_files && !pack_ndis);
    printf("PASS round 33 driver pack VxDs: %u LE files, %u parsed, %u network (NDIS) VxDs\n", pack_files, pack_parsed, pack_ndis);
}

int main(int argc, char **argv)
{
    model_layout();
    model_refusals();
    static uint8_t model[8192];
    uint32_t n = vxd_model_build(model, 0);
    fuzz(model, n, 30000, "model");
    production_loader();
    if (argc == 4) {
        windows98(argv[1], argv[2], argv[3]);
        char path[4096]; snprintf(path, sizeof(path), "%s/elnkii.vxd", argv[1]);
        FILE *f = fopen(path, "rb");
        if (f) {
            static uint8_t b[65536]; size_t size = fread(b, 1, sizeof(b), f); fclose(f);
            fuzz(b, (uint32_t)size, 3000, "elnkii.vxd");
        }
    }
    const char *pack = getenv("CIUKI_DRIVER_PACK"), *pack_logname = getenv("CIUKI_VXD_PACK_LOG");
    if (pack && pack_logname) driver_pack(pack, pack_logname);
    assert(!live);
    printf("PASS round 33 LE VxD loader\n");
    return 0;
}
