/* SPDX-License-Identifier: MIT
 * fx-nv30 round 8: the nv30 profile module's answer to the nouveau winsys'
 * NV50+ screen entry points (ciukigl-nv30.dll; contract
 * docs/design/f7-family-nvidia-nv30.md 20.5, lead decision R4-G2 of
 * docs/design/gpu-platform-complete.md 13.3.6).
 *
 * The module serves the boards the kernel binds to the Linux 6.1.100 nouveau
 * port, NV30-NV4x and the NV6x IGPs (design D1/D2), whose screens Mesa
 * 21.3.9's unchanged winsys creates with nv30_screen_create
 * (src/gallium/winsys/nouveau/drm/nouveau_drm_winsys.c:88-93). The NV50 and
 * NVC0+ pipe drivers and the NV50+ shader compiler they call are not in the
 * module (sdk/gallium/profiles.py FAMILY_EXCLUDED_UNITS: the compiler needs
 * C++ containers outside the profiles' subset), yet the winsys still names
 * nv50_screen_create and nvc0_screen_create for chipsets 0x50-0x160
 * (:94-111). This unit defines both, only in the profile module (the host
 * module carries the real ones, profiles.FAMILY_PROFILE_GLUE): they create
 * no screen, which the winsys handles as an unsupported board (its err
 * path, :119-140: the device and the descriptor released, NULL returned),
 * so such a board gets the software provider. No kernel nominates this
 * family for those chipsets; nothing upstream is changed. */
#include <stddef.h>
#include "nouveau/nouveau_winsys.h"

struct nouveau_screen *nv50_screen_create(struct nouveau_device *dev)
{
    (void)dev;
    return NULL;
}

struct nouveau_screen *nvc0_screen_create(struct nouveau_device *dev)
{
    (void)dev;
    return NULL;
}
