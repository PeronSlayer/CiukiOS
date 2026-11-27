/* SPDX-License-Identifier: GPL-2.0-only
 * fx-kmod K2 (docs/design/kernel-modules.md KM2, section 5 K2): NVIDIA.CKM
 * without the Linux 6.1.100 nouveau port (scripts/build_kernel.py
 * NOUVEAU61_LINK off). The 2D owner (adapter.c) reaches that port through
 * nv2d_nv61_port only (nv2d.h); this file is the definition of the pointer
 * when the port's object is not in the module, so that no reference to it
 * is left undefined or weak. With the port linked, nouveau61_platform.c
 * defines the pointer and this file is not built into the module. */
#include <stdint.h>
#include <stdbool.h>
#include "nv2d.h"
const struct nv2d_nv61_operations *const nv2d_nv61_port = 0;
