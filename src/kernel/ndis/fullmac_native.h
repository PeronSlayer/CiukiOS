/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_FULLMAC_NATIVE_H
#define CIUKI_NDIS_FULLMAC_NATIVE_H
#include <stdbool.h>
#include <stdint.h>
struct ndis_native;
struct ndis_fullmac_native;
struct trap_frame;
/* A PE miniport leaves n->fullmac NULL. A converted LE image gets a real
 * NDIS3 engine and ndis_services.fullmac points to it before DriverEntry. */
int ndis_native_fullmac_init(struct ndis_native *);
int ndis_native_fullmac_start(struct ndis_native *,uint32_t driver,uint32_t path);
void ndis_native_fullmac_poll(struct ndis_native *);
/* 1 completely halted, 0 asynchronous close/remove/unload in progress,
 * -1 failure. No image or pool is released until the caller fences it. */
int ndis_native_fullmac_halt(struct ndis_native *);
/* Actual terminal system shutdown only: 1 callbacks completed, 0 pending,
 * -1 failure. No Close/Remove/Unload, and no card-idle claim. */
int ndis_native_fullmac_shutdown(struct ndis_native *);
void ndis_native_fullmac_release(struct ndis_native *);
/* Existing installed/control worker OIDs use the same reported control
 * fields as miniports. This queues the MAC RequestHandler with an actual
 * NDIS_REQUEST and completes those fields from that request's counts. */
int ndis_native_fullmac_oid(struct ndis_native *,bool set,uint32_t oid,const void *,uint32_t bytes);
/* Administrative pause: unbind/drain all foreign opens before filtering
 * native reception off; Enable republishes the adapter. 1 done, 0 pending,
 * -1 failure. Device removal still requires Halt and the hardware fence. */
int ndis_native_fullmac_admin(struct ndis_native *,bool enabled);
/* Nested TransferData runs before the MAC indication returns; result stays
 * kernel-owned until the engine consumes it. Same return conventions as the
 * existing NT-wait/miniport continuation helpers. */
bool ndis_native_fullmac_inline(const struct ndis_native *);
int ndis_native_fullmac_park(struct ndis_native *,struct trap_frame *);
int ndis_native_fullmac_resume(struct ndis_native *,struct trap_frame *);
#endif
