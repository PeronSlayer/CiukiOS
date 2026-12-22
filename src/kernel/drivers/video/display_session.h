/* Common retained display lifetime; private to the kernel, no SDK ABI.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DISPLAY_SESSION_H
#define CIUKI_DISPLAY_SESSION_H
#include <stdbool.h>
#include <stdint.h>
int fbdev_session_begin(void);
bool fbdev_session_capable(void);
bool fbdev_session_retained(void);
bool fbdev_session_committed(void);
/* fx-chromerec Part 9 (review r6 finding 3), the "failed return = parked
 * again" contract of accel_ops.session: a failed session(ctx,next) leaves
 * the device as session(ctx,NULL) left it. (1) No registry claim of the
 * owner overlaps the legacy VGA decode (I/O 3B0h-3BBh and 3C0h-3DFh, memory
 * A0000h-BFFFFh), and no CPU alias of them remains. (2) Every display
 * register its EnterVT wrote is back at the state EnterVT saved on entry.
 * (3) Storage, heap, BOs and client authority stay retained, and the next
 * session(ctx,next) re-acquires. Legacy leases are CPU-only resources: the
 * GPU engine does not decode legacy I/O, and the A0000h window is a CPU
 * aperture, so their release never depends on the engine idle certificate.
 * fbdev_session_resume verifies (1) through the firmware broker's own
 * range query after every failed return; firmware is admitted on a held
 * session only when it holds (fbdev_firmware_ready). Sources: X.Org 1.7.7
 * xf86Init.c AbortDDX (LeaveVT for every screen with vtSema, then
 * xf86AccessLeave), Linux v6.1 drivers/pci/vgaarb.c vga_arb_release. */
int fbdev_session_resume(void);
/* Ordinary owner stop of a retained lifetime, followed by CPU publication.
 * Unsafe or transient stop failures retain the transaction for retry. */
int fbdev_session_abandon(void);
/* Unpublish a held session's committed frame for the firmware text step,
 * keeping its lease, owner and authority (fx-chromerec Part 8). */
int fbdev_session_withdraw(void);
int fbdev_session_aperture(uint32_t start, uint32_t bytes);
/* Optional common presentation lease: begin returns 0 (none), 1 (the
 * application's desktop grant is already suspended), or 2 (composition
 * still owns that grant). A negative result changes no lease state. */
int display_present_session_begin(void);
int display_present_session_end(bool restored);
bool display_present_drm_kept(unsigned pid,unsigned token);
#endif
