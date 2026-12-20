/* SPDX-License-Identifier: GPL-2.0-only
 * Typed owner services for the original LVDS detector. Keep Linux ACPI
 * configuration, including nouveau_drm's layout, common to every unit. */
#ifndef CIUKI_NV61_ACPI_H
#define CIUKI_NV61_ACPI_H
struct drm_device;
struct drm_connector;
void *nouveau_acpi_edid(struct drm_device *, struct drm_connector *);
#endif
