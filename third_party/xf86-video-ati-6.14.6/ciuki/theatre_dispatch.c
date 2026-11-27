/* Static counterpart of the upstream theatre/theatre200 loader modules.
 * Algorithms live in the complete, separately namespaced source views.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#include "xf86.h"
#include "generic_bus.h"
#include "theatre.h"
#include "theatre_reg.h"
#include "xddx.h"
static const char *const *radeon_modules(void)
{
    static const char *const modules[] = {"theatre_detect", "theatre", "theatre200",
        "fi1236", "msp3430", "tda9885", "uda1380", NULL};
    return modules;
}
/* Future operational descriptor consumes these hooks after admission. They
 * are localized with the source-stage driver, never a global server override. */
#ifdef CIUKI_DDX_KMS
#include "radeon_drm_native.h"
#include "xf86drm.h"
#endif
const struct xddx_hooks ciuki_radeon_hooks = {.driver_modules = radeon_modules,
#ifdef CIUKI_DDX_KMS
    .event_ready = ciuki_radeon_drm_event_ready, .dri2_master = drmIsMaster, .dri2_auth = drmAuthMagic,
#endif
};
#define DISPATCH(name, parameters, arguments) \
    void xddx_rt100_##name parameters; \
    void xddx_rt200_##name parameters; \
    void name parameters { \
        if (!t || !t->VIP || t->theatre_num < 0) return; \
        if (!ciuki_radeon_faulted()) { \
            if (t->theatre_id == RT100_ATI_ID) xddx_rt100_##name arguments; \
            else if (t->theatre_id == RT200_ATI_ID) xddx_rt200_##name arguments; \
            else FatalError("Unknown Theatre ID\n"); \
        } \
        if (ciuki_radeon_faulted()) t->mode = MODE_UNINITIALIZED; \
    }
DISPATCH(InitTheatre, (TheatrePtr t), (t))
DISPATCH(ShutdownTheatre, (TheatrePtr t), (t))
DISPATCH(RT_SetTint, (TheatrePtr t, int hue), (t, hue))
DISPATCH(RT_SetSaturation, (TheatrePtr t, int saturation), (t, saturation))
DISPATCH(RT_SetBrightness, (TheatrePtr t, int brightness), (t, brightness))
DISPATCH(RT_SetSharpness, (TheatrePtr t, uint16_t sharpness), (t, sharpness))
DISPATCH(RT_SetContrast, (TheatrePtr t, int contrast), (t, contrast))
DISPATCH(RT_SetInterlace, (TheatrePtr t, uint8_t interlace), (t, interlace))
DISPATCH(RT_SetStandard, (TheatrePtr t, uint16_t standard), (t, standard))
DISPATCH(RT_SetOutputVideoSize, (TheatrePtr t, uint16_t width, uint16_t height, uint8_t cc, uint8_t vbi), (t, width, height, cc, vbi))
DISPATCH(RT_SetConnector, (TheatrePtr t, uint16_t connector, int tuner), (t, connector, tuner))
DISPATCH(ResetTheatreRegsForNoTVout, (TheatrePtr t), (t))
DISPATCH(ResetTheatreRegsForTVout, (TheatrePtr t), (t))
DISPATCH(DumpRageTheatreRegs, (TheatrePtr t), (t))
DISPATCH(DumpRageTheatreRegsByName, (TheatrePtr t), (t))
