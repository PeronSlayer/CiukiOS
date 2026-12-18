/* SPDX-License-Identifier: MIT
 * fx-updatedist round 8 (review r7 finding 2): ciuki-status's base= line over
 * a model of op UPDATE_CACHE READ (ciuki_update_read): the image hash when
 * BASE.TXT reads, base=unknown only when it is absent (ENOENT, no update ran
 * yet), base=busy when the kernel answers EBUSY after waiting for a running
 * update operation, base=unreadable for any other error. */
#include "../../../apps/sshd/shell/shell.h"
#include <ciuki/devices.h>
#include <ciuki/net.h>
#include <ciuki/recovery.h>
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int read_error;
static const char *base_text;
static unsigned reads;
int ciuki_update_read(const char *name, void *buffer, size_t capacity, size_t *got, uint32_t *total, uint32_t *written_utc)
{
    reads++; assert(!strcmp(name, "BASE.TXT") && capacity && got);
    *got = 0; if (total) *total = 0; if (written_utc) *written_utc = 0;
    if (read_error) { errno = read_error; return -1; }
    size_t n = strlen(base_text); if (n > capacity) n = capacity;
    memcpy(buffer, base_text, n); *got = n; if (total) *total = (uint32_t)strlen(base_text);
    return 0;
}
int ciuki_devices(struct ciuki_devices_info *info) { (void)info; errno = ENOSYS; return -1; }
int ciuki_net_status(struct ciuki_net_state *state) { (void)state; errno = ENOSYS; return -1; }
int ciuki_system_log_read(unsigned scope, const char *name, uint32_t offset, void *out, size_t cap, size_t *got, uint32_t *total)
{ (void)scope; (void)name; (void)offset; (void)out; (void)cap; (void)got; (void)total; errno = ENOSYS; return -1; }
int ciuki_system_log_list(unsigned scope, unsigned index, char name[CIUKI_SYSTEM_LOG_NAME_MAX], uint32_t *total)
{ (void)scope; (void)index; (void)name; (void)total; errno = ENOENT; return -1; }
static char output[4096];
static size_t used;
void shell_write(const struct shell *s, const char *text)
{ (void)s; size_t n = strlen(text); assert(used + n < sizeof(output)); memcpy(output + used, text, n + 1); used += n; }
void shell_printf(const struct shell *s, const char *format, ...)
{
    (void)s; va_list ap; va_start(ap, format);
    int n = vsnprintf(output + used, sizeof(output) - used, format, ap); va_end(ap);
    assert(n >= 0 && used + (size_t)n < sizeof(output)); used += (size_t)n;
}
static void status_with(int error, const char *text, const char *expected)
{
    read_error = error; base_text = text; used = 0; output[0] = 0;
    struct shell shell = { .user = "admin", .admin = true };
    unsigned before = reads;
    assert(!shell_status(&shell) && reads == before + 1);
    if (!strstr(output, expected)) { fprintf(stderr, "error=%d: want %s in:\n%s", error, expected, output); abort(); }
    assert(strstr(output, "account=admin\nadmin=1\n"));
}
int main(void)
{
    status_with(0, "9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08\r\n",
                "\nbase=9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08\n");
    status_with(ENOENT, "", "\nbase=unknown\n");
    status_with(EBUSY, "", "\nbase=busy\n");
    status_with(EIO, "", "\nbase=unreadable\n");
    status_with(EACCES, "", "\nbase=unreadable\n");
    status_with(0, "\n", "\nbase=unknown\n");    /* an empty BASE.TXT names no image */
    puts("PASS fx-updatedist round 8 ciuki-status: base= image hash, unknown (absent), busy (EBUSY), unreadable (other errors)");
    return 0;
}
