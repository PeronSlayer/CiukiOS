/* fx-kmod K2: the fake module loader of the per-family host tests
 * (docs/design/kernel-modules.md KM8, KM9, KM10.3, KM10.6; generalizes the
 * Cirrus fake of cirrus_driver_test.c).
 *
 * Since K2 the display table of video/registry.c holds only stubs built from
 * the kernel manifest. A family test includes, in this order:
 *     registry.c, the family's driver source(s), the family's module.c,
 *     this header.
 * The module.c meta records (ckm_meta_provider_<sym>, ckm_meta_pci_<sym>,
 * ckm_meta_companion_<tag>) are ordinary symbols on the host; KFAM_META()
 * names them and kfam_load() turns them into the manifest the kernel would
 * have built from the module file (the loader's own parser is covered by
 * kmod_loader_test.c). kfam_bind() then drives nomination -> bind ->
 * display_driver_commit as fbdev's marker worker does after kmod_bind:
 * the stub is nominated from declarative data alone (no probe, no start),
 * and the real provider is `ckm_module.providers[i].ops`.
 *
 * Including this header redefines display_driver_bind() to kfam_bind() for
 * the rest of the translation unit, so a test written against the built-in
 * table (display_driver_bind(&fb)==&x_driver) keeps its assertions and runs
 * them through the stub path. kfam_declarations() compares the module's
 * records with the driver the way the loader does (KM9 step 11, 15.1).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_KMOD_FAMILY_FIXTURE_H
#define CIUKI_KMOD_FAMILY_FIXTURE_H
#include <ciuki/kmod.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KFAM_CHECK(expression) do { if (!(expression)) { \
    fprintf(stderr, "kfam: %s:%d: %s\n", __FILE__, __LINE__, #expression); abort(); } } while (0)

struct kfam_meta {
    const struct ckm_meta_provider *provider;
    const struct ckm_meta_device *pci;
    unsigned pci_count;
};
#define KFAM_META(sym) { &ckm_meta_provider_##sym, ckm_meta_pci_##sym, \
    sizeof(ckm_meta_pci_##sym) / sizeof(ckm_meta_pci_##sym[0]) }
#define KFAM_MAX_PROVIDERS 8u
#define KFAM_MAX_DEVICES 512u
#define KFAM_MAX_COMPANIONS 64u

static struct {
    struct kmod_manifest_header header;
    struct kmod_manifest_module module[4];
    struct kmod_manifest_provider provider[KFAM_MAX_PROVIDERS];
    struct kmod_manifest_device device[KFAM_MAX_DEVICES];
    struct kmod_manifest_companion companion[KFAM_MAX_COMPANIONS];
} kfam_mf;
static struct kmod_manifest kfam_view;
static const struct ckm_module_info *kfam_info[KFAM_MAX_PROVIDERS];  /* by manifest provider index */
static unsigned kfam_info_index[KFAM_MAX_PROVIDERS];                 /* the provider's index in its module */
static uint32_t kfam_generation = 3;                                  /* the binding generation of the fake load */
static unsigned kfam_enters, kfam_leaves;
static bool kfam_stopping;                                            /* KM10.3: a stopping binding refuses entry */

