/* SPDX-License-Identifier: MIT
 * Shared native document publication. A stage is closed and synced before
 * calling. Existing regular files move to a unique sibling backup; failure
 * restores the old bytes when possible. A failed rollback retains a complete
 * backup. This is the accessory publication contract, also used by editors,
 * Paint and Mail. The two renames are not an atomic namespace replacement.
 * No public SDK or wire interface. */
#ifndef CIUKI_DESKUI_PUBLISH_H
#define CIUKI_DESKUI_PUBLISH_H
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#if !defined(__linux__) && !defined(__APPLE__)
#include <unistd.h>
#else
int close(int);
#endif

static inline int du_publish_file(const char *stage, const char *path)
{
    struct stat st;
    char *backup = NULL;
    int error = 0, backed_up = 0;
    if (stat(path, &st)) {
        if (errno != ENOENT) error = -errno;
        else if (rename(stage, path)) error = -errno;
        goto done;
    }
    if (!S_ISREG(st.st_mode)) { error = -EISDIR; goto done; }
    size_t length = strlen(path) + sizeof(".bak.XXXXXX");
    backup = malloc(length);
    if (!backup) { error = -ENOMEM; goto done; }
    snprintf(backup, length, "%s.bak.XXXXXX", path);
    int fd = mkstemp(backup);
    if (fd < 0) { error = -errno; goto done; }
    if (close(fd)) error = -errno;
    /* Native FAT refuses replacement (EEXIST); release the reserved name
     * before moving either complete file into it. */
    if (remove(backup) && !error) error = -errno;
    if (error) { remove(backup); goto done; }
    if (rename(path, backup)) {
        error = -errno;
        /* A native late error can follow publication. Never delete a backup
         * merely because rename returned failure. */
        if (!stat(backup, &st)) backed_up = 1;
        goto rollback;
    }
    backed_up = 1;
    if (rename(stage, path)) { error = -errno; goto rollback; }
    if (!remove(backup)) goto done;
    error = -errno;
rollback:
    /* A removal error can follow deletion. Keep the complete destination in
     * place unless the old backup is still available to restore. */
    if (backed_up && !stat(backup, &st)) {
        /* If publication completed, move the new file back to its stage before
         * restoring. Do not replace either complete file during recovery. */
        if (!stat(path, &st)) {
            struct stat staged;
            if (stat(stage, &staged) && errno == ENOENT) (void)rename(path, stage);
        }
        if (stat(path, &st) && errno == ENOENT) {
            if (rename(backup, path) && stat(path, &st) && errno == ENOENT) {
                /* If restoring fails too, a complete new file is preferable
                 * to a missing destination. Keep the old backup for recovery. */
                (void)rename(stage, path);
            }
        }
    }
done:
    if (error) remove(stage);
    free(backup);
    return error;
}

#endif
