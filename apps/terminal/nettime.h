/* SPDX-License-Identifier: MIT
 * fx-bc-acc1 TM-3: the SMB negotiate exchange behind NET TIME (nettime.c). */
#ifndef CIUKI_TERMINAL_NETTIME_H
#define CIUKI_TERMINAL_NETTIME_H
#include <stddef.h>
#include <stdint.h>
struct nettime { int64_t utc_seconds; uint32_t milliseconds; int zone_minutes; };
/* The direct-TCP SMB_COM_NEGOTIATE request; its length, 0 when cap is too small. */
size_t nettime_request(uint8_t *out, size_t cap);
/* Total frame length announced by the 4-byte header (0 while incomplete). */
size_t nettime_frame_length(const uint8_t *in, size_t n);
/* 0 and the server's UTC time, or -1 malformed, -2 refused, -3 another dialect, -4 no clock. */
int nettime_parse(const uint8_t *in, size_t n, struct nettime *out);
#endif
