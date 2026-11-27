/* fx-kmod K2: the loader's own checks over EVERY module a canonical kernel
 * build produced (docs/design/kernel-modules.md section 6, "Match coverage"
 * and the per-family "load" of directive K2). The production loader core
 * (core/kmod_elf.c) and manifest parser (core/kmod_manifest.c) run hosted:
 *   - KM9 step 4: each module file's size and SHA-256 equal its manifest
 *     record (lib/sha256.c);
 *   - steps 6-10: ELF checks, every import resolved by name and version in
 *     the build's export table (exports.tsv; addresses are stand-ins),
 *     relocation into a fake band, the RO/RW page counts of the manifest;
 *   - step 11: the descriptor, the providers, the schema walk over the
 *     build's generated kmod_schemas.c and the display meta agreement: each
 *     provider's id, name, attempt files, 3D mask, BAR and matches[] equal
 *     the manifest records that module.c declared (the loader refuses a load
 *     otherwise, so this is the build-time proof that every family's
 *     module.c equals its driver);
 *   - per module and provider, mutated manifests prove the agreement is
 *     checked: a changed device ID, a removed device record, a changed
 *     attempt file, BAR and 3D mask are each refused with their meta field;
 *   - a stale exports/layout version and a missing import are refused.
 * Usage: kmod_modules_test <build out dir> (modules/, kmod-generated/), with
 * modules_exports.h generated from exports.tsv by tests/host/test_kmod_built_modules.py,
 * which compiles and runs this program (KMOD_BUILD_OUT, default build/f0).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kmod.h>
#include "../../src/kernel/core/kmod_elf.c"
#include "../../src/kernel/core/kmod_manifest.c"

void sha256(const void *data, size_t n, uint8_t digest[32]);

static unsigned checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { printf("FAIL kmod_modules:%d %s\n", __LINE__, #x); failures++; } } while (0)

#define KMOD_HOST_EXPORT(n, a, v, k) { n, (const void *)(uintptr_t)(a), v, k },
const struct ckm_export kmod_exports[] = {
#include "modules_exports.h"
};
#undef KMOD_HOST_EXPORT
const uint32_t kmod_exports_count = sizeof(kmod_exports) / sizeof(kmod_exports[0]);
const uint32_t kmod_exports_version = KMOD_HOST_EXPORTS_VERSION, kmod_layout_version = KMOD_HOST_LAYOUT_VERSION;

#define RO_VA 0xc1000000u   /* inside the module band (KM6) */
#define RW_VA 0xc1400000u

static bool exported_code(uint32_t va, void *ctx)
{
    (void)ctx;
    for (uint32_t i = 0; i < kmod_exports_count; i++)
        if (kmod_exports[i].kind == CKM_EXPORT_CODE && (uint32_t)(uintptr_t)kmod_exports[i].addr == va) return true;
    return false;
}
static const char *hidden;
static const struct ckm_export *lookup(const char *n, void *c)
{ return hidden && !strcmp(n, hidden) ? 0 : kmod_export_find(n, c); }
static void report(const char *name, enum kmod_reason why, void *ctx) { (void)name; (void)why; (*(unsigned *)ctx)++; }

static uint8_t *slurp(const char *path, uint32_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(n > 0 ? (size_t)n : 1);
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(b); return 0; }
    fclose(f);
    *size = (uint32_t)n;
    return b;
}

