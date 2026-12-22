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
