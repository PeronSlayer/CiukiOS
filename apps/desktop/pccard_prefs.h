/* SPDX-License-Identifier: MIT
 * fx-cardbus round 2: the per-user options of Windows 98's PC Card (PCMCIA)
 * Properties, kept as "key=0|1" lines of the user's desktop.cfg like
 * power_meter= (docs/design/pccard-cardbus.md 8). A missing line is the
 * Windows 98 default: the icon shown, the warning shown, the beeps on.
 *   pccard_tray=0|1      "Show control on taskbar"
 *   pccard_warning=0|1   "Display warning if card is removed before it is stopped"
 *   pccard_sounds=0|1    0: "Disable PC card sound effects" is checked
 * Shared by the shell (shell_pccard.inc) and Control Panel (pccard.inc). */
#ifndef CIUKI_PCCARD_PREFS_H
#define CIUKI_PCCARD_PREFS_H
#include "session_prefs.h"
#define DESK_PCCARD_TRAY "pccard_tray"
#define DESK_PCCARD_WARNING "pccard_warning"
#define DESK_PCCARD_SOUNDS "pccard_sounds"
struct desk_pccard_prefs { int tray, warning, sounds; };
static inline struct desk_pccard_prefs desk_pccard_prefs(const char *extra)
{
    return (struct desk_pccard_prefs){desk_secure_pref(extra, DESK_PCCARD_TRAY), desk_secure_pref(extra, DESK_PCCARD_WARNING),
                                      desk_secure_pref(extra, DESK_PCCARD_SOUNDS)};
}
#endif
