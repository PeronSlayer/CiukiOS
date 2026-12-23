/* Exercise the exact production stop_adapter with a DDX-owned lifetime.
 * This composition has a direct Mesa file and no registered render owner.
 * SPDX-License-Identifier: MIT */
#include "src/kernel/drivers/video/unichrome/driver.c"
int uc3d_owner_stop(struct uc_engine *e) { (void)e;return 0; }
static int chrome_engine_stop(void *ctx) { return uc_ddx_stop(ctx); }
int chrome_adapter_stop(struct uc_engine *e)
{
    engine_stop=chrome_engine_stop;
    return stop_adapter(e);
}
