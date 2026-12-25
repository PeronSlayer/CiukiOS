/* Optional AGP module absent: installing callbacks must be atomic.
 * SPDX-License-Identifier: MIT */
#include "../../src/kernel/drivers/video/xddx/include/services.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
int main(void)
{
    struct xddx_services services = {.ctx = (void *)(uintptr_t)0x81u};
    struct xddx_services before = services;
    assert(xddx_kernel_agp_services(&services) == -19);
    assert(!memcmp(&services, &before, sizeof(before)));
    puts("XDDX optional kernel AGP provider absent: no partial callbacks PASS");
    return 0;
}
