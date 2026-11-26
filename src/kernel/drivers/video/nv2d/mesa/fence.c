/* SPDX-License-Identifier: GPL-2.0-only
 * Keep nouveau_drv.h's inline nouveau_fence_wait bound to the containment
 * wrapper, including calls from nouveau_fence_sync in this same unit.
 * Rename only the original definition, after its header has been parsed.
 * Passing -D on the upstream unit would also rename the inline's call and
 * let same-unit waits bypass timeout containment. Upstream bytes unchanged. */
#include "drmP.h"
#include "nouveau_drv.h"
#define __nouveau_fence_wait ciuki_nv_linux_fence_wait
#include "../../../../../../third_party/linux-nouveau-3.3/drivers/gpu/drm/nouveau/nouveau_fence.c"
