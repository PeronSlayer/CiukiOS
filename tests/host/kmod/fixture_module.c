/* fx-kmod K1 loader fixture: a display-class module built like a real one
 * (kernel CFLAGS, ld -r, one global) by make_fixture.py. Its provider is a
 * small record whose i686 layout kmod_loader_test.c describes with its own
 * schema table: strings, a counted match array, code pointers into module
 * text and into the kernel (klog), a nested record and the 32-bit members
 * the manifest agreement reads. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kmod.h>
#ifndef KMOD_EXPORTS_VERSION
#define KMOD_EXPORTS_VERSION 0x0e0e0e0eu
#define KMOD_LAYOUT_VERSION 0x1a1a1a1au
#endif
void klog(const char *fmt, ...);
void *memset(void *, int, unsigned);
extern volatile unsigned long long fixture_kernel_ticks;
extern int long_59(int) __asm__("fixture_long_59_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx");
extern int long_60(int) __asm__("fixture_long_60_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx");
extern int long_61(int) __asm__("fixture_long_61_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx");
extern int long_200(int) __asm__("fixture_long_200_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx");

struct fake_match { unsigned short vendor, device; unsigned char class_code, class_mask; };
struct fake_modes { int (*begin)(int); const char *label; };
struct fake_driver {
    const char *id, *name;
    const struct fake_match *matches;
    unsigned match_count, framebuffer_bar;
    int (*probe)(const void *);
    const struct fake_modes *modes;
    const char *attempt_files[3];
    unsigned attempt_3d_mask;
    void (*log)(const char *, ...);
};
static const struct fake_match matches[] = { {0x1013, 0x00a0, 3, 255}, {0x1013, 0x00b8, 3, 255} };
static unsigned state[64];
static const char *reason = "pending";
static unsigned long long loads = 3;
static int begin(int mode) { state[1] = (unsigned)mode; return 0; }
static const struct fake_modes modes = { .begin = begin, .label = "fixture-modes" };
static int probe(const void *p)
{
    char buffer[48];
    memset(buffer, 0, sizeof(buffer));
    buffer[0] = (char)(p != 0);
    state[0]++;
    return buffer[0] + (int)fixture_kernel_ticks +
        long_59(1) + long_60(2) + long_61(3) + long_200(4);
}
static const struct fake_driver driver = {
    .id = "fixture", .name = "Fixture Display", .matches = matches, .match_count = 2,
    .framebuffer_bar = 0, .probe = probe, .modes = &modes,
    .attempt_files = { "accel-fixture.cfg", 0, 0 }, .attempt_3d_mask = 0, .log = klog,
};
static const struct ckm_provider providers[] = { { CKM_DISPLAY, 0, &driver } };
static int init(void) { klog("[fixture] init reason=%s loads=%llu", reason, loads++); reason = "loaded"; state[2] = 1; return 0; }
static void fini(void) { klog("[fixture] exit reason=%s", reason); reason = "pending"; state[2] = 0; }
CKM_PROVIDER(fixture, .index = 0, .class_id = CKM_DISPLAY, .framebuffer_bar = 0, .id = "fixture",
             .name = "Fixture Display", .attempt_files = { "accel-fixture.cfg" });
CKM_PCI_IDS(fixture, CKM_PCI_ID(0, 0x1013, 0x00a0, 3, 255), CKM_PCI_ID(0, 0x1013, 0x00b8, 3, 255));
CKM_MODULE = {
    .magic = CKM_MAGIC, .size = sizeof(struct ckm_module_info), .contract = CKM_CONTRACT,
    .exports_version = KMOD_EXPORTS_VERSION, .layout_version = KMOD_LAYOUT_VERSION,
    .name = "FIXTURE.CKM", .init = init, .exit = fini, .provider_count = 1, .providers = providers,
};
