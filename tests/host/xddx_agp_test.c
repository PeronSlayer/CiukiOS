/* Shared native AGP transport failure and ownership gate. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "intel_ddx_model.h"
static struct model chip;
static void test_transport(void)
{
    init(&chip); struct xddx_services sv = services(&chip);
    struct xddx_pci pci = {.vendor = 0x8086, .device = 0x7121}; struct xddx *p = NULL;
    assert(intel_ddx_open(&pci, &sv, NULL, 0, &p) == 0);
    p->screens[0].used = p->screens[1].used = true;
    assert(xf86AgpGARTSupported()); assert(!xf86AcquireGART(-1));
    assert(xf86AcquireGART(0)); assert(xf86AcquireGART(0)); assert(chip.acquires == 1);
    assert(!xf86AcquireGART(1)); assert(!xf86ReleaseGART(1));
    assert(xf86GetAGPInfo(0)->totalPages == 4096);
    unsigned long physical = 123;
    assert(xf86AllocateGARTMemory(0, 4095, 0, &physical) == -1 && physical == 0);
    assert(xf86AllocateGARTMemory(1, 4096, 0, NULL) == -1);
    int key = xf86AllocateGARTMemory(0, 4096, 2, &physical);
    assert(key == 0 && physical != 0); /* zero is a valid AGP key */
    assert(!xf86BindGARTMemory(0, key, 3));
    assert(!xf86BindGARTMemory(0, key, APERTURE));
    assert(xf86BindGARTMemory(0, key, APERTURE - 4096));
    assert(!xf86BindGARTMemory(0, key, 0));
    assert(!xf86DeallocateGARTMemory(0, key));
    assert(!xf86ReleaseGART(0));
    int other = xf86AllocateGARTMemory(0, 8192, 0, NULL);
    assert(other == 1);
    assert(!xf86BindGARTMemory(0, other, APERTURE - 8192)); /* overlap */
    assert(xf86DeallocateGARTMemory(0, other));
    chip.fail_unbind = true;
    assert(!xf86GARTCloseScreen(0));
    assert(chip.bound[key] && chip.key_live[key] && chip.agp_frees == 1 && chip.acquired);
    chip.fail_unbind = false; chip.fail_free = true;
    assert(!xf86GARTCloseScreen(0));
    assert(!chip.bound[key] && chip.key_live[key] && chip.acquired);
    chip.fail_free = false; chip.fail_release = true;
    assert(!xf86GARTCloseScreen(0));
    assert(!chip.key_live[key] && chip.acquired);
    /* Failed release retains the instance; callers can retry checked destroy. */
    assert(intel_ddx_destroy(p) == -5); assert(chip.live > 0);
    chip.fail_release = false; assert(intel_ddx_destroy(p) == 0); fini(&chip);
}
static void test_partial_services(void)
{
    init(&chip); struct xddx_services sv = services(&chip); sv.agp_free = NULL;
    struct xddx_pci pci = {.vendor = 0x8086, .device = 0x7121}; struct xddx *p = NULL;
    assert(intel_ddx_open(&pci, &sv, NULL, 0, &p) == 0);
    p->screens[0].used = true;
    assert(!xf86AgpGARTSupported()); assert(!xf86AcquireGART(0));
    assert(intel_ddx_destroy(p) == 0); fini(&chip);
}
int main(void) { test_transport(); test_partial_services(); puts("xddx AGP ownership/cleanup PASS"); return 0; }
