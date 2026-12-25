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
/* fx-explorerperf round 6: from the kept tree only (no I/O): FILES_ZIP_HAS_FILES | FILES_ZIP_HAS_PASSWORD (a file of the
 * archive is protected), or -EWOULDBLOCK when the archive has not been read (File > Add a Password / Remove Password). */
#define FILES_ZIP_HAS_FILES 1
#define FILES_ZIP_HAS_PASSWORD 2
int files_zip_protected(const char *location);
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
    /* fx-explorerperf round 6, optional (files_zip_update only): Explorer's replace question, asked on the calling thread
     * for each name that clashes (name: the item's own name; folder: 1 for "Confirm Folder Replace", whose Yes merges;
     * existing/incoming: the size and time of the member there and of the item arriving). Answers enum fm_replace:
     * FM_YES, FM_YES_ALL (no further question in this call), FM_NO (that item stays where it was), FM_CANCEL
     * (-ECANCELED, the archive as it was). NULL: a clash is -EEXIST with edit->conflict, as in round 5. */
    int (*replace)(void *ctx, const char *name, int folder, const struct fm_meta *existing, const struct fm_meta *incoming);
    /* fx-explorerperf round 6, optional (files_zip_extract_progress, files_zip_stage): Windows XP's "Password Needed"
     * (KB 306531), asked on the calling thread for a protected member (its path inside the archive) when no password is
     * kept for the archive or the kept one does not open it (it is then forgotten first). 0: the caller kept one with
     * files_zip_password (tried at once); -ECANCELED: Cancel. Extract All then goes on without the protected files (as XP's
     * extraction does, IBM technote 622757); a copy or a move out stops (-ECANCELED). NULL: -EACCES, as before. */
    int (*password)(void *ctx, const char *member);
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
/* fx-explorerperf round 6:
 * - relocate: members (paths inside the archive) moved with everything below them into `folder`, a move between folders
 *   of the same archive (a drag inside it: one rewrite, the compressed bytes as they are); FILES_ZIP_COPY copies them
 *   there instead (the originals stay). A clash asks progress->replace; a folder into itself is -EINVAL;
 * - FILES_ZIP_ENCRYPT (File > Add a Password): every file of the archive is protected with `password`, the traditional
 *   PKWARE encryption (APPNOTE 6.1) Windows XP's Compressed Folders use; an archive that already has a protected member
 *   is -EEXIST, one without files -ENOENT. Files added later are not protected, as on XP;
 * - FILES_ZIP_DECRYPT (File > Remove Password): every protected member loses its protection; `password` (NULL: the
 *   one kept for the archive, files_zip_password) must open each of them (else -EACCES, the archive as it was).
 * Names written into the archive (added, renamed, moved) are in the system's OEM code page when every character exists
 * there, else UTF-8 with general purpose bit 11 (APPNOTE 4.4.4); reading takes both (zip_names.inc).
 * An edit that only adds (files, folders, a new folder) and fits one write of the volume (256 clusters, CiukiOS's one
 * FAT transaction) is appended: the new members, a new central directory and end records are written after the old
 * end of the archive in that one write, the old bytes never change, and until that write is on the disk the archive is
 * the old one (round 6 decision; docs/design/files-explorer-performance.md). appended reports it; reads, read_bytes,
 * writes and write_bytes what the call read and wrote of the archives (the twin's T23 model). */
#define FILES_ZIP_COPY 8u
#define FILES_ZIP_ENCRYPT 16u
#define FILES_ZIP_DECRYPT 32u
#define FILES_ZIP_NO_APPEND 64u   /* tests: always the whole rewrite */
struct files_zip_edit {
    const char *folder;
    char *const *remove; unsigned remove_count;
    const char *rename_from, *rename_to;
    const char *mkdir;
    char *const *add; unsigned add_count;
    char *const *relocate; unsigned relocate_count;   /* round 6 */
    const char *password;                              /* round 6: ENCRYPT, DECRYPT */
    unsigned flags;
    char conflict[FM_NAME];
    int move_error, written, appended;
    unsigned removed, added, skipped, reads, writes;   /* skipped: items answered No */
    uint64_t read_bytes, write_bytes;
};
int files_zip_update(const struct fm_vfs *, const char *archive, struct files_zip_edit *, const struct files_zip_progress *);
/* fx-explorerperf round 6: the password of a protected archive, kept for the process (Windows XP asks for it once,
 * "Password Needed"): a password keeps it ("" forgets it); NULL answers 1 when one is kept, else 0. */
int files_zip_password(const char *archive, const char *password);
/* fx-explorerperf round 6: the OEM code page of names written without bit 11 (437 or 850); by default the one CiukiOS's
 * GetOEMCP answers (850 when the system's UI language is Italian). */
void files_zip_codepage(unsigned page);
#endif
