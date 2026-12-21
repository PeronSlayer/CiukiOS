/* fx-intelops round 3: the server services the Intel UXA composition adds
 * (xddx/xserver.c, drm.c, dix_resources.c), outside a running server and
 * as pure functions. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "resource.h"
#include <poll.h>
#include <stdio.h>
#include <string.h>

int xddx_poll(struct pollfd *, nfds_t, int);
int dixLookupResourceByType(pointer *, XID, RESTYPE, ClientPtr, Mask);
long xddx_no_file_write(int, const void *, size_t);
int xddx_no_file_stat(const char *, void *);
int xddx_no_file_access(const char *, int);
int *xddx_errno_location(void);

static unsigned failures, checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); failures++; } } while (0)
static int by_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
struct pair { int key, order; };
static int by_key(const void *a, const void *b) { return ((const struct pair *)a)->key - ((const struct pair *)b)->key; }

int main(void)
{
    CHECK(!xddx_current);
    CHECK(!xf86LoaderCheckSymbol("DRIQueryVersion"));
    CHECK(!xf86LoaderCheckSymbol("DRICreatePCIBusID"));
    CHECK(!xf86LoaderCheckSymbol("drmAvailable"));
    /* xf86Option.c 1.7.7 GetBoolValue (exported as xf86getBoolValue). */
    Bool v = 7;
    CHECK(xf86getBoolValue(&v, "") && v == TRUE);
    v = 7; CHECK(xf86getBoolValue(&v, "Off") && v == FALSE);
    v = 7; CHECK(xf86getBoolValue(&v, "y_e s") && v == TRUE);   /* xf86NameCmp ignores case, space, underscore */
    v = 7; CHECK(xf86getBoolValue(&v, "0") && v == FALSE);
    v = 7; CHECK(!xf86getBoolValue(&v, "maybe") && v == 7);      /* not a boolean: unchanged */
    CHECK(!xf86getBoolValue(NULL, "1") && !xf86getBoolValue(&v, NULL));

    /* ISO C qsort: ascending, stable for equal keys (insertion sort). */
    int a[] = {5, -3, 9, 0, 9, 2, -7, 4};
    xddx_qsort(a, 8, sizeof(int), by_int);
    int want[] = {-7, -3, 0, 2, 4, 5, 9, 9};
    CHECK(!memcmp(a, want, sizeof(a)));
    struct pair p[] = {{2, 0}, {1, 1}, {2, 2}, {1, 3}};
    xddx_qsort(p, 4, sizeof(p[0]), by_key);
    CHECK(p[0].order == 1 && p[1].order == 3 && p[2].order == 0 && p[3].order == 2);
    xddx_qsort(NULL, 4, sizeof(int), by_int); xddx_qsort(a, 0, sizeof(int), by_int);   /* refused, no access */

    /* ISO C 7.22.2.2 rand: the standard's sequence from seed 1, in 0..32767. */
    CHECK(xddx_rand() == 16838 && xddx_rand() == 5758 && xddx_rand() == 10113);
    for (int i = 0; i < 1000; i++) { int r = xddx_rand(); CHECK(r >= 0 && r <= 32767); if (r < 0 || r > 32767) break; }

    /* poll over libdrm descriptors: an unknown descriptor is POLLNVAL, a
     * negative one is skipped, a wait is EINVAL. */
    struct pollfd f[3] = {{.fd = 40, .events = POLLIN}, {.fd = -1, .events = POLLIN}, {.fd = 7, .events = POLLIN}};
    CHECK(xddx_poll(f, 3, 0) == 2 && f[0].revents == POLLNVAL && f[1].revents == 0 && f[2].revents == POLLNVAL);
    *xddx_errno_location() = 0;
    CHECK(xddx_poll(f, 1, 5) == -1 && *xddx_errno_location() == 22);
    CHECK(xddx_poll(NULL, 1, 0) == -1 && xddx_poll(f, 0, 0) == -1);

    /* No running server: SaveScreens has nothing to act on. */
    CHECK(SaveScreens(SCREEN_SAVER_FORCER, ScreenSaverReset) == BadImplementation);
    CHECK(xf86LoadKernelModule("i915") == 0);

    /* No resource database: no resource, BadValue, result cleared. */
    pointer r = (pointer)&v;
    CHECK(dixLookupResourceByType(&r, 0x00200001, 1, NULL, 0) == BadValue && r == NULL);

    /* The file namespace does not exist. */
    *xddx_errno_location() = 0; CHECK(xddx_no_file_write(3, "x", 1) == -1 && *xddx_errno_location() == 9);
    char st[128];
    *xddx_errno_location() = 0; CHECK(xddx_no_file_stat("/sys/class/backlight", st) == -1 && *xddx_errno_location() == 2);
    *xddx_errno_location() = 0; CHECK(xddx_no_file_access("/WINDOWS/SYSTEM/i830_dri.so", 4) == -1 && *xddx_errno_location() == 2);

    printf("xddx intelops server services: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
