/* SPDX-License-Identifier: MIT
 * File > Send: the LAUNCH request for CiukiOS Mail (see send.h). */
#include "send.h"
#include "../desktop/protocol.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define SEND_LAUNCH_SERIAL 0x53454e44u   /* "SEND": the request's token in the desktop's answer */

/* An absolute path without control characters, quotes or "." and ".." components: what the desktop accepts.
 * fx-f9update round 2 (review r1 finding 1): no backslash or colon either, so no component is split or respelled
 * as a Windows path later (the same rule as client.c desk_mail_attach_argument). */
static int send_path_ok(const char *p)
{
    size_t n = p ? strlen(p) : 0;
    if (!n || n > ACC_SEND_PATH_MAX || p[0] != '/') return 0;
    for (size_t i = 0; i < n; i++) if ((unsigned char)p[i] < 32 || p[i] == 127 || p[i] == '"' || p[i] == '\\' || p[i] == ':') return 0;
    for (const char *c = p + 1;;) {                                        /* components: none empty, none "." or ".." */
        const char *e = strchr(c, '/'); size_t len = e ? (size_t)(e - c) : strlen(c);
        if (!len || (len == 1 && c[0] == '.') || (len == 2 && c[0] == '.' && c[1] == '.')) return 0;
        if (!e) break;
        c = e + 1;
    }
    return 1;
}
const char *acc_send_argument(const char *arg)
{
    if (!arg || strncmp(arg, "--attach=", 9)) return NULL;
    return send_path_ok(arg + 9) ? arg + 9 : NULL;
}
int acc_send_mail(struct du_window *w, const char *file)
{
    if (!w) return -EINVAL;
    if (!send_path_ok(file)) return strlen(file ? file : "") > ACC_SEND_PATH_MAX ? -ENAMETOOLONG : -EINVAL;
    const char program[] = "mail"; const size_t n = sizeof(program) - 1;
    char arg[DESK_ARG_MAX + 1];
    size_t a = (size_t)snprintf(arg, sizeof(arg), "--attach=%s", file);
    struct ciuki_message m;
    desk_message(&m, DESK_LAUNCH, (unsigned)(12 + n + 4 + a));
    desk_put32(m.data + 4, SEND_LAUNCH_SERIAL); desk_put32(m.data + 8, (uint32_t)n); memcpy(m.data + 12, program, n);
    desk_put32(m.data + 12 + n, (uint32_t)a); memcpy(m.data + 16 + n, arg, a);
    return du_window_queue(w, &m) ? -errno : 0;
}
void acc_send_prune(const char *folder)
{
    DIR *d = folder ? opendir(folder) : NULL;
    if (!d) return;
    time_t now = time(NULL); struct dirent *e;
    while ((e = readdir(d))) {
        char path[ACC_SEND_PATH_MAX + 64]; struct stat st;
        if (e->d_name[0] == '.' || snprintf(path, sizeof(path), "%s/%s", folder, e->d_name) >= (int)sizeof(path)) continue;
        if (!stat(path, &st) && S_ISREG(st.st_mode) && now - st.st_mtime > 7 * 24 * 3600) (void)unlink(path);
    }
    closedir(d);
}
