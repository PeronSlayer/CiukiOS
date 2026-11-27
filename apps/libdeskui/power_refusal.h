/* fx-hlautorun: the component that refused an orderly shutdown or restart,
 * as call 73 QUERY reports it in bits 8-15 (CIUKI_POWER_COMPONENT_*) with
 * its instance in bits 16-23 (the ATA channel of DISK). Shared by the logon
 * screen (UI_STATE flags carry the same bits), the desktop and Setup, so
 * every shutdown message names the same component in the same words.
 * Header only. SPDX-License-Identifier: MIT */
#ifndef CIUKI_DESKUI_POWER_REFUSAL_H
#define CIUKI_DESKUI_POWER_REFUSAL_H
#include <ciuki/abi.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "../../sdk/libciuki/intl_runtime.h"   /* fx-l10n: texts of the libdeskui domain */
#define DU_POWER_TR(s) ciuki_dgettext("libdeskui", (s))
/* A phrase for BITS (QUERY's value, or UI_STATE flags), written to BUF; NULL
 * when no component is named (the caller keeps its generic text). */
static inline const char *du_power_refused_phrase(uint32_t bits, char *buf, size_t n)
{
    uint32_t component=(bits&CIUKI_POWER_REFUSED_MASK)>>CIUKI_POWER_REFUSED_SHIFT;
    uint32_t instance=(bits&CIUKI_POWER_INSTANCE_MASK)>>CIUKI_POWER_INSTANCE_SHIFT;
    if (!buf || !n) return NULL;
    switch (component) {
    case CIUKI_POWER_COMPONENT_STORAGE: snprintf(buf,n,"%s",DU_POWER_TR(N_("the disk cache (storage flush)"))); break;
    case CIUKI_POWER_COMPONENT_NETWORK: snprintf(buf,n,"%s",DU_POWER_TR(N_("the network adapter"))); break;
    case CIUKI_POWER_COMPONENT_AUDIO: snprintf(buf,n,"%s",DU_POWER_TR(N_("the sound device"))); break;
    case CIUKI_POWER_COMPONENT_USB: snprintf(buf,n,"%s",DU_POWER_TR(N_("a USB controller"))); break;
    case CIUKI_POWER_COMPONENT_DISK: snprintf(buf,n,DU_POWER_TR(N_("the disk or CD-ROM controller ata%u")),(unsigned)instance); break;
    case CIUKI_POWER_COMPONENT_PROVIDER: snprintf(buf,n,"%s",DU_POWER_TR(N_("the power-off firmware (ACPI or APM)"))); break;
    default: return NULL;
    }
    return buf;
}
/* The terminal "reset required" text of an UNCERTAIN shutdown, with the
 * refusing component when QUERY named one. ERROR is the positive errno. */
static inline void du_power_uncertain_text(char *buf, size_t n, int error, uint32_t bits)
{
    char who[64];
    if (du_power_refused_phrase(bits,who,sizeof(who)))
        snprintf(buf,n,DU_POWER_TR(N_("Shutdown could not complete (error %d).\nIt could not stop %s safely.\nIts resources remain reserved.\nUse the computer's reset button to restart CiukiOS.")),error,who);
    else
        snprintf(buf,n,DU_POWER_TR(N_("Shutdown could not complete (error %d).\nA device or disk could not be stopped safely.\nIts resources remain reserved.\nUse the computer's reset button to restart CiukiOS.")),error);
}
#endif
