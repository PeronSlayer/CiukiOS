/* fx-folderids round 2: the user-mode twin of the kernel's folder-ID helper
 * (src/kernel/include/ciuki/folder_path.h). A user program names a machine
 * folder (SETTINGS 50, LOGS 64, ...: config/native-layout-folders.json) by
 * its immutable ID and gets this session's spelling of it:
 *  - a native session (the committed profile root in USERPROFILE is
 *    /CiukiOS/Users/<folder>, the session's layout as the kernel launched it;
 *    docs/validation/fx-layout.md R3-5, the same test as
 *    apps/desktop/profile.h profile_root_path): the native folder,
 *    /CiukiOS/System/Settings/<leaf>;
 *  - anything else (a layout-0 session, a profile-less SYSTEM service, a
 *    host test): the caller's own layout-0 literal, returned unchanged. On a
 *    native volume that spelling still names the same physical file through
 *    the kernel's layout view, so a profile-less program needs no layout fact
 *    (R3-5: no program infers the layout from a directory or the PATH).
 * Locations only, never a right: the kernel authorizes every access.
 * Private application helper, not an SDK interface (no ABI record).
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_MACHINE_FOLDERS_H
#define CIUKI_MACHINE_FOLDERS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "../../src/shared/native_locations.h"

#define CIUKI_FOLDER_SYSTEM 45u
#define CIUKI_FOLDER_SETTINGS 50u
#define CIUKI_FOLDER_SECURITY 51u
#define CIUKI_FOLDER_LOGS 64u

/* The session's layout fact: a committed native profile root. */
static inline bool ciuki_session_native(void)
{
    const char *root = getenv("USERPROFILE");
    return root && !strncmp(root, "/CiukiOS/Users/", 15) && nl_location_native_path(root);
}
/* The folder of ID in this session: the native folder on a native session,
 * LEGACY (unchanged, may be NULL) otherwise or for an ID without a location. */
static inline const char *ciuki_machine_folder(uint32_t id, const char *legacy)
{
    const char *native = ciuki_session_native() ? nl_name_machine_path(id, true) : NULL;
    return native ? native : legacy;
}
/* The part of LEGACY_PATH below the layout-0 folder of ID ("desktop.cfg"
 * for "/system/settings/desktop.cfg" and ID 50; case-insensitive, as FAT),
 * "" for the folder itself, NULL when LEGACY_PATH is not inside it. */
static inline const char *ciuki_machine_leaf(uint32_t id, const char *legacy_path)
{
    const char *folder = nl_name_machine_path(id, false);
    size_t n = folder ? strlen(folder) : 0;
    if (!folder || !legacy_path || strncasecmp(legacy_path, folder, n)) return NULL;
    if (!legacy_path[n]) return legacy_path + n;
    return legacy_path[n] == '/' && legacy_path[n + 1] ? legacy_path + n + 1 : NULL;
}
/* LEGACY_PATH, a complete layout-0 path inside folder ID (a literal the
 * program used before), in this session's spelling: OUT holding
 * "<native folder>[/<leaf>]" on a native session, LEGACY_PATH itself
 * otherwise, and also when it is not inside the folder or OUT is too small
 * (the view keeps that spelling valid). Never NULL for a non-NULL path. */
static inline const char *ciuki_machine_path(uint32_t id, const char *legacy_path, char *out, size_t cap)
{
    const char *leaf = ciuki_machine_leaf(id, legacy_path);
    const char *native = leaf && ciuki_session_native() ? nl_name_machine_path(id, true) : NULL;
    if (!native || !out || !cap) return legacy_path;
    int n = snprintf(out, cap, "%s%s%s", native, *leaf ? "/" : "", leaf);
    return n >= 0 && (size_t)n < cap ? out : legacy_path;
}
/* The same, in place: PATH (a buffer of CAP bytes holding a layout-0 path
 * inside folder ID) is rewritten to the native folder on a native session.
 * 0 when done or nothing to do; -1 when the native spelling does not fit
 * (PATH unchanged, still valid through the view). */
static inline int ciuki_machine_respell(uint32_t id, char *path, size_t cap)
{
    const char *leaf = ciuki_machine_leaf(id, path);
    const char *native = leaf && ciuki_session_native() ? nl_name_machine_path(id, true) : NULL;
    if (!native) return 0;
    size_t old = strlen(nl_name_machine_path(id, false)), now = strlen(native), tail = strlen(path + old);
    if (now + tail + 1 > cap) return -1;
    memmove(path + now, path + old, tail + 1);
    memcpy(path, native, now);
    return 0;
}
/* Shorthands for the two folders the directive names. */
static inline int ciuki_settings_respell(char *path, size_t cap)
{ return ciuki_machine_respell(CIUKI_FOLDER_SETTINGS, path, cap); }
static inline const char *ciuki_settings_path(const char *legacy_path, char *out, size_t cap)
{ return ciuki_machine_path(CIUKI_FOLDER_SETTINGS, legacy_path, out, cap); }
static inline const char *ciuki_logs_path(const char *legacy_path, char *out, size_t cap)
{ return ciuki_machine_path(CIUKI_FOLDER_LOGS, legacy_path, out, cap); }
#endif
