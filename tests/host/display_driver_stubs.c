/* Inert candidates for isolated host fixtures. A fixture or production
 * adapter provides a strong definition for the family it exercises.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/display_driver.h>
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/mtrr.h>

void __attribute__((weak)) framebuffer_write_drain(void) { }
/* fx-nvops round A6: the firmware's video state save/restore (vm/biosvm.c)
 * a display driver's power op falls back to; no firmware here. */
int __attribute__((weak)) biosvm_video_power_state(bool restore) { (void)restore; return -EOPNOTSUPP; }
/* fx-intelops round 4: the kernel services the i915 owner's X server
 * (intel2d/i915_uxa.inc: its heap, log text, sleep and PIT ticks) imports
 * from the kernel; a fixture that runs the server defines its own
 * (tests/host/i915_owner_test.c counts the heap). The host C library's
 * prototypes are declared here: its headers are not included beside the
 * kernel's. */
void *malloc(size_t);
void free(void *);
int vsnprintf(char *, size_t, const char *, va_list);
void *__attribute__((weak)) (kmalloc)(size_t size) { return malloc(size ? size : 1); }
void __attribute__((weak)) kfree(void *p) { free(p); }
int __attribute__((weak)) kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{ return vsnprintf(buf, size, fmt, ap); }
void __attribute__((weak)) task_sleep_ms(uint32_t ms) { (void)ms; }
volatile uint64_t __attribute__((weak)) g_ticks;
void *__attribute__((weak)) vmm_replace_mmio(void *p,uint32_t capacity,uint32_t phys,uint32_t bytes)
{ (void)p;(void)capacity;(void)phys;(void)bytes;return NULL; }
const struct resource *__attribute__((weak)) registry_get(unsigned handle)
{ (void)handle;return NULL; }
/* Inert defaults for fixtures which never ask for resident rows. A resident
 * lifecycle fixture supplies its real fake inventory and WC mapping. */
void __attribute__((weak)) registry_inventory(struct registry_inventory_copy *out)
{
    memset(out,0,sizeof(*out));
    for (unsigned i=0;i<ARRAY_SIZE(out->resources);i++) {
        const struct resource *r=registry_get(i);
        if (r && r->state!=RS_RELEASED) out->resources[out->resource_count++]=*r;
    }
}
void *__attribute__((weak)) vmm_alias_write_combined(void *window,uint32_t capacity,uint32_t phys,uint32_t bytes)
{ (void)window;(void)capacity;(void)phys;(void)bytes;return NULL; }
bool __attribute__((weak)) vmm_cache_alias_ok(uint32_t phys,uint32_t bytes,uint32_t flags)
{ (void)phys;(void)bytes;(void)flags;return true; }
int __attribute__((weak)) registry_quarantine(int handle,gen_t generation)
{
    const struct resource *r=handle<0 ? NULL : registry_get((unsigned)handle);
    if (!r || r->generation!=generation) return -EINVAL;
    ((struct resource *)r)->state=RS_QUARANTINED;
    return 0;
}
const struct display_driver mach64_driver __attribute__((weak)) = {0};
const struct display_driver rage128_driver __attribute__((weak)) = {0};
const struct display_driver radeon2d_driver __attribute__((weak)) = {0};
const struct display_driver sis300_driver __attribute__((weak)) = {0};
const struct display_driver sis315_driver __attribute__((weak)) = {0};
const struct display_driver cirrus_driver __attribute__((weak)) = {0};
const struct display_driver trident_blade_driver __attribute__((weak)) = {0};
const struct display_driver chipshiqv_driver __attribute__((weak)) = {0};
const struct display_driver matrox_driver __attribute__((weak)) = {0};
const struct display_driver nv2d_driver __attribute__((weak)) = {0};
const struct display_driver riva128_driver __attribute__((weak)) = {0};
const struct display_driver neomagic_driver __attribute__((weak)) = {0};
const struct display_driver unichrome_driver __attribute__((weak)) = {0};
/* fx-chromeh6 part 3: UNICHROM.CKM's second provider (unichrome/
 * chrome9_owner.c, PCI 1106:7122) and its exit hook, for fixtures that
 * include unichrome/module.c without the Chrome9 owner;
 * tests/host/chrome9_owner_test.c links the real one. */
const struct display_driver chrome9_driver __attribute__((weak)) = {0};
void __attribute__((weak)) chrome9_owner_module_release(void) { }
const struct display_driver tdfx_driver __attribute__((weak)) = {0};
const struct display_driver vmwaresvga_driver __attribute__((weak)) = {0};
const struct display_driver s3savage_driver __attribute__((weak)) = {0};
const struct display_driver s3trio64_driver __attribute__((weak)) = {0};
const struct display_driver s3virge_driver __attribute__((weak)) = {0};
const struct display_driver i740_driver __attribute__((weak)) = {0};
const struct display_driver i810_driver __attribute__((weak)) = {0};
const struct display_driver intel2d_gen2_driver __attribute__((weak)) = {0};
const struct display_driver intel2d_gen3_driver __attribute__((weak)) = {0};
