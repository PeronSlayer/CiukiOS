/* SPDX-License-Identifier: MIT
 * fx-f9update round 4: the reserved DOS device names, one rule for every
 * program that creates a file under a name it did not choose (Files' name
 * check, fm_valid_name, and Mail's attachment names).
 *
 * Microsoft Learn, "Naming Files, Paths, and Namespaces" (the link is in
 * apps/mail/attachment_open.h):
 * "Do not use the following reserved names for the name of a file: CON, PRN,
 * AUX, NUL, COM1, COM2, ... COM9, LPT1, LPT2, ... LPT9. Also avoid these names
 * followed immediately by an extension; for example, NUL.txt and NUL.tar.gz
 * are both equivalent to NUL."
 * The CiukiDOS and Win16 sessions register CON, PRN, AUX and NUL as devices
 * (src/kernel/vm/dos_file.c), so a file with such a base name cannot be opened
 * from a DOS program. The base name is the text before the first dot with its
 * trailing spaces removed ("nul .txt" is NUL), compared without case. */
#ifndef CIUKI_RESERVED_NAME_H
#define CIUKI_RESERVED_NAME_H
#include <string.h>
#include <strings.h>
/* 1 when name's base is CON, PRN, AUX, NUL, COM1-COM9 or LPT1-LPT9. */
static inline int ciuki_reserved_device_name(const char *name)
{
    size_t base = strcspn(name, ".");
    while (base && name[base - 1] == ' ') base--;
    return (base == 3 && (!strncasecmp(name, "CON", 3) || !strncasecmp(name, "PRN", 3) ||
                          !strncasecmp(name, "AUX", 3) || !strncasecmp(name, "NUL", 3))) ||
           (base == 4 && (!strncasecmp(name, "COM", 3) || !strncasecmp(name, "LPT", 3)) && name[3] >= '1' && name[3] <= '9');
}
#endif
