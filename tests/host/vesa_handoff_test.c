#include "boot_buffers_fixture.h"
/* fx-vesaddx: the production registry hands every adapter without an
 * admitted native mode provider to the generic VESA driver.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/display_driver.h>
#include <ciuki/boot_info.h>
struct ciuki_boot_info g_boot;
static struct pci_func functions[4];
static unsigned function_count;
static struct fb_device fb;
static struct resource lease;
static char last_record[160];
static unsigned records;
unsigned pci_count(void) { return function_count; }
const struct pci_func *pci_get(unsigned i) { return i < function_count ? &functions[i] : 0; }
bool registry_valid(int handle, gen_t generation) { return handle == 0 && generation == lease.generation; }
const struct resource *registry_get(unsigned handle) { return handle == 0 ? &lease : 0; }
const struct fb_device *fbdev_get(void) { return &fb; }
unsigned fbdev_native_capabilities(void) { return 0; }
bool fbdev_cpu_ready(void) { return true; }
void klog(const char *format, ...)
{
    va_list ap; va_start(ap, format); vsnprintf(last_record, sizeof(last_record), format, ap); va_end(ap);
    records++;
}
/* Two production-shaped families: one accelerates 2D and leaves modes to
 * VBE, one programs its own modes on the heads it qualifies. */
static bool native_head = true;
static bool supported(const struct fb_device *f, uint16_t mode) { (void)f; (void)mode; return true; }
static const struct display_mode_provider native_modes = {.supported = supported};
static bool mode_adapter(const struct pci_func *p) { return p->device == 0x8c2e && native_head; }
static const struct display_match savage_ids[] = {{0x5333, 0x8c2e, 3, 0xff}, {0x5333, 0x8a22, 3, 0xff}};
const struct display_driver s3savage_driver = {.id = "s3savage", .name = "S3 Savage", .matches = savage_ids,
    .match_count = 2, .modes = &native_modes, .mode_adapter = mode_adapter};
static const struct display_match blade_ids[] = {{0x1023, 0x9880, 3, 0xff}};
const struct display_driver trident_blade_driver = {.id = "trident", .name = "Trident Blade", .matches = blade_ids,
    .match_count = 1};
#include "../../src/kernel/drivers/video/registry.c"
/* fx-kmod K2 (docs/design/kernel-modules.md KM8): every family is a manifest stub until its module is
 * loaded. The two fixture families are one fixture module here, declared with the same records a
 * family's module.c carries; the fake loader (kmod_family_fixture.h) commits the provider a stub
 * nominates, as fbdev's marker worker does after kmod_bind. Before the load a stub has no mode
 * provider, so its adapter's modes are the VESA driver's. */
#include <ciuki/kmod.h>
CKM_PROVIDER(s3savage_driver, .index = 0, .class_id = CKM_DISPLAY, .id = "s3savage", .name = "S3 Savage");
CKM_PCI_IDS(s3savage_driver, CKM_PCI_ID(0, 0x5333, 0x8c2e, 3, 0xff), CKM_PCI_ID(0, 0x5333, 0x8a22, 3, 0xff));
CKM_PROVIDER(trident_blade_driver, .index = 1, .class_id = CKM_DISPLAY, .id = "trident", .name = "Trident Blade");
CKM_PCI_IDS(trident_blade_driver, CKM_PCI_ID(1, 0x1023, 0x9880, 3, 0xff));
static const struct ckm_provider fixture_providers[] = {
    {.class = CKM_DISPLAY, .meta = 0, .ops = &s3savage_driver}, {.class = CKM_DISPLAY, .meta = 1, .ops = &trident_blade_driver}};
static const struct ckm_module_info fixture_module = {.magic = CKM_MAGIC, .size = sizeof(struct ckm_module_info),
    .contract = CKM_CONTRACT, .name = "FIXTURE.CKM", .provider_count = 2, .providers = fixture_providers};
#include "kmod_family_fixture.h"
static const struct kfam_meta metas[] = {KFAM_META(s3savage_driver), KFAM_META(trident_blade_driver)};

