/* SPDX-License-Identifier: MIT. Private Files ZIP consumer, no kernel ABI. */
#ifndef CIUKI_FILES_ZIP_H
#define CIUKI_FILES_ZIP_H
#include "model.h"
/* A location is zip:<absolute archive>|<relative directory, ending in />.
 * The separator cannot occur in a Windows filename. */
int files_zip_location(char out[FM_PATH], const char *archive);
int files_zip_parts(const char *location, char archive[FM_PATH], const char **prefix);
int files_zip_list(const char *, fm_shell_emit, void *);
/* fx-explorerperf: the archive's central directory is read once (two sequential reads:
 * the tail and the directory) into a member tree kept for the process, keyed by the
 * archive's path, size, modification time and file number; every folder inside it is a
 * lookup. FILES_ZIP_MEMORY answers from the kept tree only (no stat, no read; for the
 * UI thread): -EWOULDBLOCK when the archive has not been read. stats (may be NULL)
 * receives what the call cost: rows emitted, members of the archive, whether the tree
 * was kept, and the reads, bytes and microseconds of a parse. */
#define FILES_ZIP_MEMORY 1u
struct files_zip_stats { unsigned rows, members, reads, cached; uint64_t read_bytes, build_us; };
int files_zip_list_ex(const char *, fm_shell_emit, void *, unsigned flags, struct files_zip_stats *);
int files_zip_known(const char *location);   /* 1: the kept tree answers this folder without I/O */
void files_zip_cache_clear(void);
/* fx-explorerperf: open one member (zip:<archive>|<member path>) as Windows XP's Compressed
 * Folders do: it is extracted into "<temp>/Temporary Directory N for <archive name>/<member
 * path>" and out names that file, for the caller to open with its associated program. */
int files_zip_open_member(const struct fm_vfs *, const char *member, const char *temp, char out[FM_PATH]);
/* fx-explorerperf round 2: copy, Copy To and drag out of a compressed folder. names are items of the folder
 * location (zip:<archive>|<folder>/); each is extracted with everything below it to
 * "<temp>/Temporary Directory N for <archive name>/<folder>/<name>" (writable, the members' dates; an earlier
 * copy there is replaced). paths (count strings, each FM_PATH bytes) and types ('F' or 'D' each) are the
 * caller's to free. 0 or -errno; on failure nothing is returned.
 * Round 3: progress (may be NULL; struct files_zip_progress below) reports the files and bytes of the whole
 * selection as the copy dialog shows them; a cancel (-ECANCELED) or any failure removes only what this call
 * created (the selection's partial copy: its files and the folders it made), nothing else. */
struct files_zip_progress;
int files_zip_stage(const struct fm_vfs *, const char *location, char *const *names, unsigned count, const char *temp,
                    const struct files_zip_progress *progress, char ***paths, char **types);
/* Destination must not exist. On failure remove only objects created here.
 * Success leaves an ordinary directory from which an installer can be run. */
int files_zip_extract(const struct fm_vfs *, const char *, const char *);
/* The same with progress and cancellation (fx-extractprogress). update runs on
 * the extracting thread after each chunk: files finished, files in all, bytes
 * written, bytes in all (uncompressed) and the member being written. cancelled
 * is polled before each chunk and member; a cancel returns -ECANCELED, keeps
 * the completed files and removes only the unfinished one, as an Explorer
 * copy does. Any other failure still removes everything created here. */
struct files_zip_progress {
    void *ctx;
    void (*update)(void *ctx, unsigned files, unsigned total_files, uint64_t bytes, uint64_t total_bytes, const char *name);
    int (*cancelled)(void *ctx);
    /* fx-explorerperf round 3, optional (files_zip_stage only): a member begins, with its uncompressed size (the copy
     * dialog's "File: n of m bytes"). */
    void (*member)(void *ctx, const char *name, uint64_t size);
};
int files_zip_extract_progress(const struct fm_vfs *, const char *, const char *, const struct files_zip_progress *);
/* fx-explorerperf round 5: compressed folders are writable, as Windows XP's (KB 306531: "Moving files and folders to
 * or from compressed folders works the same as with normal uncompressed folders"). One edit of an archive:
 * - remove: members (paths inside the archive, '/' separated, no trailing '/') removed with everything below them;
 *   a folder that held only them stays, as its own record;
 * - rename_from/rename_to: a member or folder (path) and its new name (one component);
 * - mkdir: a new empty folder named so in `folder` ("" the root, else "a/b/");
 * - add: files and folders (fm_vfs paths) copied into `folder` with everything below them (deflated). A name that
 *   exists is -EEXIST with edit->conflict (FILES_ZIP_REPLACE: an existing FILE is replaced; a folder merges with an
 *   existing folder; a file over a folder is -EISDIR, a folder over a file -ENOTDIR);
 * - FILES_ZIP_MOVE: the added sources are removed once the archive holding them is on the disk (move_error: the
 *   first source that could not be removed); FILES_ZIP_CREATE: the archive does not exist and is created (-EEXIST
 *   when it does).
 * The new archive is written beside the old one ("~ZWnnnnn.TMP"), synced, and replaces it in one rename; on any
 * failure or a cancel (progress->cancelled, polled between 64 KiB chunks) the temporary file goes and the archive is
 * as it was. Only an archive the reader accepts (files_zip_list) is rewritten. 0 or -errno; written, removed and
 * added report what was done (written 0: the edit changed nothing). Structures: PKWARE APPNOTE.TXT (zip_write.inc). */
#define FILES_ZIP_REPLACE 1u
#define FILES_ZIP_MOVE 2u
#define FILES_ZIP_CREATE 4u
struct files_zip_edit {
    const char *folder;
    char *const *remove; unsigned remove_count;
    const char *rename_from, *rename_to;
    const char *mkdir;
    char *const *add; unsigned add_count;
    unsigned flags;
    char conflict[FM_NAME];
    int move_error, written;
    unsigned removed, added;
};
int files_zip_update(const struct fm_vfs *, const char *archive, struct files_zip_edit *, const struct files_zip_progress *);
#endif
