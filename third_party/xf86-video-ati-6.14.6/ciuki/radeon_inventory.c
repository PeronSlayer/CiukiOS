/* Upstream's generated classification is the only chip table.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#include "radeon.h"
#include "radeon_chipinfo_gen.h"
#include "radeon_inventory.h"

int radeon_ddx_card_info(uint16_t vendor, uint16_t device, struct radeon_ddx_card *out)
{
    if (!out) return -22;
    *out = (struct radeon_ddx_card){0};
    if (vendor != 0x1002) return -19;
    for (unsigned i = 0; i < sizeof(RADEONCards) / sizeof(RADEONCards[0]); i++) {
        const RADEONCardInfo *card = &RADEONCards[i];
        if (card->pci_device_id != device || card->chip_family > CHIP_FAMILY_RV410) continue;
        out->device = device;
        out->family = card->chip_family;
        out->mobility = card->mobility;
        out->integrated = card->igp;
        out->single_crtc = card->nocrtc2;
        return 0;
    }
    return -19;
}
