/* linux/include/acpi/button.h v3.3 interface. CONFIG_ACPI_BUTTON is set
 * only for the original LVDS detection (acpi_video.h); acpi_lid_open reads
 * the kernel's cached _LID fact (acpi.c). No lid notifier is installed:
 * nouveau v3.3 polls the lid from detection only. */
#ifndef CIUKI_NV_ACPI_BUTTON_H
#define CIUKI_NV_ACPI_BUTTON_H
#include "ciuki_nouveau_linux.h"
#if defined(CONFIG_ACPI_BUTTON)
int acpi_lid_open(void);
#else
static inline int acpi_lid_open(void) { return 1; }
#endif
#endif
