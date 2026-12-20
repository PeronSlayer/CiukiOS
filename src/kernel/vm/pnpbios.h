/* Private kernel PnP BIOS real-mode broker. No DOS/user entry.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_VM_PNPBIOS_H
#define CIUKI_VM_PNPBIOS_H
#include <stdbool.h>
#include <stdint.h>
struct pnpbios_entry { uint16_t offset,segment,data_segment; };
/* Function 0: buffer[0..3] = node count, maximum size. Function 1: *node
 * selects a node and returns its successor, buffer receives the whole node.
 * Function 2: *node and buffer supply the node. Functions 3/4: buffer[0..1]
 * receives Get Event's message / supplies Send Message's message; node is
 * unused. Get Event preserves the message even on a BIOS error (event 4
 * reports the configuration-change error in AX). current selects control 1
 * (volatile), false control 2 (boot). Returns BIOS AX, or negative errno.
 * Buffers fit the broker's existing reserved real-mode work area, otherwise
 * -ENOMEM. Calls serialize with video/input/APM; only PnP is fault-latched. */
int biosvm_pnp_call(const struct pnpbios_entry *,unsigned,uint8_t *,uint8_t *,unsigned,bool);
#endif
