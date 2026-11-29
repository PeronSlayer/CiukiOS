/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS (fx-sis315 round 2): the SiS 315/330 3D session of the sis315 display provider and its
 * DRM frontend (the shared transport, drivers/video/drm). Family-private: no process or SDK ABI.
 * The session wraps sis315_3d_owner.c with the provider's resources: the claim and kernel view
 * of the 3D video memory, the durable attempt marker, the presenter section and the stop path.
 * Admitted in round 3 (lead decision 2026-11-28): R3D_UNQUALIFIED with sis315_3d_backend, the
 * first-use functional test at every session open, hangs quarantine the provider, a failed test
 * or a retained marker loses the 3D path only (docs/design/gpu-historical-ports.md, "Round 19"). */
#ifndef CIUKI_SIS315_3D_GL_H
#define CIUKI_SIS315_3D_GL_H
#include <stdbool.h>
#include <stdint.h>
#include "sis315_3d_owner.h"

/* The private DRM numbers (ciuki_drm_info.driver): the next free id after the Riva 128's 16.
 * CONTROL SUBMIT carries `bytes`/4 stream words; IDLE carries nothing. */
#define SIS315_DRM_DRIVER_ID 17u
#define SIS315_DRM_CMD_SUBMIT 1u
#define SIS315_DRM_CMD_IDLE 2u

struct vfs;
struct render3d_backend;
/* From the provider (register.c). */
void sis315_3d_bind_vfs(struct vfs *);
/* The provider's stop, presenter held: closes a DRM client and the session (revoke, idle proof,
 * hand-back, claim release). 0 when nothing is open. */
int sis315_3d_stop(void);
/* attempt_retire: clears the marker of a session closed under the presenter. */
int sis315_3d_attempt_retire(struct vfs *);
const struct render3d_backend *sis315_3d_backend(void);
/* SIS.CKM exit: returns the kernel view reservation when no session holds it. */
void sis315_3d_module_release(void);

/* Accessors register.c provides for this unit. */
struct sis_engine;
struct pci_func;
struct sis_engine *sis315_3d_engine(void);
const struct pci_func *sis315_3d_pci(void);
bool sis315_3d_blocked(void);
void sis315_3d_quarantine(const char *why);
/* The chip class of the vendor ICD for a PCI device (0x400, 0x800) or 0 (unsupported, E1). */
unsigned sis315_3d_class(uint16_t device);
#endif
