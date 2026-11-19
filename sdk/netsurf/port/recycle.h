/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: the browser's "Delete file" goes through the system Recycle Bin service, as Explorer's Delete does.
 *
 * The service is the Files model's (apps/files/recycle.inc, docs/design/recycle-bin.md): the same policy file
 * (Recycle Bin Properties: "Do not move files to the Recycle Bin", the maximum size, "Display delete confirmation dialog"),
 * the same RECYCLED folder and INFO2 records Files shows and restores from, the same fm_job engine. Removable media, the
 * bin's own items and Shift+Delete (CIUKI_RECYCLE_PERMANENT) delete for good. Nothing here depends on NetSurf or on the toolkit. */
#ifndef CIUKI_NETSURF_RECYCLE_H
#define CIUKI_NETSURF_RECYCLE_H
#include <stdint.h>

enum { CIUKI_RECYCLE_PERMANENT = 1 };	/* Shift+Delete: never the bin */

struct fm_vfs;
/* Test seams (NULL: the process's own file system and the kernel's media state). */
extern const struct fm_vfs *ciuki_recycle_vfs;
extern uint32_t (*ciuki_recycle_fixed_hook)(void);

/** How \a path would be deleted: \a *recycle is 1 when the file goes to the Recycle Bin (0: it is deleted for good, a
 *  removable or optical drive, the bin switched off for the drive, a file already in a bin, or CIUKI_RECYCLE_PERMANENT),
 *  \a *confirm is 1 when the policy asks first ("Display delete confirmation dialog"; a delete for good always asks).
 *  The policy file is read here; an unreadable one means the defaults. Returns 0, or -EINVAL for a path that is not
 *  absolute. */
int ciuki_recycle_plan(const char *path, unsigned flags, int *recycle, int *confirm);
/** Delete the regular file \a path. A file that is already gone is not an error (nothing recycled). Returns 0, or -errno:
 *  -EISDIR for anything that is not a regular file (never touched), -EFBIG when the file is larger than the bin may
 *  hold (it stays where it was), -ENAMETOOLONG when its path does not fit an INFO2 record (it stays), -EINVAL for a
 *  relative path. \a *recycled (may be NULL) is 1 when the file went to the Recycle Bin. */
int ciuki_recycle_delete(const char *path, unsigned flags, int *recycled);
/** As ciuki_recycle_delete(), and the delete takes part in the shell's Undo journal like any Files operation (Edit > Undo
 *  in Files restores a file this recycled; Explorer: FOF_ALLOWUNDO). \a *journaled (may be NULL) is 1 when an Undo level
 *  was recorded. A delete for good has no inverse: it clears the journal (0). A level that cannot be written never fails
 *  the delete (the journal is dropped, as in Files), and neither does a journal that cannot be created or locked (an
 *  unwritable settings folder): the delete runs again, still through the policy, without a level (\a *journaled 0). -EBUSY: another job holds the journal for more than two seconds;
 *  the file stays. */
int ciuki_recycle_delete_undo(const char *path, unsigned flags, int *recycled, int *journaled);
#endif
