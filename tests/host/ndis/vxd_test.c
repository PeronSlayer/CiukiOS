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
#include "src/kernel/ndis/vxd_provider.h"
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
    assert(c.ndis_mac && !c.missing && c.imported==2);
    uint8_t *pe; uint32_t pe_bytes;
    assert(vxd_convert(file, n, host_served, 0, &heap, &pe, &pe_bytes, &c, &why));
    vxd_release(&heap,pe,pe_bytes);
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

/* INT20-looking bytes in a decoded operand are ordinary driver bytes.
 * These patterns model ModRM overlap, a displacement, an immediate and
 * an operand-size prefix without including proprietary driver code. */
static void model_instruction_boundaries(void)
{
    static const uint8_t patterns[][11]={
        {0x31,0xcd,0x20,0xc5,0x0a,0x07,0x00,0xc0,0x90,0x90,0x90},
        {0x00,0xa0,0x06,0x9a,0xcd,0x20,0xe0,0x06,0xe0,0x43,0x90},
        {0xb8,0xcd,0x20,0xc5,0x0a,0x90,0x90,0x90,0x90,0x90,0x90},
        {0x66,0xb8,0xcd,0x20,0x90,0x90,0x90,0x90,0x90,0x90,0x90},
    };
    static uint8_t file[8192];
    for(unsigned i=0;i<sizeof(patterns)/sizeof(patterns[0]);i++) {
        const uint32_t n=vxd_model_build(file,0);struct le_info l;const char *why=0;
        assert(le_parse(&l,file,n,0x1000,&why));
        memcpy(file+l.data_pages+3u*VXD_MODEL_PAGE,patterns[i],sizeof(patterns[i]));
        struct vxd_census c;
        assert(vxd_check(file,n,host_served,0,&heap,&c,&why));
        assert(c.sites==4 && c.links==4 && !c.missing);
        uint8_t *pe=0;uint32_t bytes=0;
        assert(vxd_convert(file,n,host_served,0,&heap,&pe,&bytes,&c,&why));
        bool unchanged=false;
        for(uint32_t at=0;at+sizeof(patterns[i])<=bytes;at++)
            if(!memcmp(pe+at,patterns[i],sizeof(patterns[i]))) { unchanged=true;break; }
        assert(unchanged);
        vxd_release(&heap,pe,bytes);assert(!live);
    }
    puts("PASS round 34 VxD instruction boundaries: operand bytes preserved, real links retained");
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
    /* A static image parses for inspection but cannot enter the dynamic
     * loader's control path without the real boot/System VM provider. */
    memcpy(bad,file,n);vm_w32(bad+0x80+0x10,LE_MODULE_STATIC_VXD);
    struct vxd_census c;uint8_t *pe=0;uint32_t pe_bytes=0;
    assert(le_parse(&l,bad,n,0x1000,&why));
    assert(!vxd_convert(bad,n,host_served,0,&heap,&pe,&pe_bytes,&c,&why) && !pe && !pe_bytes &&
        !strcmp(why,"vxd-static-boot-provider-required") && !live);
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
/* Compare every byte with an independently relocated conversion. Only the
 * actual trap bytes and bound IAT may differ: executable-object data, DDBs,
 * callback tables and instruction operands must remain byte-for-byte intact. */
static void preserved(const void *file,uint32_t bytes,const struct ntimage *image)
{
    uint8_t *converted=0;uint32_t size=0;struct vxd_census census;const char *why=0;
    assert(vxd_convert(file,bytes,host_served,0,&heap,&converted,&size,&census,&why));
    struct pe_image reference={0};struct pe_error error={0};
    const struct pe_ops ops={.allocate=allocate,.release=release};
    assert(pe_parse(&reference,converted,size,&error,&ops) && pe_allocate_image(&reference));
    assert(reference.size==image->pe.size && reference.base==image->pe.base);
    uint8_t *changed=calloc(1,reference.size);assert(changed);
    const struct ndis_flag_table *t=image->platform.flag_table;
    for(unsigned i=0;i<t->count;i++) {
        const struct ndis_flag_site *s=&t->site[i];assert(s->rva<reference.size && image->pe.image[s->rva]==0xcc);
        uint8_t expected=s->control_bytes?s->control[0]:(s->opcode==0x6c || s->opcode==0x6d)?
            (s->prefix?s->prefixes[0]:s->opcode):s->opcode;
        assert(reference.image[s->rva]==expected);changed[s->rva]=1;
    }
    const struct pe_directory iat=reference.dirs[12];memset(changed+iat.rva,1,iat.size);
    for(uint32_t at=0;at<reference.size;at++) if(!changed[at]) assert(reference.image[at]==image->pe.image[at]);
    free(changed);release(0,reference.image,reference.size);vxd_release(&heap,converted,size);
}
static bool seed_vm(void *ctx,uint32_t generation,uint32_t *handle,uint32_t *client)
{ (void)ctx;assert(generation==7);*handle=0x71000000;*client=0x71002000;return true; }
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
    /* No relocation may turn the absent VM context0 into a fake identity. */
    assert(r32(d.pe.image+entry+26)==0 && r32(d.pe.image+exit_rva+12)==0);
    /* Relocated: DDB_Control_Proc and the imported NdisFreeMemory slot. */
    assert(r32(d.pe.image + 0x2018) == 0x00401000u);
    uint32_t iat = d.pe.dirs[12].rva;
    assert(d.pe.dirs[12].size == 8 && r32(d.pe.image + iat) >= 0x10000000u);
    /* The thunk T0 became jmp [IAT], the inline Get_Version call [slot]. */
    assert(d.pe.image[0x1050] == 0xcc && d.pe.image[0x1051] == 0x25 && r32(d.pe.image + 0x1052) == 0x00400000u + iat);
    assert(d.pe.image[0x100c] == 0xcc && d.pe.image[0x100d] == 0x15);
    assert(ntimage_unload(&d));
    const struct ndis_vxd_provider vm_provider={.generation=7,.vm_client=seed_vm};
    p.vxd_provider=&vm_provider;memset(&d,0,sizeof(d));flag_table=(struct ndis_flag_table){0};
    assert(ntimage_load(&d,file,n,"system-vm.vxd",&p));
    assert(vxd_routines(d.pe.image,d.pe.size,&entry,&exit_rva));
    assert(r32(d.pe.image+entry+26)==0x71000000 && r32(d.pe.image+entry+31)==0x71002000);
    assert(r32(d.pe.image+exit_rva+12)==0x71000000 && r32(d.pe.image+exit_rva+17)==0x71002000);
    assert(ntimage_unload(&d));p.vxd_provider=NULL;
    n=vxd_model_build(file,VXD_MODEL_DUPLICATE);memset(&d,0,sizeof(d));flag_table=(struct ndis_flag_table){0};
    assert(ntimage_load(&d,file,n,"duplicate.vxd",&p));
    assert(r32(d.pe.image+0x2018)==0x00401000u); /* relocated exactly once at a different image base */
    assert(ntimage_unload(&d));
    /* A VxD whose referenced link is not served: refused, the link recorded. */
    records = 0; memset(&d, 0, sizeof(d)); flag_table = (struct ndis_flag_table){0};
    n = vxd_model_build(file, VXD_MODEL_MAC);
    /* A link for an unknown VxD remains a real, named dependency failure. */
    for(uint32_t i=0;i+6<=n;i++) if(file[i]==0xcd && file[i+1]==0x20 &&
        r32(file+i+2)==0x00288033u) { file[i+2]=0xfe;file[i+3]=0xff;file[i+4]=0xff;file[i+5]=0x7f; }
    assert(!ntimage_load(&d, file, n, "mac.vxd", &p));
    assert(!strcmp(d.error.reason, "vxd-links-not-provided") && records >= 1);
    assert(!strcmp(recorded[0], "VxD 7FFF|service 7FFE|32766|vxd-device-not-provided"));
    /* Dependencies: none (links name host services). */
    assert(ntimage_dependencies(file, n, no_dependency, 0));
    printf("PASS round 33 converted VxD through the production NT-image loader\n");
}
static bool provider_live;
static bool provider_owned(void *ctx,uint32_t generation)
{ (void)ctx;return provider_live && generation==17; }
static bool provider_version(void *ctx,uint32_t generation,uint32_t *version)
{ assert(provider_owned(ctx,generation));*version=0x400;return true; }
static void production_provider(void)
{
    static uint8_t file[8192];uint32_t n=vxd_model_build(file,0);struct le_info info;const char *why=0;
    assert(le_parse(&info,file,n,0x1000,&why));vm_w32(file+info.data_pages+0x0e,0x097c0000);
    const struct ndis_vxd_provider provider={.generation=17,.owned=provider_owned,.card_version=provider_version};
    const struct ntimage_platform p={.memory={.allocate=allocate,.release=release},.resident=resident,.record=record,
        .image_budget=NDIS_IMAGE_LIMIT,.user_host=true,.user_import=user_import,.flag_table=&flag_table,
        .flag_workspace=&flag_workspace,.seal_code=seal_code,.vxd_provider=&provider};
    struct ntimage image={0};flag_table=(struct ndis_flag_table){0};provider_live=true;
    assert(ntimage_load(&image,file,n,"provider-model.vxd",&p));
    assert(image.pe.base==0x400000 && image.pe.image[0x100c]==0xcc && image.pe.image[0x100d]==0x20 &&
           pe_u32(image.pe.image+0x100e)==0x097c0000); /* service DWORD is not a HIGHLOW address */
    assert(ntimage_unload(&image));memset(&image,0,sizeof(image));provider_live=false;
    assert(!ntimage_load(&image,file,n,"provider-model.vxd",&p) && !strcmp(image.error.reason,"vxd-links-not-provided"));
    assert(!live);puts("PASS VxD provider model: production binding, unrelocated register service, absent/stale owner refused; no real VM/socket execution");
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
    struct dirent *e; unsigned files = 0, parsed = 0, nic_seen = 0, nic_mac = 0, nic_served = 0, nic_loaded = 0, lines = 0;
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
                if(!c.missing) {
                    /* Import resolution alone does not establish that the
                     * converted image survives the real flag/sealing loader.
                     * Prepare every eligible original without executing it. */
                    flag_table=(struct ndis_flag_table){0};records=0;
                    struct ntimage_platform p={.memory={.allocate=allocate,.release=release},.resident=resident,.record=record,
                        .image_budget=NDIS_IMAGE_LIMIT,.user_host=true,.user_import=user_import,.flag_table=&flag_table,
                        .flag_workspace=&flag_workspace,.seal_code=seal_code};
                    struct ntimage image={0};
                    if(ntimage_load(&image,b,(uint32_t)size,e->d_name,&p)) {
                        uint32_t entry,exit;
                        assert(vxd_routines(image.pe.image,image.pe.size,&entry,&exit) && entry==image.pe.entry);
                        preserved(b,(uint32_t)size,&image);
                        nic_loaded++;assert(ntimage_unload(&image));
                        fprintf(log,"PREPARED %s\n",e->d_name);
                    } else fprintf(log,"PREPARE-REFUSED %s %s rva=%08x\n",e->d_name,image.error.reason,image.scan_rva);
                }
            }
        } else if (lines++ < 4096) fprintf(log, "LE %s %s%s\n", e->d_name, ok ? "parsed " : "refused ", ok ? l.module : why);
        free(b);
        assert(!live);
    }
    closedir(dir);
    fprintf(log, "TOTAL files %u parsed %u nic %u mac %u served %u prepared %u\n", files, parsed, nic_seen, nic_mac, nic_served,nic_loaded);
    fclose(log);
    assert(files >= 200 && parsed + 8 >= files && nic_seen >= 30);
    /* Every adapter retains its actual full-MAC classification. Newly
     * served links affect the measured count, not the expected answer. */
    assert(nic_mac == nic_seen);
    assert(nic_loaded == nic_served); /* every import-served original must prepare */
    printf("PASS round 33 Windows 98 SE VxDs: %u LE files, %u parsed, %u NIC VxDs, %u NDIS 3 full MAC drivers, %u served\n",
           files, parsed, nic_seen, nic_mac, nic_served);
    printf("Windows 98 SE original NICs prepared through the production loader: %u of %u import-served (no execution)\n",nic_loaded,nic_served);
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
    model_instruction_boundaries();
    model_refusals();
    static uint8_t model[8192];
    uint32_t n = vxd_model_build(model, 0);
    fuzz(model, n, 30000, "model");
    production_loader();
    production_provider();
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
