/* SPDX-License-Identifier: MIT
 * Native accessory/editor drive spelling. C: maps to / and other absolute
 * drive paths to /mnt/<letter>. Normalize .. inside that drive's root.
 * Returns 1 converted, 0 unchanged, -errno. Private toolkit helper. */
#ifndef CIUKI_DESKUI_NATIVE_PATH_H
#define CIUKI_DESKUI_NATIVE_PATH_H
#include <errno.h>
#include <stddef.h>
#include <string.h>

static inline int du_native_path(const char *in, char *out, size_t cap)
{
    if (!in || !out || !cap) return -EINVAL;
    size_t used = 0;
    if (in[0] && in[1] == ':' && ((in[0] | 32) >= 'a' && (in[0] | 32) <= 'z') && (!in[2] || in[2] == '/' || in[2] == '\\')) {
        char drive = (char)(in[0] | 32);
        if (drive != 'c') { if (cap < 8) return -ENAMETOOLONG; memcpy(out, "/mnt/", 5); out[5] = drive; used = 6; }
        in += 2;
        if (used + 2 > cap) return -ENAMETOOLONG;
        out[used++] = '/';
        size_t root = used;
        while (*in) {
            while (*in == '/' || *in == '\\') in++;
            const char *part = in;
            while (*in && *in != '/' && *in != '\\') in++;
            size_t n = (size_t)(in - part);
            if (!n || (n == 1 && part[0] == '.')) continue;
            if (n == 2 && part[0] == '.' && part[1] == '.') {
                /* Normalize inside the selected drive, before the native resolver sees /mnt. */
                while (used > root && out[used - 1] != '/') used--;
                if (used > root) used--;
                continue;
            }
            if (used > root) {
                if (used + 1 >= cap) return -ENAMETOOLONG;
                out[used++] = '/';
            }
            if (n >= cap - used) return -ENAMETOOLONG;
            memcpy(out + used, part, n); used += n;
        }
        out[used] = 0;
        return 1;
    }
    size_t n = strlen(in);
    if (n >= cap) return -ENAMETOOLONG;
    memcpy(out, in, n + 1);
    return 0;
}

#endif
