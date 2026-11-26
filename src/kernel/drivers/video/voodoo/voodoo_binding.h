/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12 round 2: the kernel binding's entry points (driver.c). The
 * callers name them weakly: core/init.c (voodoo_boot), core/
 * render3d_transport.c (voodoo_render3d_call for CIUKI_DRM_VOODOO_TOKEN),
 * proc/process.c (voodoo_process_exit) and core/display_present.c
 * (voodoo_display_event on a lease grant, a lease revoke and the secure
 * attention sequence). Round 4: core/power_quiesce.c (voodoo_power_down
 * in the terminal shutdown sequences and before standby). */
#ifndef CIUKI_VOODOO_BINDING_H
#define CIUKI_VOODOO_BINDING_H
#include <stdbool.h>
#include <stdint.h>
struct process;
struct proc_thread;
struct ciuki_w32_render3d_args;
void voodoo_boot(void);
uint32_t voodoo_render3d_call(struct proc_thread *, struct ciuki_w32_render3d_args *);
void voodoo_process_exit(struct process *);
/* pid: the program a lease was granted to ("grant"), or 0; reason: "grant",
 * "revoke", "attention". */
void voodoo_display_event(uint32_t pid, const char *reason);
/* fx-voodoo12 round 4 (point 8): Glide's grGlideShutdown for the board
 * kept initialised since its first session (voodoo_owner_power_down):
 * final at the terminal shutdown, !final before standby. Bounded; never
 * refuses. */
void voodoo_power_down(bool final);
/* The PCI configuration registers the upstream sequences write. */
bool voodoo_config_write_allowed(uint32_t offset);
#endif
