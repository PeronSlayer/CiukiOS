/* SPDX-License-Identifier: GPL-2.0-only
 * The original LVDS detection (nouveau_connector.c:336-371) and its two
 * services in acpi.c see Linux's CONFIG_ACPI/CONFIG_ACPI_BUTTON declarations
 * (nouveau_drv.h, <acpi/button.h>). Every other unit keeps Linux's
 * !CONFIG_ACPI inlines: nouveau_acpi.c's _DSM mux/Optimus, switcheroo and
 * _ROM paths serve hybrid-graphics laptops only.
 */
#include "ciuki_nouveau_linux.h"
#define CONFIG_ACPI 1
#define CONFIG_ACPI_BUTTON 1
