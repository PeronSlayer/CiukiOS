/* SPDX-License-Identifier: GPL-2.0-only
 * fx-intelops round 2: include/linux/pnp.h for drivers/acpi/video_detect.c,
 * which reaches it through linux/apple-gmux.h: without CONFIG_APPLE_GMUX the
 * header names struct pnp_dev in a prototype only (ciuki_linuxdrm_acpi.h
 * declares it). No PnP bus is provided. */
#ifndef CIUKI_LINUXDRM_GLUE_LINUX_PNP_H
#define CIUKI_LINUXDRM_GLUE_LINUX_PNP_H
#include <ciuki_linuxdrm_acpi.h>
#endif
