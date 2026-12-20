/* xf86-video-intel 2.21.15 configured as `configure --enable-uxa
 * --disable-sna --enable-dri --enable-kms-only --disable-udev` would generate
 * config.h for the native xddx server (xorg-server 1.7.7 profile): the UXA
 * acceleration architecture (configure.ac 229-241, DEFAULT_ACCEL_METHOD UXA
 * 324-327), DRI2 (459-471: dri2.h found), KMS only (486-489), NDEBUG
 * (497-498), the compiler's __sync atomics (135-141). XvMC is off as
 * configure decides when its client libraries (xvmc, x11-xcb, xcb-dri2,
 * 473-476) are absent; glamor is off by default (243-257); no libudev
 * (153-165). HAVE_DRI1 stays off: the legacy i810 DRI1 server is a separate
 * composition (docs/design/intel-ddx-port.md). SPDX-License-Identifier: MIT */
#ifndef CIUKI_INTEL_UXA_CONFIG_H
#define CIUKI_INTEL_UXA_CONFIG_H
/* xorg-server 1.7.7 render/picture.h and include/regionstr.h include
 * pixman.h (the server's pixman 0.46.4, xddx/pixman_build.py) ahead of the
 * server records that are pixman's (BoxRec, PictTransform). */
#include <pixman.h>
#include "xorg-server.h"
#define PACKAGE "xf86-video-intel"
#define PACKAGE_BUGREPORT "https://bugs.freedesktop.org/enter_bug.cgi?product=xorg"
#define PACKAGE_NAME "xf86-video-intel"
#define PACKAGE_STRING "xf86-video-intel 2.21.15"
#define PACKAGE_TARNAME "xf86-video-intel"
#define PACKAGE_URL ""
#define PACKAGE_VERSION "2.21.15"
#define VERSION "2.21.15"
#define PACKAGE_VERSION_MAJOR 2
#define PACKAGE_VERSION_MINOR 21
#define PACKAGE_VERSION_PATCHLEVEL 15
#define STDC_HEADERS 1
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_STRING_H 1
#define HAVE_STDLIB_H 1
#define HAVE_ATOMIC_PRIMITIVES 1
#define USE_UXA 1
#define DEFAULT_ACCEL_METHOD UXA
#define HAVE_DRI2 1
#define HAVE_DRI2_H 1
/* xorg-server.h of a server built with DRI2 (1.7.7 include/xorg-server.h.in
 * 112-113, "Build DRI2 extension"): the one server provides it (xddx/dri2.c),
 * so I830ScreenInit runs I830DRI2ScreenInit (intel_driver.c 930-933) and
 * I830CloseScreen its DRI2 teardown (1046-1059), as on Xorg. */
#define DRI2 1
#define KMS_ONLY 1
#define DRI_DRIVER_PATH "/WINDOWS/SYSTEM"
#ifndef NDEBUG
#define NDEBUG 1
#endif
#include "xddx_dix.h"
/* The server's dix.h, dixaccess.h, pixmap.h, X.h and render.h vocabulary,
 * which xorg-server 1.7.7 windowstr.h, gcstruct.h and picturestr.h bring
 * into every unit that includes them. */
#include "dix.h"
#include <sys/select.h>
#include <stdlib.h>
#include <string.h>
#define GetTimeInMillis xddx_time
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
/* The native server has no file namespace (xserver.c xddx_no_file_*, as
 * the SiS port): sysfs backlight opens, stat and writes and the DRI driver
 * path access(2) fail with ENOENT as on a system without them, and upstream
 * takes its no-file path (the i830_dri.so probe answers "i915", the classic
 * Mesa 7.11.2 i915 driver that carries the i830 context). DRM descriptors
 * come only from the server's libdrm (drmOpen): close() of one is drmClose,
 * as libdrm 2.4.110 drmClose ends in close(); read() is the DRM file's event
 * read (xddx_drm_read, ENOENT/EINVAL for any other descriptor); poll() is
 * the DRM files' event readiness (drm.c xddx_poll); clock_gettime() is the
 * server's monotonic clock. Function-like stat/access keep `struct stat`. */
#include <errno.h>
#include <sys/stat.h>
#include <poll.h>
int *xddx_errno_location(void);
long xddx_drm_read(int, void *, size_t);
#undef errno
#define errno (*xddx_errno_location())
#define open xddx_no_file_open
#define close drmClose
#define read xddx_drm_read
#define write xddx_no_file_write
#define stat(path, buffer) xddx_no_file_stat(path, buffer)
#define access(path, mode) xddx_no_file_access(path, mode)
#define poll xddx_poll
#define clock_gettime xddx_libdrm_clock_gettime
int xddx_libdrm_clock_gettime(int, struct timespec *);
/* The server's libc: os/utils.c Xstrdup on the X heap (free is xddx_free),
 * ISO C rand and qsort (xserver.c xddx_rand, xddx_qsort), the DRM file's ioctl (libdrm drmIoctl:
 * ioctl with EINTR/EAGAIN restart, uxa/intel_display.c 2044 GEM_FLINK),
 * sleep over the server's usleep (I830PMEvent; SUSPEND_SLEEP and
 * RESUME_SLEEP are 0). stdio is never opened (DUMP_BATCHBUFFERS NULL,
 * intel_batchbuffer.c 245): fopen fails with ENOENT. */
#define strdup xddx_strdup
#define rand xddx_rand
#define qsort xddx_qsort
#define ioctl drmIoctl
#define sleep(seconds) xddx_usleep((unsigned)(seconds) * 1000000u)
#define fopen(path, mode) ((void)(path), (void)(mode), *xddx_errno_location() = 2, (FILE *)0)
#define fwrite(buffer, size, count, file) ((void)(buffer), (void)(size), (void)(count), (void)(file), (size_t)0)
#define fclose(file) ((void)(file), -1)
#include <assert.h>
/* xorg-server 1.8 added the resource-type name (XRes); the pinned 1.7.7
 * CreateNewResourceType(DeleteType) has none and no XRes extension, so the
 * name, a diagnostic string, is evaluated and dropped (uxa/intel_dri.c
 * 675/679; PATCHES.md). */
#include "resource.h"
#define CreateNewResourceType(deleteFunc, name) \
    ((void)(name), (CreateNewResourceType)(deleteFunc))
/* uxa/intel_display.c intel_output_attach_edid parses the libdrm EDID
 * property blob it keeps and frees itself (drmModeFreePropertyBlob on a
 * re-probe and in intel_output_destroy); the shared xf86OutputSetEDID owns
 * the rawData of the record it receives. The parser gets an owned copy of
 * the whole blob (xddx/edid.c xddx_interpret_edid_blob, PATCHES.md U3). */
#include "xddx_edid.h"
#define xf86InterpretEDID xddx_interpret_edid_blob
#endif
