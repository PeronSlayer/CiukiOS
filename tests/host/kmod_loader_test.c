/* fx-kmod K1: the module ELF loader core (core/kmod_elf.c) and the manifest
 * parser (core/kmod_manifest.c) on the fixture module that make_fixture.py
 * builds with the kernel CFLAGS and ld.lld -r (docs/design/kernel-modules.md
 * section 6 "kmod_loader_test.c"): the valid module, every KM2/KM5/KM9
 * refusal, the checked bounds of review finding 3, the meta agreement, an
 * independent relocation oracle and a bounded mutation loop (fixed seeds,
 * byte flips and truncations). ASan/UBSan.
 * Usage: kmod_loader_test <FIXTURE.CKM>
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kmod.h>
#include "../../src/kernel/core/kmod_elf.c"
#include "../../src/kernel/core/kmod_manifest.c"

static unsigned checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { printf("FAIL kmod_loader:%d %s\n", __LINE__, #x); failures++; } } while (0)

#include "kmod/fixture_tables.h"

static uint8_t *file;
static uint32_t file_size;
static uint8_t *work;
#define RO_VA 0xc1000000u
#define RW_VA 0xc2400000u

/* ---- Manifest fixture ---- */
struct manifest_opts { const char *id, *name, *attempt0; uint16_t device1; uint32_t providers; };
static _Alignas(8) uint8_t manifest_blob[4096];
static struct kmod_manifest manifest;
static uint32_t build_manifest(const struct manifest_opts *o)
{
    memset(manifest_blob, 0, sizeof(manifest_blob));
    struct kmod_manifest_header *h = (void *)manifest_blob;
    uint32_t mo = sizeof(*h), po = mo + sizeof(struct kmod_manifest_module);
    uint32_t dof = po + sizeof(struct kmod_manifest_provider), co = dof + 2 * sizeof(struct kmod_manifest_device);
    *h = (struct kmod_manifest_header){ .magic = KMOD_MANIFEST_MAGIC, .version = KMOD_MANIFEST_VERSION,
        .size = co, .module_count = 1, .provider_count = 1, .device_count = 2, .companion_count = 0,
        .exports_version = kmod_exports_version, .layout_version = kmod_layout_version,
        .module_offset = mo, .provider_offset = po, .device_offset = dof, .companion_offset = co };
    struct kmod_manifest_module *m = (void *)(manifest_blob + mo);
    strcpy(m->name, "FIXTURE.CKM");
    m->class_id = CKM_DISPLAY; m->file_size = file_size; m->ro_pages = 1; m->rw_pages = 1;
    m->first_provider = 0; m->provider_count = o->providers ? o->providers : 1;
    m->first_device = 0; m->device_count = 2;
    struct kmod_manifest_provider *p = (void *)(manifest_blob + po);
    snprintf(p->id, sizeof(p->id), "%s", o->id ? o->id : "fixture");
    snprintf(p->name, sizeof(p->name), "%s", o->name ? o->name : "Fixture Display");
    snprintf(p->attempt_files[0], sizeof(p->attempt_files[0]), "%s", o->attempt0 ? o->attempt0 : "accel-fixture.cfg");
    p->class_id = CKM_DISPLAY;
    struct kmod_manifest_device *d = (void *)(manifest_blob + dof);
    d[0] = (struct kmod_manifest_device){ .kind = CKM_META_PCI, .vendor = 0x1013, .device = 0x00a0,
        .subvendor = 0xffff, .subdevice = 0xffff, .class_code = 3, .class_mask = 255 };
    d[1] = d[0];
    d[1].device = o->device1 ? o->device1 : 0x00b8;
    return co;
}

