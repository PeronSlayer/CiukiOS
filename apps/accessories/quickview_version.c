/* SPDX-License-Identifier: MIT
 * Quick View (FM-32): the PE32 RT_VERSION reader of Files (apps/files/peversion.inc),
 * built on its own because it needs only the C library and POSIX file calls. */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
int fm_native_version(const char *path, char *out, size_t cap);
/* peversion.inc is marked in the files text domain: use that domain's strings here. */
#include "../files/l10n.h"
#include "../files/peversion.inc"
