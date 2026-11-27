/* SPDX-License-Identifier: MIT
 * fx-layout L5: display labels of the known folders of the native layout
 * (docs/design/native-layout-contract.md, folder table: "English display"
 * and "Italian display" columns; config/native-layout-folders.json). The
 * physical names stay English on disk; a label is presentation only, as a
 * localized desktop.ini name is on Windows (Microsoft Learn, "How to
 * customize folders with Desktop.ini"). A directory is never renamed for a
 * label, and a label is never parsed back into a path. */
#ifndef CIUKI_DESKUI_FOLDER_LABELS_H
#define CIUKI_DESKUI_FOLDER_LABELS_H
#include "../../sdk/libciuki/intl_runtime.h"
#include <stdint.h>
#include <stddef.h>
/* The English display name of a contract folder ID, or NULL when the
 * folder is shown by its physical name. */
static inline const char *du_folder_label_source(uint32_t id)
{
    static const struct { uint32_t id; const char *label; } labels[]={
        {3,N_("Users")},{5,N_("Desktop")},{6,N_("Documents")},{7,N_("Saved games")},{8,N_("Pictures")},
        {9,N_("Music")},{10,N_("Videos")},{11,N_("Downloads")},{12,N_("Start Menu")},{13,N_("Programs")},
        {14,N_("Startup")},{15,N_("Application data")},{16,N_("Roaming application data")},
        {17,N_("Local application data")},{18,N_("Temporary files")},{23,N_("Favorites")},{24,N_("Recent")},
        {25,N_("SendTo")},{26,N_("Templates")},{29,N_("Settings")},
        {33,N_("Shared")},{34,N_("Desktop")},{35,N_("Start Menu")},{36,N_("Programs")},{37,N_("Startup")},
        {38,N_("Documents")},{39,N_("Pictures")},{40,N_("Music")},{41,N_("Videos")},{42,N_("Favorites")},
        {43,N_("Templates")},{44,N_("Application data")},{45,N_("System")},{85,N_("Programs")}};
    for(size_t i=0;i<sizeof(labels)/sizeof(*labels);i++) if(labels[i].id==id) return labels[i].label;
    return NULL;
}
/* The label in the UI language (libdeskui's catalog), or NULL. */
static inline const char *du_folder_label(uint32_t id)
{
    const char *source=du_folder_label_source(id);
    return source ? D_("libdeskui",source) : NULL;
}
#endif
