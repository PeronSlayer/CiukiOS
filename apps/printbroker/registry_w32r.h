/* The print broker's machine-registry effects through the SYSTEM REGISTRY broker's Win32 protocol
 * (W32R requests, sdk/win32/include/w32/server.h, over sdk/libreg/transport.h). Only the driver key of the
 * Point and Print layout is ever written or removed; the signing policy is read. SPDX-License-Identifier: MIT */
#ifndef CIUKI_PRINTBROKER_REGISTRY_W32R_H
#define CIUKI_PRINTBROKER_REGISTRY_W32R_H
#include "../libprint/pointprint_registry.h"
#include "../../sdk/libreg/transport.h"

/* Creates the key (replacing an existing key of the same path completely) with exactly these values; 0 or -errno. */
int ppb_reg_put(struct reg_remote *, const struct pp_reg_key *);
/* Removes one key (never an ancestor): 0, also when it is absent. */
int ppb_reg_remove(struct reg_remote *, const char *path);
/* HKLM\Software\Microsoft\Driver Signing\Policy: the kit's four little-endian bytes, absent -> 0 (Windows 98 default). */
int ppb_reg_policy(struct reg_remote *, unsigned *policy);
/* Only paths below the Windows 4.0 drivers key may be put or removed (the broker installs nothing else). 0 or -EACCES. */
int ppb_reg_path_allowed(const char *path);
#endif