static void adapter(uint16_t vendor, uint16_t device, uint8_t subclass)
{
    function_count = 1;
    functions[0] = (struct pci_func){.vendor = vendor, .device = device, .class_code = 3, .subclass = subclass,
        .command = 2, .bar = {0xe0000008u}};
    fb = (struct fb_device){.present = true, .phys = 0xe0000000u, .size = 4u << 20, .pitch = 4096, .width = 1024,
        .height = 768, .bpp = 32, .handle = 0, .generation = 7};
    lease = (struct resource){RES_MMIO, fb.phys, fb.phys + fb.size, "fbdev", 7, RS_ACTIVE, false};
    g_boot.display.vram_bytes = 4u << 20;
    native_head = true;
}
static const char *owner_of(void) { return display_driver_mode_owner(&fb); }

int main(void)
{
    kfam_load(&fixture_module, metas, 2, NULL, 0);
    /* Families of the 1998-2004 baseline without a qualified native mode
     * driver, and unknown identifiers: all go to the VESA driver. */
    static const struct { uint16_t vendor, device; const char *what; } generic[] = {
        {0x1023, 0x9440, "Trident TGUI9440"}, {0x1023, 0x9660, "Trident ProVidia 9685"},
        {0x1013, 0x00b8, "Cirrus GD5446"}, {0x10c8, 0x0004, "NeoMagic NM2160"},
        {0x5333, 0x8811, "S3 Trio64"}, {0x5333, 0x5631, "S3 ViRGE"}, {0x10de, 0x0020, "NVIDIA Riva TNT"},
        {0x1002, 0x4755, "ATI 3D Rage II+"}, {0x102b, 0x0519, "Matrox Millennium"},
        {0x1039, 0x6326, "SiS 6326"}, {0x100c, 0x3208, "Tseng ET6000"}, {0x1234, 0x1111, "QEMU standard VGA"},
        {0xabcd, 0x0001, "unknown vendor"}};
    for (unsigned i = 0; i < sizeof(generic) / sizeof(*generic); i++) {
        adapter(generic[i].vendor, generic[i].device, 0);
        assert(!strcmp(owner_of(), DISPLAY_DRIVER_GENERIC_ID));
        assert(!display_driver_bind(&fb) && strstr(last_record, "mode_driver=vesa engine_driver=swdib"));
    }
    /* A family driver that only accelerates 2D keeps the engine; its modes
     * are the VESA driver's. */
    adapter(0x1023, 0x9880, 0);
    assert(!strcmp(owner_of(), "vesa") && display_driver_bind(&fb) == &trident_blade_driver);
    assert(!strcmp(owner_of(), "vesa"));   /* loaded: its modes are still the VESA driver's */
    assert(strstr(last_record, "mode_driver=vesa engine_driver=trident"));
    /* A qualified native mode provider owns its adapter's modes. */
    adapter(0x5333, 0x8c2e, 0);
    const struct display_driver *stub = kfam_nominate(&fb);
    assert(stub && display_driver_is_stub(stub) && !stub->modes && !strcmp(owner_of(), "vesa"));   /* not loaded yet */
    assert(display_driver_bind(&fb) == &s3savage_driver && !strcmp(owner_of(), "s3savage"));       /* loaded */
    assert(strstr(last_record, "mode_driver=s3savage engine_driver=s3savage"));
    /* The same family on a chip or head its provider does not take. */
    adapter(0x5333, 0x8a22, 0);
    assert(!strcmp(owner_of(), "vesa"));
    adapter(0x5333, 0x8c2e, 0); native_head = false;
    assert(!strcmp(owner_of(), "vesa"));
    /* A native-managed adapter whose ownership cannot be proved fails
     * closed: neither the provider nor the firmware driver is selected. */
    adapter(0x5333, 0x8c2e, 0); fb.phys = 0xd0000000u;
    assert(!owner_of());
    unsigned before = records;
    (void)display_driver_bind(&fb);
    assert(records == before + 1 && strstr(last_record, "mode_driver=refused"));
    (void)display_driver_bind(&fb);
    assert(records == before + 1); /* one record per change */
    /* Other display classes, two display functions, no PCI display at all. */
    adapter(0x1023, 0x9440, 0x80); assert(!strcmp(owner_of(), "vesa"));
    adapter(0x1023, 0x9440, 0); functions[1] = functions[0]; functions[1].device = 0x9660; function_count = 2;
    assert(!strcmp(owner_of(), "vesa"));
    function_count = 0; assert(!strcmp(owner_of(), "vesa"));
    puts("PASS vesa handoff: unknown and 2D-only adapters get the VESA driver for modes, a qualified native provider keeps its own, unproved native ownership stays refused");
    return 0;
}
