/* SPDX-License-Identifier: MIT. Private Files ZIP consumer, no kernel ABI. */
#ifndef CIUKI_FILES_ZIP_H
#define CIUKI_FILES_ZIP_H
#include "model.h"
/* A location is zip:<absolute archive>|<relative directory, ending in />.
 * The separator cannot occur in a Windows filename. */
int files_zip_location(char out[FM_PATH], const char *archive);
int files_zip_parts(const char *location, char archive[FM_PATH], const char **prefix);
int files_zip_list(const char *, fm_shell_emit, void *);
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
};
int files_zip_extract_progress(const struct fm_vfs *, const char *, const char *, const struct files_zip_progress *);
#endif
