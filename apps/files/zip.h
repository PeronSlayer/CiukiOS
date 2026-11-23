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
#endif
