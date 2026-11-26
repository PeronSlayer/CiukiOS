/* fx-folderids: the kernel's one way to name a machine folder. A path is
 * <drive><folder><"/"><leaf>, the folder chosen by its immutable ID from
 * config/native-layout-folders.json (src/shared/native_machine_locations.inc:
 * /CiukiOS/System/... on a native layout, the compatibility folder otherwise).
 * The native spelling is a fixed point of the layout view (no view source is a
 * prefix of it; fs/native_namespace.inc), and each pinned bootstrap anchor
 * (Update, Rollback, DOS) is a view of its own physical folder, so both
 * spellings name the same physical file through any table: no migration.
 * Kernel only: the layout fact is fs/native_namespace.c native_layout_active
 * (weak: a fixture without the namespace gets the compatibility folder, and
 * the code before the layout binds does too, as the logical spelling always
 * did). Never use it for the loader's pinned inputs (BOOT.CFG, HWPROF.CFG,
 * VMM.ELF), persisted identity strings or the layout machinery itself; those
 * stay literal and are classified retain.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_FOLDER_PATH_H
#define CIUKI_FOLDER_PATH_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <ciuki/ckm_export.h>
#include "../../../shared/native_locations.h"

/* Machine folder IDs (config/native-layout-folders.json). */
#define FOLDER_ID_SYSTEM 45u
#define FOLDER_ID_COMMANDS 46u
#define FOLDER_ID_APPLICATIONS 47u
#define FOLDER_ID_SERVICES 48u
#define FOLDER_ID_DRIVERS 49u
#define FOLDER_ID_SETTINGS 50u
#define FOLDER_ID_SECURITY 51u
#define FOLDER_ID_REGISTRY 52u
#define FOLDER_ID_ASSETS 53u
#define FOLDER_ID_FIRMWARE 62u
#define FOLDER_ID_LOGS 64u
#define FOLDER_ID_UPDATE 65u
#define FOLDER_ID_ROLLBACK 66u
#define FOLDER_ID_DOS 70u
#define FOLDER_ID_WIN16 71u
#define FOLDER_ID_WIN32 72u
#define FOLDER_ID_MODULES 90u   /* fx-kmod KM7: Y/Modules, the .CKM kernel modules (SEALED, machine) */

CKM_EXPORT bool native_layout_active(void) __attribute__((weak));
/* The folder alone ("/CiukiOS/System/Settings" or "/System/Settings"), NULL
 * for an ID without a machine location. */
static inline const char *folder_machine_path(uint32_t id)
{ return nl_name_machine_path(id, native_layout_active && native_layout_active()); }
/* drive: "C:", "" or NULL (for a caller that prefixes the drive itself);
 * leaf: a name or a relative path below the folder, never empty. false, with
 * out empty, when the ID has no location or the path does not fit. */
static inline bool folder_path(char *out, size_t size, const char *drive, uint32_t id, const char *leaf)
{
    const char *folder = folder_machine_path(id);
    const char *parts[] = {drive ? drive : "", folder ? folder : "", "/", leaf ? leaf : ""};
    size_t at = 0;
    if (!size) return false;
    out[0] = 0;
    if (!folder || !leaf || !*leaf) return false;
    for (size_t i = 0; i < 4; i++)
        for (const char *c = parts[i]; *c; c++) { if (at + 1 >= size) { out[0] = 0; return false; } out[at++] = *c; }
    out[at] = 0; return true;
}
/* The folder itself: <drive><folder>, no trailing separator (for a mkdir or
 * an enumeration). */
static inline bool folder_dir_path(char *out, size_t size, const char *drive, uint32_t id)
{
    const char *folder = folder_machine_path(id);
    const char *parts[] = {drive ? drive : "", folder ? folder : ""};
    size_t at = 0;
    if (!size) return false;
    out[0] = 0;
    if (!folder) return false;
    for (size_t i = 0; i < 2; i++)
        for (const char *c = parts[i]; *c; c++) { if (at + 1 >= size) { out[0] = 0; return false; } out[at++] = *c; }
    out[at] = 0; return true;
}
/* Same as folder_path with an extra directory level: <folder>/<dir>/<leaf>. */
static inline bool folder_path2(char *out, size_t size, const char *drive, uint32_t id, const char *dir, const char *leaf)
{
    if (!dir || !*dir || !leaf || !*leaf) { if (size) out[0] = 0; return false; }
    char rel[96]; size_t n = 0;
    for (const char *c = dir; *c; c++) { if (n + 2 >= sizeof(rel)) { if (size) out[0] = 0; return false; } rel[n++] = *c; }
    rel[n++] = '/';
    for (const char *c = leaf; *c; c++) { if (n + 1 >= sizeof(rel)) { if (size) out[0] = 0; return false; } rel[n++] = *c; }
    rel[n] = 0;
    return folder_path(out, size, drive, id, rel);
}
#endif
