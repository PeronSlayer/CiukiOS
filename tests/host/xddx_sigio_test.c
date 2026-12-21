/* DRI signal allocation failure and replacement, on the production server.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xddx_drm_legacy.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

struct xddx *xddx_current;
static drmHashEntry entry;
static int fail_entry;
void xf86VDrvMsgVerb(int screen, MessageType type, int verb, const char *format, va_list args)
{ (void)screen; (void)type; (void)verb; (void)format; (void)args; }
int xf86LoadKernelModule(const char *name) { (void)name; return 0; }
drmHashEntry *drmGetEntry(int fd) { (void)fd; return fail_entry ? NULL : &entry; }
void *drmGetHashTable(void) { return NULL; }
void *drmGetContextTag(int fd, drm_context_t ctx) { (void)fd; (void)ctx; return NULL; }
int drmHashFirst(void *t, unsigned long *key, void **value) { (void)t; (void)key; (void)value; return 0; }
int drmHashNext(void *t, unsigned long *key, void **value) { (void)t; (void)key; (void)value; return 0; }
int drmIoctl(int fd, unsigned long cmd, void *arg) { (void)fd; (void)cmd; (void)arg; assert(0); return -1; }
long xddx_drm_read(int fd, void *buffer, size_t bytes) { (void)fd; (void)buffer; (void)bytes; return -1; }
int xddx_drm_fd_valid(int fd) { return fd >= 32 && fd < 64; }
static void first(int fd, void *arg) { (void)fd; (void)arg; }
static void second(int fd, void *arg) { (void)fd; (void)arg; }
static void dri_handler(int fd, void *a, void *b) { (void)fd; (void)a; (void)b; }
int main(void)
{
    struct xddx *p = calloc(1, sizeof(*p));
    assert(p); xddx_current = p;
    fail_entry = 1;
    assert(drmInstallSIGIOHandler(32, dri_handler) == 0);
    assert(drmRemoveSIGIOHandler(32) == 0);
    fail_entry = 0;
    assert(xf86InstallSIGIOHandler(33, first, (void *)1) == 1);
    assert(xf86InstallSIGIOHandler(32, first, (void *)2) == 1);
    assert(xf86RemoveSIGIOHandler(33) == 1); /* hole before the existing fd */
    assert(xf86InstallSIGIOHandler(32, second, (void *)3) == 1);
    unsigned found = 0;
    for (unsigned i = 0; i < sizeof(p->sigio) / sizeof(*p->sigio); i++)
        if (p->sigio[i].f && p->sigio[i].fd == 32) {
            found++;
            assert(p->sigio[i].f == second && p->sigio[i].closure == (void *)3);
        }
    assert(found == 1);
    assert(xf86RemoveSIGIOHandler(32) == 1 && xf86RemoveSIGIOHandler(32) == 0);
    xddx_current = NULL; free(p);
    puts("PASS R7 DRI SIGIO: NULL entry install/remove and overwrite across an earlier hole");
    return 0;
}
