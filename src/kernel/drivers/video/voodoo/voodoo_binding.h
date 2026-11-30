/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12 round 2: the kernel binding's entry points (driver.c).
 * fx-integfix6 (display-driver-model.md DM12): generic code reaches them
 * only through the binding's descriptor voodoo_addin (ciuki/display_addin.h,
 * listed in drivers/video/addin.c): boot (core/init.c), call for
 * CIUKI_DRM_VOODOO_TOKEN (core/render3d_transport.c), process_exit
 * (proc/process.c), display_event on a lease grant, a lease revoke, the
 * secure attention sequence (core/display_present.c) and DOS full screen
 * (core/display.c); round 4: power_down in the terminal shutdown sequences
 * (core/power_quiesce.c; round 5: not at standby). The functions stay
 * external for the binding's host fixture (voodoo_binding_test.c). */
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
/* fx-voodoo12 round 4, round 5 (point 1): the terminal power sequences'
 * grGlideShutdown for a session whose process has not exited
 * (voodoo_owner_power_down). Bounded; never refuses. Standby does not call
 * it: the 3dfx Windows 9x driver has no APM suspend/resume handling. */
void voodoo_power_down(void);
/* The PCI configuration registers the upstream sequences write. */
bool voodoo_config_write_allowed(uint32_t offset);
/* fx-bootmap3: the binding's resident backing; fx-kmod: VOODOO.CKM's module init (module.c). */
int voodoo_buffers_reserve(void);

#endif
