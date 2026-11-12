/* fx-sfix-r7: CiukiOS rename semantics for host harnesses. CiukiOS rename
 * never replaces an existing file (FAT has no atomic replace; the account
 * store's POSIX adapter apps/accounts/storage_posix.c and the native
 * namespace refuse an existing target with EEXIST), while the host's
 * rename(2) silently replaces it. Code that relied on the host behaviour
 * passed its tests and then failed on CiukiOS (review of fx-bc-st2: a second
 * System Recovery locked logon, a recovery set could be written once).
 * Linked with -Wl,--wrap=rename, every rename in the binary, production and
 * test code alike, refuses an existing target as CiukiOS does.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>

int __real_rename(const char *from, const char *to);
unsigned rename_noreplace_refusals;

int __wrap_rename(const char *from, const char *to)
{
    struct stat st;
    if (from && to && !lstat(to, &st)) {
        rename_noreplace_refusals++;
        errno = EEXIST;
        return -1;
    }
    return __real_rename(from, to);
}
