/* Link the existing register model through the production registry.
 * Only the hardware boundary and frozen driver's entry point are substituted. */
#include "../../src/kernel/drivers/video/s3savage/savage2d.h"
#pragma weak savage2d_init
#pragma weak savage2d_supported
#pragma weak savage2d_eligible
#pragma weak savage2d_fallback_ops
#pragma weak savage2d_attempt_begin
#pragma weak savage2d_attempt_end
#pragma weak savage2d_attempt_failed
#pragma weak savage2d_attempt_retire
#pragma weak savage2d_attempt_settle
#pragma weak savage2d_quarantine
#pragma weak savage2d_record
#pragma weak savage2d_summary
#pragma weak savage2d_snapshot
#pragma weak savage2d_recoverable
#pragma weak savage2d_recover
#pragma weak savage2d_evidence
#pragma weak savage2d_display_reset
#ifndef DISPLAY_DRIVER_FIXTURE_PCI
unsigned pci_count(void) { return 0; }
const struct pci_func *pci_get(unsigned i) { (void)i; return NULL; }
#endif
static const struct display_match fixture_match[]={{0x5333,0x8c2e,3,255},{0x5333,0x8a22,3,255}};
const struct display_driver s3savage_driver = {
    .id="s3savage",.name="S3 Savage",.matches=fixture_match,.match_count=2,.framebuffer_bar=1,
    .probe=savage2d_supported,.eligible=savage2d_eligible,.start=savage2d_init,.fallback=savage2d_fallback_ops,
    .attempt_begin=savage2d_attempt_begin,.attempt_end=savage2d_attempt_end,.attempt_failed=savage2d_attempt_failed,
    .attempt_retire=savage2d_attempt_retire,.attempt_settle=savage2d_attempt_settle,   /* fx-q3cpu round 8, as register.c */
    .quarantine=savage2d_quarantine,.record=savage2d_record,.summary=savage2d_summary,.snapshot=savage2d_snapshot,
    .recoverable=savage2d_recoverable,.recover=savage2d_recover,.evidence=savage2d_evidence,
    .reset_access="savage-vga",.display_reset=savage2d_display_reset
};
const struct display_driver mach64_driver = {0};
const struct display_driver rage128_driver = {0};
const struct display_driver radeon2d_driver = {0};
const struct display_driver sis300_driver = {0};
const struct display_driver sis315_driver = {0};
const struct display_driver cirrus_driver = {0};
const struct display_driver trident_blade_driver = {0};
const struct display_driver chipshiqv_driver = {0};
const struct display_driver matrox_driver = {0};
const struct display_driver nv2d_driver = {0};
const struct display_driver riva128_driver = {0};
const struct display_driver neomagic_driver = {0};
const struct display_driver unichrome_driver = {0};
const struct display_driver tdfx_driver = {0};
const struct display_driver vmwaresvga_driver = {0};
const struct display_driver s3trio64_driver = {0};
const struct display_driver s3virge_driver = {0};
const struct display_driver i740_driver = {0};
const struct display_driver i810_driver = {0};
const struct display_driver intel2d_gen2_driver = {0};
const struct display_driver intel2d_gen3_driver = {0};
#include "../../src/kernel/drivers/video/registry.c"

/* fx-kmod K2 (docs/design/kernel-modules.md KM8, KM9): every accelerated
 * family is a manifest stub in registry.c, so the fixture's register-level
 * Savage provider is reached the way fbdev's marker worker reaches a module:
 * a one-provider manifest built from s3savage_driver's own declaration
 * (what SAVAGE.CKM's module.c declares for its provider) and a fake loader
 * whose kmod_bind returns that provider. The worker's own load sequence is
 * kmod_display_test.c's; the real loader is kmod_loader_test.c's. */
#include <ciuki/kmod.h>
#define LEGACY_BINDING_INDEX 1u
#define LEGACY_BINDING_GENERATION 7u
static struct {
    struct kmod_manifest_header header;
    struct kmod_manifest_module module;
    struct kmod_manifest_provider provider;
    struct kmod_manifest_device devices[4];
} legacy_mf;
static struct kmod_manifest legacy_view;
static __attribute__((unused)) unsigned legacy_binds, legacy_commits, legacy_rejects;
const struct kmod_manifest *kmod_manifest(void)
{
    if (!legacy_view.header) {
        const struct display_driver *d = &s3savage_driver;
        legacy_mf.header = (struct kmod_manifest_header){.magic = KMOD_MANIFEST_MAGIC, .version = KMOD_MANIFEST_VERSION,
            .module_count = 1, .provider_count = 1, .device_count = d->match_count};
        memcpy(legacy_mf.module.name, "SAVAGE.CKM", 10);
        legacy_mf.module.class_id = CKM_DISPLAY;
        legacy_mf.module.provider_count = 1; legacy_mf.module.device_count = d->match_count;
        snprintf(legacy_mf.provider.id, sizeof(legacy_mf.provider.id), "%s", d->id);
        snprintf(legacy_mf.provider.name, sizeof(legacy_mf.provider.name), "%s", d->name);
        for (unsigned i = 0; i < DISPLAY_ATTEMPT_FILES; i++)
            if (d->attempt_files[i])
                snprintf(legacy_mf.provider.attempt_files[i], sizeof(legacy_mf.provider.attempt_files[i]), "%s",
                         d->attempt_files[i]);
        legacy_mf.provider.class_id = CKM_DISPLAY; legacy_mf.provider.framebuffer_bar = d->framebuffer_bar;
        legacy_mf.provider.attempt_3d_mask = d->attempt_3d_mask;
        for (unsigned i = 0; i < d->match_count && i < 4; i++)
            legacy_mf.devices[i] = (struct kmod_manifest_device){.kind = CKM_META_PCI, .provider = 0,
                .vendor = d->matches[i].vendor, .device = d->matches[i].device, .subvendor = CKM_ANY16,
                .subdevice = CKM_ANY16, .class_code = d->matches[i].class_code, .class_mask = d->matches[i].class_mask};
        legacy_view = (struct kmod_manifest){.header = &legacy_mf.header, .modules = &legacy_mf.module,
            .providers = &legacy_mf.provider, .devices = legacy_mf.devices};
    }
    return &legacy_view;
}
int kmod_bind(uint32_t provider, const struct kmod_device *dev, uint32_t context, struct kmod_binding *out,
              const void **ops, struct kmod_error *err)
{
    if (provider || !dev || dev->kind != KMOD_DEVICE_PCI || context != KMOD_CONTEXT_DISPLAY) {
        err->reason = KMOD_R_UNKNOWN_MODULE; return -ENOENT;
    }
    legacy_binds++;
    *out = (struct kmod_binding){LEGACY_BINDING_INDEX, LEGACY_BINDING_GENERATION};
    *ops = &s3savage_driver;
    return 0;
}
void kmod_binding_commit(struct kmod_binding b)
{ if (b.index == LEGACY_BINDING_INDEX && b.generation == LEGACY_BINDING_GENERATION) legacy_commits++; }
void kmod_binding_reject(struct kmod_binding b, const char *reason) { (void)b; (void)reason; legacy_rejects++; }
bool kmod_enter(struct kmod_binding b)
{ return b.index == LEGACY_BINDING_INDEX && b.generation == LEGACY_BINDING_GENERATION; }
void kmod_leave(struct kmod_binding b) { (void)b; }
const char *kmod_reason_name(enum kmod_reason r) { return r ? "fixture_refused" : "none"; }
