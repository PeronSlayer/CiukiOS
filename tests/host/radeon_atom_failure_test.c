/* Actual upstream ATOM error exits, with command-table/transport fixtures.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef TEST_ATOM_CRTC
#include "../../third_party/xf86-video-ati-6.14.6/ciuki/gen/atombios_crtc.c"
#else
#include "../../third_party/xf86-video-ati-6.14.6/ciuki/gen/atombios_output.c"
#endif
#undef free
#undef malloc
#undef calloc
#undef realloc
static int table_major, table_minor;
static unsigned commands;
static radeon_encoder_rec encoder = {.encoder_id = ENCODER_OBJECT_ID_INTERNAL_TMDS1};
void atombios_get_command_table_version(atomBiosHandlePtr h, int index, int *major, int *minor)
{ (void)h; (void)index; *major = table_major; *minor = table_minor; }
radeon_encoder_ptr radeon_get_encoder(xf86OutputPtr o) { (void)o; return &encoder; }
AtomBiosResult RHDAtomBiosFunc(ScrnInfoPtr s, atomBiosHandlePtr h, AtomBiosRequestID id, AtomBiosArgPtr arg)
{ (void)s; (void)h; (void)id; (void)arg; commands++; return ATOM_SUCCESS; }
#ifdef TEST_ATOM_CRTC
int atombios_get_encoder_mode(xf86OutputPtr o) { (void)o; return 0; }
void RADEONComputePLL(xf86CrtcPtr c, RADEONPLLPtr p, unsigned long f, uint32_t *clock,
                     uint32_t *fb, uint32_t *frac, uint32_t *ref, uint32_t *post, int flags)
{ (void)c; (void)p; (void)flags; *clock = (uint32_t)f / 10; *fb = *ref = *post = 1; *frac = 0; }
#endif
static void *allocate(void *ctx, unsigned long size) { (void)ctx; return calloc(1, size); }
static void release(void *ctx, void *p, unsigned long size) { (void)ctx; (void)size; free(p); }
static uint32_t reg_read(void *ctx, uint32_t offset, unsigned width)
{ (void)ctx; (void)offset; (void)width; return 0; }
static void reg_write(void *ctx, uint32_t offset, unsigned width, uint32_t value)
{ (void)ctx; (void)offset; (void)width; (void)value; }
int main(void)
{
    static const struct xddx_services sv = {.alloc = allocate, .free = release, .reg_read = reg_read, .reg_write = reg_write};
    struct xddx instance = {.sv = &sv}; xddx_current = &instance;
    DevUnion privates[XDDX_SCRN_PRIVATES] = {0};
    RADEONInfoRec info = {.ChipFamily = CHIP_FAMILY_R300};
    ScrnInfoRec scrn = {.driverPrivate = &info, .privates = privates, .depth = 24};
    atomBiosHandleRec atom = {.pScrn = &scrn}; info.atomBIOS = &atom;
    RADEONCrtcPrivateRec cpriv = {0}; RADEONOutputPrivateRec opriv = {0};
    xf86CrtcRec crtc = {.scrn = &scrn, .driver_private = &cpriv};
    xf86OutputRec output = {.scrn = &scrn, .crtc = &crtc, .driver_private = &opriv};
    xf86OutputPtr outputs[] = {&output};
    xf86CrtcConfigRec config = {.num_output = 1, .output = outputs};
    xf86CrtcConfigPrivateIndex = 0; privates[0].ptr = &config;
    for (int which = 0; which < 2; which++) {
        table_major = which ? 1 : 99; table_minor = 99;
        instance.fault = NULL; commands = 0;
#ifdef TEST_ATOM_CRTC
        atombios_crtc_set_dcpll(&crtc); assert(instance.fault && !commands);
        instance.fault = NULL;
        DisplayModeRec mode = {.Clock = 65000};
        atombios_crtc_set_pll(&crtc, &mode); assert(instance.fault && !commands);
#else
        assert(atombios_output_digital_setup(&output, 1) == ATOM_FAILED);
        assert(instance.fault && !commands);
        if (!which) {
            instance.fault = NULL;
            atombios_set_output_crtc_source(&output); assert(instance.fault && !commands);
        }
#endif
    }
    xddx_free_all(); xddx_current = NULL;
    puts("Radeon ATOM unsupported versions: PASS (fault latch, immediate return, no command execution)");
    return 0;
}
