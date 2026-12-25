/* fx-ota ssh: ciuki-status and ciuki-logs.
 *
 * ciuki-status prints key=value lines for scripts/ciuki_deploy.py:
 *   build=<kernel build id> (uname release)
 *   identity=<sha256 of /System/SFC.LST>  (the installed identity, update lane 2)
 *   base=<image sha256|unknown|busy|unreadable> (/System/Update/BASE.TXT once an update ran; read by the
 *                                          kernel; busy: an update operation is running, try again)
 *   version=... from /System/BUILD.TXT
 *   uptime_ms=, uptime=, network=, ipv4=, account=, admin=
 * ciuki-logs prints BOOT.LOG of the LOGS folder (boot), BOOT1/BOOT2.LOG, SSH.LOG
 * (ssh) or any name in that folder (call 99 resolves it by folder ID 64,
 * fx-folderids: C:\CiukiOS\System\Logs on a native layout, C:\System\Logs
 * otherwise; the names are leaves); `list` names the files. fx-t23logs
 * D2: boot, boot1 and boot2 print the boot log and then its segments
 * (BOOT.Lnn, BOOT1.Lnn, BOOT2.Lnn: the ring continued after BOOT.LOG's first
 * lap) in the order of their "[bootlog] segment seq=<n>" first lines.
 *
 * /System/Logs is SECRET: the shell runs under the administrator's own
 * credential, which cannot open it, exactly as at the console. The logs are
 * read through the kernel's administrator-checked, read-only Event Viewer
 * service (system call 99 CIUKI_RECOVERY_LOG, MACHINE scope, LIST and READ;
 * src/kernel/fs/sysvc.c, user-security-kernel.md "SYSTEM services and logs").
 * Every ciuki-status source is readable by an administrator at the console
 * (SFC.LST is SEALED, BUILD.TXT is PROGRAM); fx-updatedist round 7: the files
 * of /System/Update are SYSTEM-only, and the kernel reads BASE.TXT for the
 * session (op UPDATE_CACHE READ, ciuki_update_read).
 * SPDX-License-Identifier: MIT */
