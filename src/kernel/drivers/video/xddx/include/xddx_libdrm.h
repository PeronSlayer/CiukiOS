/* Shared native C runtime boundary for complete upstream BO libraries.
 * Private server interface; never an SDK or syscall ABI. MIT. */
#ifndef XDDX_LIBDRM_H
#define XDDX_LIBDRM_H
#include "xddx.h"
#include "xddx_drm.h"
#include "xddx_io.h"
#include "libdrm/pthread.h"
#if __STDC_HOSTED__
#include <time.h>
#else
#include "libdrm/time.h"
#endif
int *xddx_errno_location(void);
const char *xddx_libdrm_getenv(const char *);
int xddx_libdrm_clock_gettime(int, struct timespec *);
unsigned xddx_libdrm_getuid(void);
double xddx_strtod(const char *, char **);
/* Fixed decimal output, nearest/even, on the pinned Newlib dtoa engine.
 * Returns length or negative errno, always terminates a nonempty buffer. */
int xddx_format_fixed(char *, size_t, double, unsigned);
int xddx_libdrm_printf(const char *, ...);
int xddx_libdrm_ioctl(int, unsigned long, ...);
void xddx_libdrm_abort(void) __attribute__((noreturn));
/* A library object is constructed only with a real guarded fatal service.
 * The server's existing outer reservation serializes all native callbacks,
 * including callbacks which sleep in GEM. Each internal mutex still checks
 * its instance, nonrecursive ownership and balanced lifetime. */
void *xddx_libdrm_malloc(size_t);
void *xddx_libdrm_calloc(size_t, size_t);
void *xddx_libdrm_realloc(void *, size_t);
int xddx_libdrm_pci_init(void);
void xddx_libdrm_pci_fini(void);
int xddx_libdrm_pci_probe(struct pci_device *);
#endif