/* Adds one module: its providers (in descriptor order), PCI records and companions. */
static __attribute__((unused)) void kfam_load(const struct ckm_module_info *info, const struct kfam_meta *meta, unsigned count,
    const struct ckm_meta_companion *companions, unsigned companion_count)
{
    struct kmod_manifest_header *h = &kfam_mf.header;
    if (!h->magic) *h = (struct kmod_manifest_header){.magic = KMOD_MANIFEST_MAGIC, .version = KMOD_MANIFEST_VERSION};
    /* The descriptor rules the loader applies at KM9 step 11 (core/kmod_elf.c): magic, size,
     * contract, an 8.3 upper-case name, init only with exit (KM3), 1..8 providers, and each
     * provider's class and `meta` equal to its position (`meta != i` refuses the load). */
    KFAM_CHECK(info->magic == CKM_MAGIC && info->size == sizeof(*info) && info->contract == CKM_CONTRACT);
    KFAM_CHECK(info->name[0] && strlen(info->name) <= 12 && strchr(info->name, '.') && (!info->init || info->exit));
    for (const char *c = info->name; *c; c++) KFAM_CHECK((*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '.');
    KFAM_CHECK(count == info->provider_count && count >= 1 && count <= CKM_PROVIDERS_MAX);
    for (unsigned i = 0; i < count; i++)
        KFAM_CHECK(info->providers[i].class == CKM_DISPLAY && info->providers[i].meta == i && info->providers[i].ops);
    struct kmod_manifest_module *mod = &kfam_mf.module[h->module_count];
    KFAM_CHECK(h->module_count < sizeof(kfam_mf.module) / sizeof(kfam_mf.module[0]));
    memset(mod, 0, sizeof(*mod));
    memcpy(mod->name, info->name, strlen(info->name));
    mod->class_id = CKM_DISPLAY; mod->first_provider = h->provider_count; mod->provider_count = count;
    mod->first_device = h->device_count; mod->first_companion = h->companion_count;
    unsigned first = h->provider_count;
    for (unsigned i = 0; i < count; i++) {
        const struct ckm_meta_provider *p = meta[i].provider;
        struct kmod_manifest_provider *out = &kfam_mf.provider[h->provider_count];
        KFAM_CHECK(h->provider_count < KFAM_MAX_PROVIDERS && p->index == i);
        memset(out, 0, sizeof(*out));
        memcpy(out->id, p->id, sizeof(out->id));
        memcpy(out->name, p->name, sizeof(out->name));
        memcpy(out->attempt_files, p->attempt_files, sizeof(out->attempt_files));
        out->class_id = p->class_id; out->index = i; out->framebuffer_bar = p->framebuffer_bar;
        out->attempt_3d_mask = p->attempt_3d_mask;
        out->module = h->module_count;
        kfam_info[h->provider_count] = info; kfam_info_index[h->provider_count] = i;
        for (unsigned d = 0; d < meta[i].pci_count; d++) {
            const struct ckm_meta_device *src = &meta[i].pci[d];
            KFAM_CHECK(h->device_count < KFAM_MAX_DEVICES);
            kfam_mf.device[h->device_count++] = (struct kmod_manifest_device){.kind = src->kind,
                .provider = h->provider_count, .vendor = src->vendor, .device = src->device,
                .subvendor = src->subvendor, .subdevice = src->subdevice, .class_code = src->class_code,
                .class_mask = src->class_mask, .framebuffer_bar = src->framebuffer_bar};
        }
        h->provider_count++;
    }
    for (unsigned c = 0; c < companion_count; c++) {
        KFAM_CHECK(h->companion_count < KFAM_MAX_COMPANIONS);
        kfam_mf.companion[h->companion_count++] = (struct kmod_manifest_companion){
            .provider = first + companions[c].provider, .master_vendor = companions[c].master_vendor,
            .master_device = companions[c].master_device, .sub_vendor = companions[c].sub_vendor,
            .sub_device = companions[c].sub_device, .fn_first = companions[c].fn_first, .fn_last = companions[c].fn_last};
    }
    mod->device_count = h->device_count - mod->first_device;
    mod->companion_count = h->companion_count - mod->first_companion;
    h->module_count++;
    kfam_view = (struct kmod_manifest){.header = h, .modules = kfam_mf.module, .providers = kfam_mf.provider,
        .devices = kfam_mf.device, .companions = kfam_mf.companion};
}
const struct kmod_manifest *kmod_manifest(void) { return kfam_view.header ? &kfam_view : 0; }
bool kmod_enter(struct kmod_binding b)
{
    if (b.generation != kfam_generation || kfam_stopping) return false;
    kfam_enters++; return true;
}
void kmod_leave(struct kmod_binding b) { KFAM_CHECK(b.generation == kfam_generation); kfam_leaves++; }

/* KM10.4 step 1 as core/display.c answers it for a bound provider: a DOS full screen refuses with
 * busy_fullscreen, an open 3D service with busy_3d. A family test raises the counters around the
 * session it models (the production query itself is tested by kmod_display_handback_test.c). */
static __attribute__((unused)) unsigned kfam_fullscreen, kfam_clients3d;
static __attribute__((unused)) const char *kfam_query(void)
{
    if (kfam_fullscreen) return "busy_fullscreen";
    if (kfam_clients3d) return "busy_3d";
    return 0;
}
/* The real provider the manifest provider `index` names (what kmod_bind returns). */
static __attribute__((unused)) const struct display_driver *kfam_real(int index)
{
    KFAM_CHECK(index >= 0 && (unsigned)index < kfam_mf.header.provider_count);
    return kfam_info[index]->providers[kfam_info_index[index]].ops;
}
/* Nomination -> bind -> commit, as fbdev's marker worker does. A nominated stub is declarative:
 * no callbacks, so nothing of the module has run (KM8). */
static __attribute__((unused)) const struct display_driver *kfam_bind(const struct fb_device *fb)
{
    const struct display_driver *d = display_driver_bind(fb);
    if (d && display_driver_is_stub(d)) {
        int index = display_driver_stub_provider(d);
        const struct display_driver *real = kfam_real(index);
        KFAM_CHECK(!d->probe && !d->start && !d->eligible && !strcmp(d->id, real->id));
        KFAM_CHECK(!display_driver_commit(d, real, (struct display_binding_ref){1, kfam_generation}));
        d = display_driver_bind(fb);
    }
    return d;
}
/* Nomination only: the stub, without committing it. */
static __attribute__((unused)) const struct display_driver *kfam_nominate(const struct fb_device *fb)
{
    const struct display_driver *d = display_driver_bind(fb);
    KFAM_CHECK(!d || display_driver_is_stub(d) || display_driver_bound() == d);
    return d;
}
#define display_driver_bind(fb) kfam_bind(fb)

/* KM9 step 11 and 15.1: every field of the module's provider record, its PCI records in order and
 * the per-ID framebuffer BAR equal the driver's own declaration. */
static __attribute__((unused)) void kfam_declarations(const struct ckm_module_info *info, unsigned index, const struct kfam_meta *meta)
{
    const struct display_driver *d = info->providers[index].ops;
    const struct ckm_meta_provider *p = meta->provider;
    KFAM_CHECK(info->providers[index].class == CKM_DISPLAY && p->index == index && p->class_id == CKM_DISPLAY);
    KFAM_CHECK(!strcmp(p->id, d->id) && !strcmp(p->name, d->name));
    KFAM_CHECK(p->framebuffer_bar == d->framebuffer_bar && p->attempt_3d_mask == d->attempt_3d_mask);
    for (unsigned i = 0; i < CKM_ATTEMPT_FILES; i++) {
        const char *want = i < DISPLAY_ATTEMPT_FILES ? d->attempt_files[i] : 0;
        KFAM_CHECK(want ? !strcmp(p->attempt_files[i], want) : !p->attempt_files[i][0]);
    }
    KFAM_CHECK(meta->pci_count == d->match_count);
    for (unsigned i = 0; i < d->match_count; i++) {
        const struct ckm_meta_device *r = &meta->pci[i];
        KFAM_CHECK(r->kind == CKM_META_PCI && r->provider == index && r->vendor == d->matches[i].vendor &&
                   r->device == d->matches[i].device && r->class_code == d->matches[i].class_code &&
                   r->class_mask == d->matches[i].class_mask && r->subvendor == CKM_ANY16 && r->subdevice == CKM_ANY16);
        unsigned declared = r->framebuffer_bar ? r->framebuffer_bar - 1u : p->framebuffer_bar;
        struct pci_func f = {.vendor = r->vendor, .device = r->device, .class_code = 3};
        unsigned actual = d->framebuffer_bar_for ? d->framebuffer_bar_for(&f) : d->framebuffer_bar;
        KFAM_CHECK(declared == actual);
    }
}
#endif