/* ---- Helpers ---- */
static uint32_t rd(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static uint32_t shoff(const uint8_t *f) { return rd(f + 32); }
static uint32_t shnum(const uint8_t *f) { return f[48] | f[49] << 8; }
static uint8_t *shdr(uint8_t *f, uint32_t i) { return f + shoff(f) + i * 40; }
static const char *secname(const uint8_t *f, uint32_t i)
{
    uint32_t strndx = f[50] | f[51] << 8;
    const uint8_t *s = f + shoff(f) + strndx * 40;
    return (const char *)f + rd(s + 16) + rd(f + shoff(f) + i * 40);
}
static int section(uint8_t *f, const char *name)
{
    for (uint32_t i = 0; i < shnum(f); i++) if (!strcmp(secname(f, i), name)) return (int)i;
    return -1;
}
static uint8_t *symbol(uint8_t *f, const char *name)
{
    int st = section(f, ".symtab");
    uint8_t *s = shdr(f, (uint32_t)st), *strs = shdr(f, rd(s + 24));
    for (uint32_t off = 16; off < rd(s + 20); off += 16) {
        uint8_t *y = f + rd(s + 16) + off;
        if (!strcmp((const char *)f + rd(strs + 16) + rd(y), name)) return y;
    }
    return 0;
}
static void reset(void) { memcpy(work, file, file_size); }

static void report_cb(const char *name, enum kmod_reason r, void *ctx)
{ (void)r; unsigned *n = ctx; (*n)++; (void)name; }

struct loaded {
    struct kmod_elf elf;
    struct kmod_error err;
    struct kmod_info_copy info;
    uint8_t *ro, *rw;
    int stage;  /* 0 ok; 6 check; 8 imports; 9 layout; 10 place; 11 validate */
};
static bool exported_code(uint32_t va, void *ctx) { (void)ctx; return fixture_exported_code(va); }
static struct kmod_validate_ctx vctx(const uint8_t *ro)
{
    return (struct kmod_validate_ctx){ .manifest = &manifest, .module = 0, .ro_va = RO_VA, .rw_va = RW_VA,
        .ro_buf = ro, .schemas = kmod_schemas, .schema_count = kmod_schema_count, .class_schema = kmod_class_schema,
        .exports_version = kmod_exports_version, .layout_version = kmod_layout_version, .exported_code = exported_code };
}
static const struct ckm_export *lookup_all(const char *n, void *c) { return kmod_export_find(n, c); }
static const char *hidden;
static const struct ckm_export *lookup_hiding(const char *n, void *c)
{ return hidden && !strcmp(n, hidden) ? 0 : kmod_export_find(n, c); }

/* Steps 6-11 on `f`; buffers stay allocated in *l until release(). */
static int load_steps(const uint8_t *f, uint32_t size, struct loaded *l, kmod_export_lookup_fn lookup,
                      bool (*patch)(struct loaded *))
{
    memset(l, 0, sizeof(*l));
    if (kmod_elf_check(f, size, &l->elf, &l->err)) return l->stage = 6;
    unsigned reported = 0;
    if (kmod_elf_imports(&l->elf, lookup, 0, report_cb, &reported, &l->err)) return l->stage = 8;
    if (l->elf.ro_pages > 64 || l->elf.rw_pages > 64) return l->stage = 9;
    l->ro = calloc(l->elf.ro_pages ? l->elf.ro_pages : 1, 4096);
    l->rw = calloc(l->elf.rw_pages ? l->elf.rw_pages : 1, 4096);
    if (kmod_elf_place(&l->elf, RO_VA, l->ro, RW_VA, l->rw, lookup, 0, &l->err)) return l->stage = 10;
    if (patch && !patch(l)) return l->stage = 99;
    struct kmod_validate_ctx v = vctx(l->ro);
    if (kmod_elf_validate(&l->elf, &v, &l->info, &l->err)) return l->stage = 11;
    return l->stage = 0;
}
static void release(struct loaded *l) { free(l->ro); free(l->rw); l->ro = l->rw = 0; }

/* Independent oracle: S+A and S+A-P from the raw file, for every REL entry. */
static uint32_t oracle_symbol(uint32_t index, const struct kmod_elf *e)
{
    int st = section(work, ".symtab");
    uint8_t *s = shdr(work, (uint32_t)st), *strs = shdr(work, rd(s + 24));
    uint8_t *y = work + rd(s + 16) + index * 16;
    uint16_t ndx = y[14] | y[15] << 8;
    if (!ndx) {
        const struct ckm_export *x = kmod_export_find((const char *)work + rd(strs + 16) + rd(y), 0);
        return x ? (uint32_t)(uintptr_t)x->addr : 0;
    }
    if (ndx == 0xfff1) return rd(y + 4);
    return (e->place[ndx].run == 1 ? RO_VA : RW_VA) + e->place[ndx].offset + rd(y + 4);
}
static void relocation_oracle(void)
{
    reset();
    struct loaded l;
    CHECK(!load_steps(work, file_size, &l, lookup_all, 0));
    unsigned seen = 0;
    for (uint32_t i = 1; i < shnum(work); i++) {
        uint8_t *r = shdr(work, i);
        if (rd(r + 4) != 9) continue;
        uint32_t target = rd(r + 28);
        const struct kmod_section_place *t = &l.elf.place[target];
        uint8_t *tsec = shdr(work, target);
        for (uint32_t off = 0; off < rd(r + 20); off += 8) {
            uint8_t *q = work + rd(r + 16) + off;
            uint32_t where = rd(q), info = rd(q + 4), type = info & 255;
            uint32_t addend = rd(work + rd(tsec + 16) + where);
            uint32_t S = oracle_symbol(info >> 8, &l.elf), P = (t->run == 1 ? RO_VA : RW_VA) + t->offset + where;
            uint32_t want = type == 1 ? addend + S : addend + S - P;
            const uint8_t *got = (t->run == 1 ? l.ro : l.rw) + t->offset + where;
            CHECK(rd(got) == want);
            seen++;
        }
    }
    CHECK(seen == l.elf.relocations && seen > 10);
    /* The provider record: klog in .log, module text in .probe, RO strings. */
    uint32_t ops = l.info.provider_ops[0];
    CHECK(ops >= RO_VA && ops < RO_VA + l.elf.ro_bytes);
    const uint8_t *drv = l.ro + (ops - RO_VA);
    CHECK(rd(drv + 44) == KLOG);
    CHECK(rd(drv + 20) >= RO_VA && rd(drv + 20) < RO_VA + l.elf.text_bytes);
    CHECK(!strcmp((const char *)l.ro + (rd(drv) - RO_VA), "fixture"));
    CHECK(l.info.init >= RO_VA && l.info.init < RO_VA + l.elf.text_bytes && l.info.exit);
    CHECK(!strcmp(l.info.name, "FIXTURE.CKM") && l.info.provider_count == 1);
    CHECK(l.elf.text_bytes <= l.elf.ro_bytes && l.elf.ro_pages == 1 && l.elf.rw_pages == 1);
    CHECK(l.elf.imports == 9);
    release(&l);
}

/* ---- Refusals ---- */
static void expect(int stage, enum kmod_reason reason, const char *what, struct loaded *l)
{
    if (l->stage != stage || l->err.reason != reason)
        printf("  case %s: stage %d reason %s field=%s (want stage %d %s)\n", what, l->stage,
               kmod_reason_name(l->err.reason), l->err.field, stage, kmod_reason_name(reason));
    CHECK(l->stage == stage && l->err.reason == reason);
    release(l);
}
#define REFUSE(stage, reason, what, mutate) do { reset(); mutate; struct loaded l_; \
    load_steps(work, file_size, &l_, lookup_all, 0); expect(stage, reason, what, &l_); } while (0)

