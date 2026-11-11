/* SPDX-License-Identifier: LGPL-2.1-or-later
 * fx-bc-net7 (AX-8): the TAPI core's registry callbacks (struct tc_registry)
 * over the w32srv registry RPC that native programs already use
 * (apps/files/registry_transport.c): HKLM\System\CurrentControlSet\Services\
 * Class\Modem and the per-user Telephony locations are the same keys
 * tapi32.dll and Control Panel > Modems read and write. REG_SZ travels as
 * UTF-16LE on the wire and as UTF-8 in the TAPI core. */
#ifndef CIUKI_SERIAL_REGISTRY_H
#define CIUKI_SERIAL_REGISTRY_H
#include "../../sdk/win32/tapi32/core.h"
#include <stdint.h>
typedef uint32_t (*serial_registry_exchange)(const void *in, uint32_t in_bytes, void *out, uint32_t cap, uint32_t *used);
struct serial_registry { serial_registry_exchange exchange; };
void serial_registry_bind(struct serial_registry *, serial_registry_exchange, struct tc_registry *);
#endif
