/* Source identification, not hardware admission. SPDX-License-Identifier: MIT */
#ifndef CIUKI_RADEON_INVENTORY_H
#define CIUKI_RADEON_INVENTORY_H
#include <stdbool.h>
#include <stdint.h>
struct radeon_ddx_card {
    uint16_t device;
    unsigned family;
    bool mobility;
    bool integrated;
    bool single_crtc;
};
/* 0: a pre-R500 family through RV410, as classified by upstream's table.
 * -ENODEV: outside that source inventory. This does not claim board support. */
int radeon_ddx_card_info(uint16_t vendor, uint16_t device, struct radeon_ddx_card *);
struct xddx_hooks;
extern const struct xddx_hooks ciuki_radeon_hooks;
#endif