/* The fixture encodes records independently of the production builder. */
static uint8_t *long_crc(const char *name)
{
    uint8_t *s = shdr(work, (uint32_t)section(work, ".ckm.versions_ext"));
    uint8_t *p = work + rd(s + 16), *end = p + rd(s + 20);
    while (p < end) {
        if (!strcmp((const char *)p + 4, name)) return p;
        p += 4 + strlen((const char *)p + 4) + 1;
    }
    return 0;
}
struct long_report_context { const char *name; enum kmod_reason reason; unsigned count; };
static void long_report(const char *name, enum kmod_reason reason, void *ctx)
{
    struct long_report_context *c = ctx;
    CHECK(!strcmp(name, c->name)); /* reporting receives the full name, including byte 200 */
    CHECK(reason == c->reason);
    c->count++;
}
static void extended_cases(void)
{
    unsigned boundaries = 0;
    for (uint32_t i = 0; i < kmod_exports_count; i++) {
        const char *name = kmod_exports[i].name;
        size_t len = strlen(name);
        if (len < 59) continue;
        CHECK(len == 59 || len == 60 || len == 61 || len == 200);
        boundaries++;
        if (len == 59) continue; /* the valid mixed fixture checks the fixed record */
        for (unsigned mode = 0; mode < 3; mode++) {
            reset();
            uint8_t *crc = long_crc(name);
            CHECK(crc != 0);
            if (!crc) continue;
            if (mode == 0) wr(crc, rd(crc) ^ 1u);
            if (mode == 1) hidden = name;
            if (mode == 2) crc[4 + len - 1] = 'z'; /* same prefix, different final byte */
            struct loaded l;
            load_steps(work, file_size, &l, lookup_hiding, 0);
            enum kmod_reason reason = mode == 1 ? KMOD_R_IMPORT_MISSING : KMOD_R_IMPORT_VERSION;
            CHECK(l.stage == 8 && l.err.reason == reason && l.err.missing == 1);
            CHECK(l.err.symbol[sizeof(l.err.symbol) - 1] == 0);
            CHECK(strlen(l.err.symbol) == sizeof(l.err.symbol) - 1);
            CHECK(!memcmp(l.err.symbol, name, sizeof(l.err.symbol) - 1));
            if (mode == 1) CHECK(l.err.error == -2);
            struct long_report_context c = { .name = name, .reason = reason };
            struct kmod_error err = {0};
            CHECK(kmod_elf_imports(&l.elf, lookup_hiding, 0, long_report, &c, &err) != 0);
            CHECK(c.count == 1);
            hidden = 0;
            release(&l);
        }
    }
    CHECK(boundaries == 4);
    REFUSE(8, KMOD_R_IMPORT_VERSION, "extended versions absent",
           wr(shdr(work, (uint32_t)section(work, ".ckm.versions_ext")) + 20, 0));
    REFUSE(6, KMOD_R_ELF_SECTION, "extended CRC truncated",
           wr(shdr(work, (uint32_t)section(work, ".ckm.versions_ext")) + 20, 3));
    REFUSE(6, KMOD_R_ELF_SECTION, "extended name truncated",
           wr(shdr(work, (uint32_t)section(work, ".ckm.versions_ext")) + 20, 64));
    REFUSE(6, KMOD_R_ELF_SECTION, "extended name not terminated", {
        uint8_t *s = shdr(work, (uint32_t)section(work, ".ckm.versions_ext"));
        work[rd(s + 16) + rd(s + 20) - 1] = 'x'; });
    REFUSE(6, KMOD_R_ELF_SECTION, "extended short name", {
        uint8_t *s = shdr(work, (uint32_t)section(work, ".ckm.versions_ext"));
        work[rd(s + 16) + 4 + 59] = 0; });
    REFUSE(6, KMOD_R_ELF_SECTION, "extended duplicate section", {
        uint8_t *s = shdr(work, (uint32_t)section(work, ".ckm.versions_ext"));
        memcpy(shdr(work, (uint32_t)section(work, ".ckm.meta")), s, 40); });
    REFUSE(6, KMOD_R_ELF_SECTION, "extended allocated section",
           wr(shdr(work, (uint32_t)section(work, ".ckm.versions_ext")) + 8, 2));
    REFUSE(6, KMOD_R_ELF_SECTION, "extended nobits section",
           wr(shdr(work, (uint32_t)section(work, ".ckm.versions_ext")) + 4, 8));
    REFUSE(6, KMOD_R_ELF_SECTION, "extended duplicate names", {
        uint8_t *s = shdr(work, (uint32_t)section(work, ".ckm.versions_ext"));
        uint8_t *p = work + rd(s + 16);
        wr(p, 1); memset(p + 4, 'x', 60); p[64] = 0;
        memcpy(p + 65, p, 65); wr(s + 20, 130); });
    REFUSE(6, KMOD_R_ELF_SECTION, "extended names out of order", {
        uint8_t *s = shdr(work, (uint32_t)section(work, ".ckm.versions_ext"));
        work[rd(s + 16) + 4] = 'z'; });
}

