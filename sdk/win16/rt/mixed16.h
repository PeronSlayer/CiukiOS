/* f5-19e mixed-width operations. The frozen abi16.h records stay intact.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_WIN16_MIXED16_H
#define CIUKI_WIN16_MIXED16_H
#include "rt16.h"
uint32_t w16_sel_width(struct w16_selector_manager *, uint16_t, bool);
uint32_t w16_sel_descriptor_set(struct w16_selector_manager *,uint16_t,uint32_t,uint32_t);
/* Check an owned segment, access rights and the complete offset range. */
uint32_t w16_linear32(const struct w16_selector_manager *, struct w16_address32,
                      uint32_t, bool, uint32_t *);
#endif
