/* fx-ota ssh: ciuki-status and ciuki-logs.
 *
 * ciuki-status prints key=value lines for scripts/ciuki_deploy.py:
 *   build=<kernel build id> (uname release)
 *   identity=<sha256 of /System/SFC.LST>  (the installed identity, update lane 2)
 *   base=<image sha256|unknown>            (/System/Update/BASE.TXT once an update ran)
 *   version=... from /System/BUILD.TXT
 *   uptime_ms=, uptime=, network=, ipv4=, account=, admin=
 * ciuki-logs prints C:\SYSTEM\LOGS\BOOT.LOG (boot), BOOT1/BOOT2.LOG, SSH.LOG
 * (ssh) or any name under /System/Logs; `list` names the files.
 * SPDX-License-Identifier: MIT */
#include "shell.h"
#include <ciuki/abi.h>
#include <ciuki/devices.h>
#include <ciuki/net.h>
#include <ciuki/sha256.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <unistd.h>

static int file_sha256(const char *path, char hex[65])
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    struct sha256_ctx ctx;
    sha256_init(&ctx);
    static uint8_t buffer[4096];
    ssize_t n;
    while ((n = read(fd, buffer, sizeof(buffer))) > 0) sha256_update(&ctx, buffer, (size_t)n);
    close(fd);
    if (n < 0) return -1;
    uint8_t digest[32];
    sha256_final(&ctx, digest);
    sha256_hex(digest, hex);
    return 0;
}

static void print_file_lines(struct shell *s, const char *path, const char *prefix, unsigned max_lines)
{
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[256];
    unsigned count = 0;
    while (count < max_lines && fgets(line, sizeof(line), f)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        if (!n) continue;
        shell_printf(s, "%s%s\n", prefix, line);
        count++;
    }
    fclose(f);
}

int shell_status(struct shell *s)
{
    static struct utsname u;
    if (uname(&u) == 0) shell_printf(s, "build=%s\n", u.release);
    char hex[65];
    if (file_sha256("/System/SFC.LST", hex) == 0) shell_printf(s, "identity=%s\n", hex);
    else shell_write(s, "identity=unknown\n");
    FILE *f = fopen("/System/Update/BASE.TXT", "r");
    char base[80] = "unknown";
    if (f) {
        if (fgets(base, sizeof(base), f)) { size_t n = strlen(base); while (n && (base[n - 1] == '\n' || base[n - 1] == '\r')) base[--n] = 0; }
        fclose(f);
    }
    shell_printf(s, "base=%s\n", base[0] ? base : "unknown");
    print_file_lines(s, "/System/BUILD.TXT", "", 8);
    struct ciuki_devices_info *d = calloc(1, sizeof(*d));
    if (d) {
        d->version = CIUKI_DEVICES_VERSION; d->size = sizeof(*d);
        if (ciuki_devices(d) == 0) {
            unsigned long long ms = d->uptime_ms, sec = ms / 1000;
            shell_printf(s, "uptime_ms=%llu\nuptime=%lluh %02llum %02llus\nboot_options=%.*s\n", ms, sec / 3600,
                         (sec / 60) % 60, sec % 60, (int)sizeof(d->boot_options), d->boot_options);
        }
        free(d);
    }
    struct ciuki_net_state n;
    memset(&n, 0, sizeof(n));
    if (ciuki_net_status(&n) == 0)
        shell_printf(s, "network=%s link=%u ipv4=%u.%u.%u.%u\n", n.present ? n.driver : "none", n.link,
                     n.ipv4[0], n.ipv4[1], n.ipv4[2], n.ipv4[3]);
    shell_printf(s, "account=%s\nadmin=%u\n", s->user, s->admin ? 1u : 0u);
    return 0;
}

static int print_log(struct shell *s, const char *path)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) { shell_printf(s, "ciuki-logs: %s: %s\n", path, strerror(errno)); return 1; }
    static char buffer[4096];
    ssize_t n;
    while ((n = read(fd, buffer, sizeof(buffer))) > 0) {
        /* Logs may hold binary bytes: keep printable ASCII, tabs and line ends. */
        for (ssize_t i = 0; i < n; i++) {
            unsigned char c = (unsigned char)buffer[i];
            if (c == '\r') buffer[i] = ' ';
            else if (c != '\n' && c != '\t' && (c < 0x20 || c > 0x7e)) buffer[i] = '.';
        }
        /* shell_write needs a NUL terminated text */
        static char text[4097];
        memcpy(text, buffer, (size_t)n); text[n] = 0;
        shell_write(s, text);
    }
    close(fd);
    shell_write(s, "\n");
    return 0;
}

int shell_logs(struct shell *s, const char *name)
{
    if (!strcmp(name, "list")) {
        DIR *d = opendir("/System/Logs");
        if (!d) { shell_printf(s, "ciuki-logs: /System/Logs: %s\n", strerror(errno)); return 1; }
        struct dirent *e;
        while ((e = readdir(d))) if (e->d_name[0] != '.') shell_printf(s, "%s\n", e->d_name);
        closedir(d);
        return 0;
    }
    char path[160];
    if (!strcmp(name, "boot")) snprintf(path, sizeof(path), "/System/Logs/BOOT.LOG");
    else if (!strcmp(name, "boot1")) snprintf(path, sizeof(path), "/System/Logs/BOOT1.LOG");
    else if (!strcmp(name, "boot2")) snprintf(path, sizeof(path), "/System/Logs/BOOT2.LOG");
    else if (!strcmp(name, "ssh")) snprintf(path, sizeof(path), "/System/Logs/SSH.LOG");
    else if (strchr(name, '/') || strstr(name, "..")) { shell_printf(s, "ciuki-logs: a name under /System/Logs\n"); return 2; }
    else snprintf(path, sizeof(path), "/System/Logs/%s", name);
    return print_log(s, path);
}