static uint8_t *reloc_entry(const char *rel_section, unsigned n)
{
    int i = section(work, rel_section);
    return i < 0 ? 0 : work + rd(shdr(work, (uint32_t)i) + 16) + n * 8;
}

/* Validation patches operate on the relocated RO run (step 11 reads it). */
static uint32_t driver_off(struct loaded *l)
{
    uint32_t d = RO_VA + l->elf.place[l->elf.info].offset + l->elf.descriptor_offset;
    uint32_t prov = rd(l->ro + (d - RO_VA) + CKM_INFO_OFF_PROVIDERS);
    return rd(l->ro + (prov - RO_VA) + CKM_PROVIDER_OFF_OPS) - RO_VA;
}
static uint32_t descriptor_off(struct loaded *l)
{ return l->elf.place[l->elf.info].offset + l->elf.descriptor_offset; }
static bool p_code_rw(struct loaded *l) { wr(l->ro + driver_off(l) + 20, RW_VA + 4); return true; }
static bool p_code_rodata(struct loaded *l) { wr(l->ro + driver_off(l) + 20, RO_VA + l->elf.text_bytes + 4); return true; }
static bool p_code_kernel_data(struct loaded *l) { wr(l->ro + driver_off(l) + 44, 0xc0300020u); return true; }
static bool p_string_unterminated(struct loaded *l)
{
    uint32_t last = l->elf.ro_pages * 4096 - 1;
    memset(l->ro + l->elf.ro_bytes, 'A', l->elf.ro_pages * 4096 - l->elf.ro_bytes);
    l->elf.ro_bytes = l->elf.ro_pages * 4096;   /* the run's tail is part of RO */
    wr(l->ro + driver_off(l) + 4, RO_VA + last);
    return true;
}
static bool p_string_rw(struct loaded *l) { wr(l->ro + driver_off(l) + 4, RW_VA); return true; }
static bool p_count9(struct loaded *l) { wr(l->ro + descriptor_off(l) + CKM_INFO_OFF_COUNT, 9); return true; }
static bool p_count_max(struct loaded *l) { wr(l->ro + descriptor_off(l) + CKM_INFO_OFF_COUNT, 0xffffffffu); return true; }
static bool p_providers_out(struct loaded *l) { wr(l->ro + descriptor_off(l) + CKM_INFO_OFF_PROVIDERS, RW_VA); return true; }
static bool p_providers_misaligned(struct loaded *l)
{ uint8_t *f = l->ro + descriptor_off(l) + CKM_INFO_OFF_PROVIDERS; wr(f, rd(f) + 2); return true; }
static bool p_ops_out(struct loaded *l)
{
    uint32_t prov = rd(l->ro + descriptor_off(l) + CKM_INFO_OFF_PROVIDERS) - RO_VA;
    wr(l->ro + prov + CKM_PROVIDER_OFF_OPS, RO_VA + l->elf.ro_bytes - 8);
    return true;
}
static bool p_ops_misaligned(struct loaded *l)
{
    uint32_t prov = rd(l->ro + descriptor_off(l) + CKM_INFO_OFF_PROVIDERS) - RO_VA;
    wr(l->ro + prov + CKM_PROVIDER_OFF_OPS, rd(l->ro + prov + CKM_PROVIDER_OFF_OPS) + 1);
    return true;
}
static bool p_provider_class(struct loaded *l)
{
    uint32_t prov = rd(l->ro + descriptor_off(l) + CKM_INFO_OFF_PROVIDERS) - RO_VA;
    wr(l->ro + prov + CKM_PROVIDER_OFF_CLASS, CKM_AUDIO);
    return true;
}
static bool p_no_exit(struct loaded *l) { wr(l->ro + descriptor_off(l) + CKM_INFO_OFF_EXIT, 0); return true; }
static bool p_init_rodata(struct loaded *l) { wr(l->ro + descriptor_off(l) + CKM_INFO_OFF_INIT, RO_VA + l->elf.ro_bytes - 4); return true; }
static bool p_magic(struct loaded *l) { wr(l->ro + descriptor_off(l), 0x12345678); return true; }
static bool p_name(struct loaded *l) { l->ro[descriptor_off(l) + CKM_INFO_OFF_NAME] = 'G'; return true; }
static bool p_exports(struct loaded *l) { wr(l->ro + descriptor_off(l) + CKM_INFO_OFF_EXPORTS, 1); return true; }
static bool p_layout(struct loaded *l) { wr(l->ro + descriptor_off(l) + CKM_INFO_OFF_LAYOUT, 1); return true; }
static bool p_match_count(struct loaded *l) { wr(l->ro + driver_off(l) + 12, 1000000); return true; }
static bool p_matches_null(struct loaded *l) { wr(l->ro + driver_off(l) + 8, 0); return true; }
static bool p_nested(struct loaded *l)
{
    uint32_t modes = rd(l->ro + driver_off(l) + 24) - RO_VA;
    wr(l->ro + modes, RW_VA + 16);              /* modes->begin into the RW run */
    return true;
}
static bool p_mask(struct loaded *l) { wr(l->ro + driver_off(l) + 40, 1); return true; }
#define VREFUSE(reason, field_, patch) do { reset(); struct loaded l_; \
    load_steps(work, file_size, &l_, lookup_all, patch); \
    if (field_ && strcmp(l_.err.field, field_)) printf("  %s: field %s\n", #patch, l_.err.field); \
    CHECK(!field_ || !strcmp(l_.err.field, field_)); expect(11, reason, #patch, &l_); } while (0)

static void refusals(void)
{
    /* KM2/KM5 header. */
    REFUSE(6, KMOD_R_ELF_HEADER, "ident", work[1] = 'X');
    REFUSE(6, KMOD_R_ELF_HEADER, "class", work[4] = 2);
    REFUSE(6, KMOD_R_ELF_HEADER, "data", work[5] = 2);
    REFUSE(6, KMOD_R_ELF_HEADER, "machine", work[18] = 62);
    REFUSE(6, KMOD_R_ELF_HEADER, "type", work[16] = 2);
    REFUSE(6, KMOD_R_ELF_HEADER, "phnum", work[44] = 1);
    REFUSE(6, KMOD_R_ELF_HEADER, "ehsize", work[40] = 64);
    REFUSE(6, KMOD_R_ELF_HEADER, "shentsize", work[46] = 64);
    REFUSE(6, KMOD_R_ELF_HEADER, "shoff overflow", wr(work + 32, 0xffffffd0u));
    REFUSE(6, KMOD_R_ELF_HEADER, "shstrndx", work[50] = 200);
    REFUSE(6, KMOD_R_ELF_HEADER, "shnum", work[48] = 0; work[49] = 0);
    /* Sections. */
    REFUSE(6, KMOD_R_ELF_SECTION, "rela", wr(shdr(work, (uint32_t)section(work, ".rel.text")) + 4, 4));
    REFUSE(6, KMOD_R_WX_SECTION, "w|x", wr(shdr(work, (uint32_t)section(work, ".text")) + 8, 7));
    REFUSE(6, KMOD_R_ELF_SECTION, "tls", wr(shdr(work, (uint32_t)section(work, ".bss")) + 8, 3 | 0x400));
    REFUSE(6, KMOD_R_ELF_SECTION, "group", wr(shdr(work, (uint32_t)section(work, ".ckm.meta")) + 4, 17));
    REFUSE(6, KMOD_R_ELF_SECTION, "init_array", wr(shdr(work, (uint32_t)section(work, ".ckm.meta")) + 4, 14));
    REFUSE(6, KMOD_R_ELF_SECTION, "writable rodata", wr(shdr(work, (uint32_t)section(work, ".rodata")) + 8, 3));
    REFUSE(6, KMOD_R_ELF_SECTION, "alloc meta", wr(shdr(work, (uint32_t)section(work, ".ckm.meta")) + 8, 2));
    REFUSE(6, KMOD_R_ELF_SECTION, "alignment", wr(shdr(work, (uint32_t)section(work, ".text")) + 32, 8192));
    REFUSE(6, KMOD_R_ELF_SECTION, "alignment not pow2", wr(shdr(work, (uint32_t)section(work, ".text")) + 32, 12));
    REFUSE(6, KMOD_R_ELF_SECTION, "offset overflow",
           wr(shdr(work, (uint32_t)section(work, ".text")) + 16, 0xfffffff0u));
    REFUSE(6, KMOD_R_ELF_SECTION, "size past file", wr(shdr(work, (uint32_t)section(work, ".text")) + 20, file_size));
    REFUSE(6, KMOD_R_ELF_SECTION, "sh_link", wr(shdr(work, (uint32_t)section(work, ".rel.text")) + 24, 250));
    REFUSE(6, KMOD_R_ELF_SECTION, "sh_info", wr(shdr(work, (uint32_t)section(work, ".rel.text")) + 28, 250));
    REFUSE(6, KMOD_R_ELF_SECTION, "symtab entsize", wr(shdr(work, (uint32_t)section(work, ".symtab")) + 36, 12));
    REFUSE(6, KMOD_R_ELF_SECTION, "rel entsize", wr(shdr(work, (uint32_t)section(work, ".rel.text")) + 36, 12));
    REFUSE(6, KMOD_R_ELF_SECTION, "section name", wr(shdr(work, 1), 0xffff));
    REFUSE(6, KMOD_R_ELF_SECTION, "eh_frame",
           { char *n = (char *)secname(work, (uint32_t)section(work, ".ckm.meta")); memcpy(n, ".eh_frame", 9); });
    REFUSE(6, KMOD_R_ELF_SECTION, "probes",
           { char *n = (char *)secname(work, (uint32_t)section(work, ".rodata")); memcpy(n, ".f1probes", 9); });
    REFUSE(6, KMOD_R_ELF_SECTION, "rel of meta",
           wr(shdr(work, (uint32_t)section(work, ".rel.text")) + 28, (uint32_t)section(work, ".ckm.meta")));
    /* Symbols. */
    REFUSE(6, KMOD_R_ELF_SYMBOL, "common", { uint8_t *y = symbol(work, "klog"); y[14] = 0xf2; y[15] = 0xff; });
    REFUSE(6, KMOD_R_ELF_SYMBOL, "reserved index", { uint8_t *y = symbol(work, "klog"); y[14] = 0x00; y[15] = 0xff; });
    REFUSE(6, KMOD_R_ELF_SYMBOL, "value outside", wr(symbol(work, "init") + 4, 0x10000));
    REFUSE(6, KMOD_R_ELF_SYMBOL, "size outside", wr(symbol(work, "init") + 8, 0x10000));
    REFUSE(6, KMOD_R_ELF_SYMBOL, "tls symbol", symbol(work, "klog")[12] = 0x16);
    REFUSE(6, KMOD_R_ELF_SYMBOL, "name", wr(symbol(work, "init"), 0xffffff));
    REFUSE(6, KMOD_R_DESCRIPTOR, "two globals",
           { uint8_t *y = symbol(work, "__stack_chk_fail"); y[12] = 0x12; y[14] = 1; y[15] = 0; wr(y + 4, 0); wr(y + 8, 1); });
    REFUSE(6, KMOD_R_DESCRIPTOR, "descriptor size", wr(symbol(work, "ckm_module") + 8, 48));
    REFUSE(6, KMOD_R_DESCRIPTOR, "descriptor weak", symbol(work, "ckm_module")[12] = 0x21);
    REFUSE(6, KMOD_R_DESCRIPTOR, "descriptor missing", memcpy((char *)work + rd(shdr(work, rd(shdr(work,
           (uint32_t)section(work, ".symtab")) + 24)) + 16) + rd(symbol(work, "ckm_module")), "ckm_modulX", 10));
    /* Relocations. */
    REFUSE(6, KMOD_R_RELOCATION_TYPE, "GOT32", { uint8_t *q = reloc_entry(".rel.text", 0); q[4] = 3; });
    REFUSE(6, KMOD_R_RELOCATION_TYPE, "R_386_16", { uint8_t *q = reloc_entry(".rel.text", 0); q[4] = 20; });
    REFUSE(6, KMOD_R_RELOCATION_TYPE, "TLS", { uint8_t *q = reloc_entry(".rel.text", 0); q[4] = 14; });
    REFUSE(6, KMOD_R_RELOCATION_RANGE, "r_offset fffffffe", wr(reloc_entry(".rel.text", 0), 0xfffffffeu));
    REFUSE(6, KMOD_R_RELOCATION_RANGE, "r_offset fffffffc", wr(reloc_entry(".rel.text", 0), 0xfffffffcu));
    REFUSE(6, KMOD_R_RELOCATION_RANGE, "r_offset end", wr(reloc_entry(".rel.text", 0),
           rd(shdr(work, (uint32_t)section(work, ".text")) + 20) - 3));
    REFUSE(6, KMOD_R_ELF_SYMBOL, "symbol 0", { uint8_t *q = reloc_entry(".rel.text", 0); q[5] = q[6] = q[7] = 0; });
    REFUSE(6, KMOD_R_ELF_SYMBOL, "symbol index", { uint8_t *q = reloc_entry(".rel.text", 0); q[5] = 0xff; q[6] = 0x7f; });
    /* Imports (step 8). */
    reset();
    {
        struct loaded l;
        hidden = "klog";
        load_steps(work, file_size, &l, lookup_hiding, 0);
        hidden = 0;
        CHECK(l.stage == 8 && l.err.reason == KMOD_R_IMPORT_MISSING && !strcmp(l.err.symbol, "klog") &&
              l.err.missing == 1 && l.err.error == -2);
        release(&l);
    }
    REFUSE(8, KMOD_R_IMPORT_VERSION, "version mismatch", {
        uint8_t *v = work + rd(shdr(work, (uint32_t)section(work, ".ckm.versions")) + 16);
        wr(v, rd(v) ^ 1); });
    REFUSE(8, KMOD_R_IMPORT_VERSION, "version record missing", {
        uint8_t *v = work + rd(shdr(work, (uint32_t)section(work, ".ckm.versions")) + 16);
        v[4] = 'X'; });
    REFUSE(8, KMOD_R_IMPORT_VERSION, "versions section empty",
           wr(shdr(work, (uint32_t)section(work, ".ckm.versions")) + 20, 0));
    /* Step 11: the relocated descriptor. */
    VREFUSE(KMOD_R_SCHEMA, "fake_driver.probe", p_code_rw);
    VREFUSE(KMOD_R_SCHEMA, "fake_driver.probe", p_code_rodata);
    VREFUSE(KMOD_R_SCHEMA, "fake_driver.log", p_code_kernel_data);
    VREFUSE(KMOD_R_SCHEMA, "fake_driver.name", p_string_unterminated);
    VREFUSE(KMOD_R_SCHEMA, "fake_driver.name", p_string_rw);
    VREFUSE(KMOD_R_SCHEMA, "fake_driver.matches", p_match_count);
    VREFUSE(KMOD_R_SCHEMA, "fake_driver.matches", p_matches_null);
    VREFUSE(KMOD_R_SCHEMA, "fake_modes.begin", p_nested);
    VREFUSE(KMOD_R_PROVIDER, "providers", p_count9);
    VREFUSE(KMOD_R_PROVIDER, "providers", p_count_max);
    VREFUSE(KMOD_R_PROVIDER, "providers", p_providers_out);
    VREFUSE(KMOD_R_PROVIDER, "providers", p_providers_misaligned);
    VREFUSE(KMOD_R_PROVIDER, "provider", p_ops_out);
    VREFUSE(KMOD_R_PROVIDER, "provider", p_ops_misaligned);
    VREFUSE(KMOD_R_PROVIDER, "provider", p_provider_class);
    VREFUSE(KMOD_R_DESCRIPTOR, "exit", p_no_exit);
    VREFUSE(KMOD_R_DESCRIPTOR, "init", p_init_rodata);
    VREFUSE(KMOD_R_CONTRACT, "header", p_magic);
    VREFUSE(KMOD_R_CONTRACT, "name", p_name);
    VREFUSE(KMOD_R_EXPORTS_VERSION, NULL, p_exports);
    VREFUSE(KMOD_R_LAYOUT_VERSION, NULL, p_layout);
    VREFUSE(KMOD_R_META, "attempt_3d_mask", p_mask);
    /* Meta agreement against the manifest. */
    struct { struct manifest_opts o; const char *field; } meta[] = {
        { { .id = "fixturx" }, "id" }, { { .name = "Other Display" }, "name" },
        { { .attempt0 = "accel-other.cfg" }, "attempt_files" }, { { .device1 = 0x00a4 }, "matches" },
    };
    for (unsigned i = 0; i < sizeof(meta) / sizeof(meta[0]); i++) {
        build_manifest(&meta[i].o);
        CHECK(kmod_manifest_parse(manifest_blob, sizeof(manifest_blob), &manifest));
        reset();
        struct loaded l;
        load_steps(work, file_size, &l, lookup_all, 0);
        CHECK(l.stage == 11 && l.err.reason == KMOD_R_META && !strcmp(l.err.field, meta[i].field));
        release(&l);
    }
    build_manifest(&(struct manifest_opts){ .providers = 2 });
    manifest.modules = (const void *)(manifest_blob + sizeof(struct kmod_manifest_header));
    reset();
    {
        struct loaded l;
        load_steps(work, file_size, &l, lookup_all, 0);
        CHECK(l.stage == 11 && l.err.reason == KMOD_R_PROVIDER);   /* count differs from the manifest */
        release(&l);
    }
    build_manifest(&(struct manifest_opts){0});
    CHECK(kmod_manifest_parse(manifest_blob, sizeof(manifest_blob), &manifest));
}

static void manifest_cases(void)
{
    uint32_t size = build_manifest(&(struct manifest_opts){0});
    struct kmod_manifest m;
    CHECK(kmod_manifest_parse(manifest_blob, size, &m) && m.header->module_count == 1);
    CHECK(kmod_manifest_module_find(&m, "FIXTURE.CKM") == 0 && kmod_manifest_module_find(&m, "FIXTURE.CK") == -1);
    CHECK(kmod_manifest_provider_find(&m, CKM_DISPLAY, "fixture") == 0 &&
          kmod_manifest_provider_find(&m, CKM_AUDIO, "fixture") == -1);
    CHECK(!kmod_manifest_parse(manifest_blob, size - 1, &m) && !m.header);
    struct kmod_manifest_header *h = (void *)manifest_blob;
    h->magic ^= 1; CHECK(!kmod_manifest_parse(manifest_blob, size, &m)); h->magic ^= 1;
    h->version = 2; CHECK(!kmod_manifest_parse(manifest_blob, size, &m)); h->version = 1;
    h->provider_count = 0x40000000u; CHECK(!kmod_manifest_parse(manifest_blob, size, &m)); h->provider_count = 1;
    h->device_offset = 0xfffffff0u; CHECK(!kmod_manifest_parse(manifest_blob, size, &m));
    build_manifest(&(struct manifest_opts){0});
    struct kmod_manifest_provider *p = (void *)(manifest_blob + h->provider_offset);
    p->id[0] = 'A'; CHECK(!kmod_manifest_parse(manifest_blob, size, &m)); p->id[0] = 'f';
    memset(p->name, 'x', sizeof(p->name)); CHECK(!kmod_manifest_parse(manifest_blob, size, &m));
    build_manifest(&(struct manifest_opts){0});
    struct kmod_manifest_device *d = (void *)(manifest_blob + h->device_offset);
    d[1].provider = 5; CHECK(!kmod_manifest_parse(manifest_blob, size, &m));
    build_manifest(&(struct manifest_opts){0});
    CHECK(kmod_manifest_parse(manifest_blob, size, &manifest));
}

/* Bounded mutation loop: every case is refused or loads; ASan/UBSan watch. */
static uint32_t rng;
static uint32_t next(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static void mutations(void)
{
    static const uint32_t seeds[] = { 1, 7, 42, 1998, 2004, 0xc1c1c1c1u, 0x5eed5eedu, 0x31415926u };
    unsigned loaded = 0, refused = 0;
    for (unsigned s = 0; s < sizeof(seeds) / sizeof(seeds[0]); s++) {
        rng = seeds[s];
        for (unsigned round = 0; round < 400; round++) {
            reset();
            uint32_t size = file_size;
            unsigned flips = 1 + next() % 6;
            for (unsigned k = 0; k < flips; k++) work[next() % file_size] ^= (uint8_t)(1u << (next() % 8));
            if (!(round % 7)) size = next() % file_size;
            uint8_t *copy = malloc(size ? size : 1);   /* ASan sees reads past a truncation */
            memcpy(copy, work, size);
            struct loaded l;
            if (load_steps(copy, size, &l, lookup_all, 0)) refused++; else loaded++;
            release(&l);
            free(copy);
        }
    }
    printf("mutations: %u loaded, %u refused\n", loaded, refused);
    CHECK(refused > 0 && loaded + refused == 8 * 400);
}

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: %s FIXTURE.CKM\n", argv[0]); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    fseek(f, 0, SEEK_END);
    file_size = (uint32_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    file = malloc(file_size);
    work = malloc(file_size);
    if (fread(file, 1, file_size, f) != file_size) return 2;
    fclose(f);
    CHECK(kmod_export_find("klog", 0) && !kmod_export_find("klo", 0) && !kmod_export_find("zz", 0));
    for (uint32_t i = 1; i < kmod_exports_count; i++) CHECK(strcmp(kmod_exports[i - 1].name, kmod_exports[i].name) < 0);
    manifest_cases();
    relocation_oracle();
    refusals();
    extended_cases();
    mutations();
    CHECK(!strcmp(kmod_reason_name(KMOD_R_IMPORT_VERSION), "import_version") &&
          !strcmp(kmod_reason_name(KMOD_REASONS), "unknown"));
    free(file);
    free(work);
    printf("kmod_loader: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
