/* SPDX-License-Identifier: MIT
 * fx-t23logs D2: `ciuki-logs boot` prints BOOT.LOG and then its segments in
 * the order of their "[bootlog] segment seq=<n>" first lines, whatever the
 * names (the oldest is dropped and its name reused); boot1 the previous
 * boot's; a file that is not a segment is left to `ciuki-logs list`. */
#include "../../../apps/sshd/shell/shell.h"
#include <ciuki/recovery.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const struct { const char *name, *text; } files[] = {
    {"BOOT.LOG", "prefix and first lap\n"},
    {"BOOT.L01", "[bootlog] segment seq=4 ms=2400000\nfourth\n"},
    {"BOOT.L02", "[bootlog] segment seq=5 ms=3600000\nfifth\n"},
    {"BOOT.L03", "[bootlog] segment seq=3 ms=1200000\nthird\n"},
    {"BOOT1.LOG", "previous boot\n"},
    {"BOOT1.L01", "[bootlog] segment seq=1 ms=900000\nprevious segment\n"},
    {"BOOT.L09", "not a segment header\n"},
    {"SSH.LOG", "ssh\n"},
};
#define FILES (sizeof(files) / sizeof(files[0]))
int ciuki_system_log_read(unsigned scope, const char *name, uint32_t offset, void *out, size_t cap, size_t *got, uint32_t *total)
{
    assert(scope == CIUKI_SYSTEM_LOG_MACHINE);
    for (unsigned i = 0; i < FILES; i++) if (!strcmp(files[i].name, name)) {
        *total = (uint32_t)strlen(files[i].text); assert(offset <= *total);
        *got = *total - offset; if (*got > cap) *got = cap; if (*got > 7) *got = 7;   /* short reads */
        memcpy(out, files[i].text + offset, *got); return 0;
    }
    errno = ENOENT; return -1;
}
int ciuki_system_log_list(unsigned scope, unsigned index, char name[CIUKI_SYSTEM_LOG_NAME_MAX], uint32_t *total)
{
    assert(scope == CIUKI_SYSTEM_LOG_MACHINE);
    if (index >= FILES) { errno = ENOENT; return -1; }
    snprintf(name, CIUKI_SYSTEM_LOG_NAME_MAX, "%s", files[index].name); *total = (uint32_t)strlen(files[index].text); return 0;
}
static char output[4096];
static size_t used;
void shell_write(const struct shell *s, const char *text)
{ (void)s; size_t n = strlen(text); assert(used + n < sizeof(output)); memcpy(output + used, text, n + 1); used += n; }
void shell_printf(const struct shell *s, const char *format, ...) { (void)s; (void)format; abort(); }
int main(void)
{
    struct shell shell = {0};
    char names[SHELL_BOOT_SEGMENTS_MAX][SHELL_LOG_NAME_MAX];
    assert(shell_boot_segments("BOOT.LOG", names, SHELL_BOOT_SEGMENTS_MAX) == 3);
    assert(!strcmp(names[0], "BOOT.L03") && !strcmp(names[1], "BOOT.L01") && !strcmp(names[2], "BOOT.L02"));
    used = 0; output[0] = 0;
    assert(!shell_logs(&shell, "boot"));
    const char *want = "prefix and first lap\n\n"
                       "[bootlog] segment seq=3 ms=1200000\nthird\n\n"
                       "[bootlog] segment seq=4 ms=2400000\nfourth\n\n"
                       "[bootlog] segment seq=5 ms=3600000\nfifth\n\n";
    if (strcmp(output, want)) { fprintf(stderr, "got:\n%s", output); return 1; }
    used = 0; output[0] = 0;
    assert(!shell_logs(&shell, "boot1"));
    assert(!strcmp(output, "previous boot\n\n[bootlog] segment seq=1 ms=900000\nprevious segment\n\n"));
    used = 0; output[0] = 0;
    assert(!shell_logs(&shell, "ssh") && !strcmp(output, "ssh\n\n"));   /* no segments for other logs */
    puts("PASS fx-t23logs D2 ciuki-logs: boot prints BOOT.LOG then its segments by sequence (reused names), boot1 its own, other logs alone");
    fflush(stdout); return 0;
}