#include "shell.h"
#include "../port/text_utf8.h"
#include "l10n.h"
#include <ciuki/abi.h>
#include <ciuki/devices.h>
#include <ciuki/net.h>
#include <ciuki/recovery.h>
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
    /* fx-updatedist round 8 (review r7 finding 2): the kernel's READ answers EBUSY after waiting two seconds for a
     * running update operation: base=busy (try again), not base=unknown, which means that no update wrote
     * BASE.TXT yet (ENOENT); any other error is base=unreadable. */
    char base[80] = "unknown"; size_t base_n = 0;
    if (!ciuki_update_read("BASE.TXT", base, sizeof(base) - 1, &base_n, NULL, NULL)) {
        base[base_n] = 0; base[strcspn(base, "\r\n")] = 0;
    } else {
        int e = errno;
        snprintf(base, sizeof(base), "%s", e == EBUSY ? "busy" : e == ENOENT ? "unknown" : "unreadable");
    }
    shell_printf(s, "base=%s\n", base[0] ? base : "unknown");
    print_file_lines(s, "/System/BUILD.TXT", "", 8);
    struct ciuki_devices_info *d = calloc(1, sizeof(*d));
    if (d) {
        d->version = CIUKI_DEVICES_VERSION; d->size = sizeof(*d);
        if (ciuki_devices(d) == 0) {
            unsigned long long ms = d->uptime_ms, sec = ms / 1000;
            shell_printf(s, "uptime_ms=%llu\nuptime=%lluh %02llum %02llus\nboot_options=%.*s\n", ms, sec / 3600,  /* l10n-ignore */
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

static int print_log(struct shell *s, const char *name)
{
    static char buffer[4096 + 3];
    static char text[sizeof(buffer) + 1];
    uint32_t offset = 0, total = 0;
    size_t carry=0;
    for (;;) {
        size_t got = 0;
        if (ciuki_system_log_read(CIUKI_SYSTEM_LOG_MACHINE, name, offset, buffer+carry, sizeof(buffer)-carry, &got, &total) < 0) {
            shell_printf(s, _("ciuki-logs: %s: %s\n"), name, ciuki_strerror(errno));
            return 1;
        }
        offset+=(uint32_t)got;
        size_t bytes=carry+got,i=0;
        /* Printable UTF-8, tabs and line ends survive; raw/encoded controls
         * and malformed bytes do not. Keep a split scalar for the next read. */
        while(i<bytes) {
            int span=ssh_text_span((const unsigned char *)buffer+i,bytes-i);
            if(span<0 && got && offset<total)break;
            if(span>0) { memcpy(text+i,buffer+i,(size_t)span);i+=(size_t)span;continue; }
            unsigned char c = (unsigned char)buffer[i];
            if (c == '\r') c = ' ';
            else if (c != '\n' && c != '\t') c = '.';
            text[i++] = (char)c;
        }
        text[i] = 0;
        shell_write(s, text);
        carry=bytes-i;
        if(carry)memmove(buffer,buffer+i,carry);
        if (!got || offset >= total) break;
    }
    shell_write(s, "\n");
    return 0;
}

/* "BOOT.L07" for base "BOOT" (case-insensitive, as FAT names). */
static bool segment_name(const char *leaf, const char *base)
{
    size_t n = strlen(base);
    for (size_t i = 0; i < n; i++) if (!leaf[i] || (leaf[i] | 32) != (base[i] | 32)) return false;
    return leaf[n] == '.' && (leaf[n + 1] | 32) == 'l' && leaf[n + 2] >= '0' && leaf[n + 2] <= '9' &&
           leaf[n + 3] >= '0' && leaf[n + 3] <= '9' && !leaf[n + 4];
}
_Static_assert(SHELL_LOG_NAME_MAX == CIUKI_SYSTEM_LOG_NAME_MAX, "shell.h log name size");
unsigned shell_boot_segments(const char *log, char names[][SHELL_LOG_NAME_MAX], unsigned capacity)
{
    char base[CIUKI_SYSTEM_LOG_NAME_MAX];
    size_t b = strcspn(log, ".");
    if (b >= sizeof(base)) return 0;
    memcpy(base, log, b); base[b] = 0;
    static const char header[] = "[bootlog] segment seq=";
    unsigned seqs[SHELL_BOOT_SEGMENTS_MAX], count = 0;
    if (capacity > SHELL_BOOT_SEGMENTS_MAX) capacity = SHELL_BOOT_SEGMENTS_MAX;
    for (unsigned i = 0;; i++) {
        char leaf[CIUKI_SYSTEM_LOG_NAME_MAX];
        uint32_t total = 0;
        if (ciuki_system_log_list(CIUKI_SYSTEM_LOG_MACHINE, i, leaf, &total) < 0) break;
        if (!segment_name(leaf, base) || count == capacity) continue;
        char head[48];
        size_t have = 0, got = 1;
        while (got && have < sizeof(head) - 1 &&
               !ciuki_system_log_read(CIUKI_SYSTEM_LOG_MACHINE, leaf, (uint32_t)have, head + have, sizeof(head) - 1 - have, &got, &total))
            have += got;
        head[have] = 0;
        if (strncmp(head, header, sizeof(header) - 1)) continue;   /* not one of ours: left to `list` */
        unsigned long seq = strtoul(head + sizeof(header) - 1, NULL, 10);
        unsigned at = count++;
        while (at && seqs[at - 1] > seq) { seqs[at] = seqs[at - 1]; memcpy(names[at], names[at - 1], CIUKI_SYSTEM_LOG_NAME_MAX); at--; }
        seqs[at] = (unsigned)seq; snprintf(names[at], CIUKI_SYSTEM_LOG_NAME_MAX, "%s", leaf);
    }
    return count;
}

int shell_logs(struct shell *s, const char *name)
{
    if (!strcmp(name, "list")) {
        for (unsigned i = 0;; i++) {
            char leaf[CIUKI_SYSTEM_LOG_NAME_MAX];
            uint32_t total = 0;
            if (ciuki_system_log_list(CIUKI_SYSTEM_LOG_MACHINE, i, leaf, &total) < 0) {
                if (errno == ENOENT) return 0;
                shell_printf(s, _("ciuki-logs: list: %s\n"), ciuki_strerror(errno));
                return 1;
            }
            shell_printf(s, "%10lu  %s\n", (unsigned long)total, leaf);
        }
    }
    const char *leaf = name;
    bool boot = true;
    if (!strcmp(name, "boot")) leaf = "BOOT.LOG";
    else if (!strcmp(name, "boot1")) leaf = "BOOT1.LOG";
    else if (!strcmp(name, "boot2")) leaf = "BOOT2.LOG";
    else if (!strcmp(name, "ssh")) { leaf = "SSH.LOG"; boot = false; }
    else if (!*name || strchr(name, '\\') || strchr(name, ':') || strstr(name, "..") || strlen(name) >= CIUKI_SYSTEM_LOG_NAME_MAX) {
        shell_printf(s, _("ciuki-logs: a log name as `ciuki-logs list` prints it\n"));
        return 2;
    } else boot = false;
    int e = print_log(s, leaf);
    if (e || !boot) return e;
    static char segments[SHELL_BOOT_SEGMENTS_MAX][CIUKI_SYSTEM_LOG_NAME_MAX];
    unsigned count = shell_boot_segments(leaf, segments, SHELL_BOOT_SEGMENTS_MAX);
    for (unsigned i = 0; i < count && !e; i++) e = print_log(s, segments[i]);
    return e;
}
