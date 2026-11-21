/* fx-sshchk round 4: the system's internal folders, one rule for every view.
 *
 * At a volume root (/, /mnt/<letter> other than C:, or a UNC share root
 * //server/share) the Recycle Bin's folder (RECYCLED, or RECYCLER as NT
 * names it) is a system folder, and at the root of C: the POSIX mount
 * points dev, mnt and tmp are too. They carry the hidden and system
 * attributes as Windows' own system folders do (fx-sshchk item 7), so a
 * view shows them only with "Show hidden files" on and "Hide protected
 * operating system files" off. Files (apps/files/model.c fm_hidden), DIR and
 * the toolkit's Open/Save As and Browse For Folder dialogs
 * (apps/libdeskui/dialog.c) all use this header, so they cannot drift.
 * Names compare case-insensitively in ASCII, which is exact for these
 * ASCII-only names. Header-only: libdeskui and Files both include it. */
#ifndef CIUKI_DESKTOP_SYSTEM_FOLDERS_H
#define CIUKI_DESKTOP_SYSTEM_FOLDERS_H
#include <string.h>

static inline int desk_system_folder_equal(const char *a, const char *b)
{
    for (;; a++, b++) {
        unsigned x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'A' && x <= 'Z') x += 32u;
        if (y >= 'A' && y <= 'Z') y += 32u;
        if (x != y) return 0;
        if (!x) return 1;
    }
}
/* /, /mnt/<letter> (not c: C: is /), or //server/share exactly. */
static inline int desk_volume_root(const char *path)
{
    if (!path || path[0] != '/') return 0;
    if (!path[1]) return 1;
    if (!strncmp(path, "/mnt/", 5)) {
        unsigned c = (unsigned char)path[5];
        if (c >= 'A' && c <= 'Z') c += 32u;
        return c >= 'a' && c <= 'z' && c != 'c' && !path[6];
    }
    if (path[1] != '/') return 0;
    const char *share = strchr(path + 2, '/');
    if (!share || share == path + 2 || !share[1] || share[1] == '/') return 0;
    return !strchr(share + 1, '/');
}
/* 1 when <parent>/<name> is one of the system's internal folders. */
static inline int desk_system_folder(const char *parent, const char *name)
{
    static const char *const internal[] = {"dev", "mnt", "tmp"};
    if (!parent || !name) return 0;
    if (desk_volume_root(parent) && (desk_system_folder_equal(name, "RECYCLED") || desk_system_folder_equal(name, "RECYCLER")))
        return 1;
    if (strcmp(parent, "/")) return 0;
    for (unsigned i = 0; i < sizeof(internal) / sizeof(internal[0]); i++)
        if (desk_system_folder_equal(name, internal[i])) return 1;
    return 0;
}
#endif
