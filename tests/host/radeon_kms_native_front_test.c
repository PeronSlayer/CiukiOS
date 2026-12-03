/* Real Radeon provider over the module/TTM front fixture. No fbdev native
 * worker is substituted here. SPDX-License-Identifier: GPL-2.0-only */
#include "../../src/kernel/drivers/video/radeon2d/kms_front.h"
#include <ciuki/kernel.h>
#include "radeon_kms_harness.h"
#include <stdio.h>

struct provider_test {
    struct radeon_kms_native_front front;
    int applied, calls, error;
};
static int mapped(void *ctx, const struct fb_device *frame, int applied)
{
    struct provider_test *q = ctx;
    q->calls++;
    if (!frame || !frame->mapped || frame->phys != q->front.bo.physical || applied != q->applied ||
        frame->size != q->front.bo.bytes || frame->width != q->front.bo.width ||
        frame->height != q->front.bo.height || frame->pitch != q->front.bo.pitch ||
        frame->bpp != 32 || frame->red_size != 8 || frame->red_pos != 16 || frame->green_size != 8 ||
        frame->green_pos != 8 || frame->blue_size != 8 || frame->blue_pos ||
        frame->rsvd_size != 8 || frame->rsvd_pos != 24) return -991;
    unsigned long long independent = 0;
    int type = -1;
    if (rk_front_mapping_query(frame->mapped, q->front.bo.bytes, &independent, &type) ||
        independent != frame->phys || type != applied) return -992;
    if (rk_front_probe(q->front.bo.framebuffer, 3) != -EBUSY ||
        radeon_kms_ddx_front_release(q->front.fd, &q->front.bo) != -EBUSY ||
        radeon_kms_ddx_close(q->front.fd) != -EBUSY ||
        radeon_kms_native_front_access(&q->front, mapped, q) != -EBUSY) return -993;
    ((volatile uint32_t *)frame->mapped)[1] = 0x00a1b2c3;
    return q->error;
}
int rk_native_front_provider(int fd, const struct radeon_kms_front *held)
{
#define PROVIDER_CHECK(c) do { if (!(c)) { fprintf(stderr, "native provider line %d: %s\n", __LINE__, #c); return __LINE__; } } while (0)
    struct provider_test q = {.front = {.fd = fd, .bo = *held}, .applied = 1};
    PROVIDER_CHECK(radeon_kms_native_front_access(NULL, mapped, &q) == -EINVAL);
    PROVIDER_CHECK(radeon_kms_native_front_access(&q.front, NULL, &q) == -EINVAL);
    PROVIDER_CHECK(!radeon_kms_native_front_access(&q.front, mapped, &q) && q.calls == 1);
    q.error = -EINVAL;
    PROVIDER_CHECK(radeon_kms_native_front_access(&q.front, mapped, &q) == -EINVAL && q.calls == 2);
    q.error = 0;
    PROVIDER_CHECK(!radeon_kms_native_front_access(&q.front, mapped, &q) && q.calls == 3);
    int errors[] = {0, 0, -95, -13, -5, -95, -95};
    for (int fault = 2; fault <= 6; fault++) {
        rk_iomap_fault(fault);
        PROVIDER_CHECK(radeon_kms_native_front_access(&q.front, mapped, &q) == errors[fault] && q.calls == 3);
    }
    rk_iomap_fault(1); q.applied = 2;
    PROVIDER_CHECK(!radeon_kms_native_front_access(&q.front, mapped, &q) && q.calls == 4);
    rk_iomap_fault(0);
    int pins = rk_front_probe(held->framebuffer, 0);
    PROVIDER_CHECK(pins > 0);
    PROVIDER_CHECK(!rk_front_probe(held->framebuffer, 3)); /* reserve the actual BO */
    PROVIDER_CHECK(radeon_kms_native_front_access(&q.front, mapped, &q) == -EBUSY && q.calls == 4);
    PROVIDER_CHECK(!rk_front_probe(held->framebuffer, 4));
    for (int usage = 5; usage <= 6; usage++) {
        PROVIDER_CHECK(!rk_front_probe(held->framebuffer, usage));
        PROVIDER_CHECK(radeon_kms_native_front_access(&q.front, mapped, &q) == -EBUSY && q.calls == 4);
        PROVIDER_CHECK(!rk_front_probe(held->framebuffer, 7));
    }
    PROVIDER_CHECK(rk_front_probe(held->framebuffer, 0) == pins);
    puts("native front provider: real BO reservation/pins/fences, authoritative WC/UC, errors and recursive transport exclusion PASS");
    return 0;
#undef PROVIDER_CHECK
}