struct run { struct kmod_elf elf; struct kmod_error err; struct kmod_info_copy info; uint8_t *ro, *rw; int stage; unsigned missing; };
/* Steps 6-11 of one module against `m` (stage 0 = loaded). */
static int load(const uint8_t *f, uint32_t size, const struct kmod_manifest *m, unsigned index, struct run *r,
                uint32_t ev, uint32_t lv)
{
    memset(r, 0, sizeof(*r));
    if (kmod_elf_check(f, size, &r->elf, &r->err)) return r->stage = 6;
    if (kmod_elf_imports(&r->elf, lookup, 0, report, &r->missing, &r->err)) return r->stage = 8;
    if (r->elf.ro_pages != m->modules[index].ro_pages || r->elf.rw_pages != m->modules[index].rw_pages) return r->stage = 9;
    r->ro = calloc(r->elf.ro_pages ? r->elf.ro_pages : 1, 4096);
    r->rw = calloc(r->elf.rw_pages ? r->elf.rw_pages : 1, 4096);
    if (kmod_elf_place(&r->elf, RO_VA, r->ro, RW_VA, r->rw, lookup, 0, &r->err)) return r->stage = 10;
    struct kmod_validate_ctx v = { .manifest = m, .module = index, .ro_va = RO_VA, .rw_va = RW_VA, .ro_buf = r->ro,
        .schemas = kmod_schemas, .schema_count = kmod_schema_count, .class_schema = kmod_class_schema,
        .exports_version = ev, .layout_version = lv, .exported_code = exported_code };
    if (kmod_elf_validate(&r->elf, &v, &r->info, &r->err)) return r->stage = 11;
    return r->stage = 0;
}
static void unload(struct run *r) { free(r->ro); free(r->rw); r->ro = r->rw = 0; }
static bool field_is(const struct run *r, const char *field)
{ return r->stage == 11 && r->err.reason == KMOD_R_META && !strcmp(r->err.field, field); }

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: %s <build out dir>\n", argv[0]); return 2; }
    char path[4096];
    snprintf(path, sizeof(path), "%s/modules/manifest.bin", argv[1]);
    uint32_t blob_size = 0;
    uint8_t *blob = slurp(path, &blob_size);
    CHECK(blob != 0);
    if (!blob) return 1;
    struct kmod_manifest m;
    CHECK(kmod_manifest_parse(blob, blob_size, &m));
    CHECK(m.header->exports_version == kmod_exports_version && m.header->layout_version == kmod_layout_version);
    unsigned loaded = 0, providers = 0, ids = 0, imports = 0, mutations = 0;
    for (unsigned i = 0; i < m.header->module_count; i++) {
        const struct kmod_manifest_module *mod = &m.modules[i];
        snprintf(path, sizeof(path), "%s/modules/%s", argv[1], mod->name);
        uint32_t size = 0;
        uint8_t *f = slurp(path, &size);
        CHECK(f != 0);
        if (!f) continue;
        uint8_t digest[32];
        sha256(f, size, digest);
        CHECK(size == mod->file_size && !memcmp(digest, mod->sha256, 32));
        struct run r;
        int stage = load(f, size, &m, i, &r, kmod_exports_version, kmod_layout_version);
        if (stage) printf("module %s: stage %d reason %u field=%s symbol=%s missing=%u\n", mod->name, stage,
                          (unsigned)r.err.reason, r.err.field, r.err.symbol, r.missing);
        CHECK(stage == 0);
        if (!stage) {
            loaded++;
            imports += r.elf.imports;
            CHECK(r.info.provider_count == mod->provider_count);
            CHECK(!r.info.init || r.info.exit);   /* KM3: exit with init */
        }
        unload(&r);
        providers += mod->provider_count;
        ids += mod->device_count;
        /* Versions and imports are checked for this module (KM4). */
        CHECK(load(f, size, &m, i, &r, kmod_exports_version ^ 1u, kmod_layout_version) == 11 &&
              r.err.reason == KMOD_R_EXPORTS_VERSION);
        unload(&r);
        CHECK(load(f, size, &m, i, &r, kmod_exports_version, kmod_layout_version ^ 1u) == 11 &&
              r.err.reason == KMOD_R_LAYOUT_VERSION);
        unload(&r);
        /* Hide one import that the module really uses: refused at step 8. */
        if (!stage && r.elf.imports) {
            struct run probe;
            load(f, size, &m, i, &probe, kmod_exports_version, kmod_layout_version);
            static char first[64];
            first[0] = 0;
            for (unsigned k = 0; k < kmod_exports_count && !first[0]; k++) {
                hidden = kmod_exports[k].name;
                struct run h;
                if (load(f, size, &m, i, &h, kmod_exports_version, kmod_layout_version) == 8)
                    snprintf(first, sizeof(first), "%s", kmod_exports[k].name);
                unload(&h);
            }
            hidden = 0;
            unload(&probe);
            CHECK(first[0] != 0);
        }
        /* The meta agreement of every provider, on a private manifest copy. */
        for (unsigned p = 0; p < mod->provider_count; p++) {
            uint8_t *copy = malloc(blob_size);
            struct kmod_manifest mc;
            unsigned pi = mod->first_provider + p, first_dev = UINT32_MAX;
            for (unsigned d = 0; d < mod->device_count; d++)
                if (m.devices[mod->first_device + d].provider == pi && m.devices[mod->first_device + d].kind == CKM_META_PCI) {
                    first_dev = mod->first_device + d; break;
                }
            CHECK(first_dev != UINT32_MAX);
            if (first_dev == UINT32_MAX) { free(copy); continue; }
            /* a changed device ID */
            memcpy(copy, blob, blob_size); CHECK(kmod_manifest_parse(copy, blob_size, &mc));
            ((struct kmod_manifest_device *)mc.devices)[first_dev].device ^= 0x0101u;
            load(f, size, &mc, i, &r, kmod_exports_version, kmod_layout_version);
            CHECK(field_is(&r, "matches")); unload(&r); mutations++;
            /* one record fewer: the provider's matches[] is longer than the manifest */
            memcpy(copy, blob, blob_size); CHECK(kmod_manifest_parse(copy, blob_size, &mc));
            ((struct kmod_manifest_device *)mc.devices)[first_dev].provider = pi + 100u;
            load(f, size, &mc, i, &r, kmod_exports_version, kmod_layout_version);
            CHECK(field_is(&r, "matches")); unload(&r); mutations++;
            /* the attempt file, the BAR, the 3D mask and the ID */
            memcpy(copy, blob, blob_size); CHECK(kmod_manifest_parse(copy, blob_size, &mc));
            struct kmod_manifest_provider *mp = (struct kmod_manifest_provider *)&mc.providers[pi];
            mp->attempt_files[0][0] = mp->attempt_files[0][0] ? (char)(mp->attempt_files[0][0] ^ 0x20) : 'x';
            load(f, size, &mc, i, &r, kmod_exports_version, kmod_layout_version);
            CHECK(field_is(&r, "attempt_files")); unload(&r); mutations++;
            memcpy(copy, blob, blob_size); CHECK(kmod_manifest_parse(copy, blob_size, &mc));
            mp = (struct kmod_manifest_provider *)&mc.providers[pi];
            mp->framebuffer_bar ^= 1u;
            load(f, size, &mc, i, &r, kmod_exports_version, kmod_layout_version);
            CHECK(field_is(&r, "framebuffer_bar")); unload(&r); mutations++;
            memcpy(copy, blob, blob_size); CHECK(kmod_manifest_parse(copy, blob_size, &mc));
            mp = (struct kmod_manifest_provider *)&mc.providers[pi];
            mp->attempt_3d_mask ^= 0x80000000u;
            load(f, size, &mc, i, &r, kmod_exports_version, kmod_layout_version);
            CHECK(field_is(&r, "attempt_3d_mask")); unload(&r); mutations++;
            memcpy(copy, blob, blob_size); CHECK(kmod_manifest_parse(copy, blob_size, &mc));
            mp = (struct kmod_manifest_provider *)&mc.providers[pi];
            mp->id[0] ^= 0x20;
            load(f, size, &mc, i, &r, kmod_exports_version, kmod_layout_version);
            CHECK(field_is(&r, "id")); unload(&r); mutations++;
            free(copy);
        }
        printf("module %-13s %8u bytes ro=%up rw=%up providers=%u ids=%u imports=%u: %s\n", mod->name, size,
               mod->ro_pages, mod->rw_pages, mod->provider_count, mod->device_count, r.elf.imports,
               stage ? "REFUSED" : "loaded, meta agrees");
        free(f);
    }
    printf("%s kmod_modules: %u modules (%u loaded), %u providers, %u device IDs, %u imports, %u meta mutations "
           "refused, %u checks, %u failures\n", failures ? "FAIL" : "PASS", m.header->module_count, loaded,
           providers, ids, imports, mutations, checks, failures);
    free(blob);
    return failures ? 1 : 0;
}
