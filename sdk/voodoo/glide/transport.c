/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 2: the CiukiOS transport of the glue's CM_VOODOO_*
 * requests (glue.h). One request is one render3d call: action CIUKI_R3D_DRM,
 * kind CIUKI_DRM_CONTROL, token CIUKI_DRM_VOODOO_TOKEN (abi.h: the 3D-only
 * board's client, independent of any display lease; generation ignored),
 * resource = the request, address/bytes = the record, which the kernel
 * copies in once and back after the request. The exchange is the module's
 * render3d exchange (sdk/mesa/device.h cm_exchange), which sets address and
 * performs the call; its result is 0 or a negative errno. */
#include <stdint.h>
#include <string.h>
#ifdef CIUKI_MESA_PE
#define _WIN32 1
#endif
#include <ciuki/abi.h>
#ifdef CIUKI_MESA_PE
#undef _WIN32
#endif
#include "glue.h"

static cm_voodoo_glide_exchange_fn exchange;
static void *exchange_ctx;

void cm_voodoo_glide_set_exchange(cm_voodoo_glide_exchange_fn fn, void *ctx)
{
    exchange = fn;
    exchange_ctx = ctx;
}
int cm_voodoo_glide_exchange_call(unsigned command, void *record, uint32_t bytes)
{
    struct ciuki_w32_render3d_args a;
    if (!exchange) return -19;
    memset(&a, 0, sizeof(a));
    a.header = (struct ciuki_w32_header){1, sizeof(a), W32_RENDER3D, 0};
    a.action = CIUKI_R3D_DRM;
    a.kind = CIUKI_DRM_CONTROL;
    a.token = CIUKI_DRM_VOODOO_TOKEN;
    a.resource = command;
    a.bytes = record ? bytes : 0u;
    return exchange(exchange_ctx, &a, record);
}
