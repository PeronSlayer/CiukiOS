/* SPDX-License-Identifier: MIT
 * fx-r300 round 2: the thin libdrm personality of the CiukiOS Gallium
 * module. THIN ADAPTER, replaced by fx-gpuplat round 2's personality
 * (docs/design/gpu-platform-complete.md 7.4); see drm_thin.h.
 *
 * It implements exactly the xf86drm functions the Mesa 21.3.9 radeon winsys
 * (src/gallium/winsys/radeon/drm/radeon_drm_{winsys,bo,cs}.c) and libdrm
 * 2.4.110's radeon_surface.c call, with libdrm 2.4.110's semantics
 * (xf86drm.c: drmIoctl 624-632, drmGetVersion 1313-1345, drmCopyVersion
 * 1284-1295, drmFreeVersion 1243-1252, drmCommandNone/Read/Write/WriteRead
 * 3025-3125, drmPrimeHandleToFD/FDToHandle 3305-3336), on CiukiOS DRM
 * devices: the ioctl goes to the device's cm_display ioctl callback, the
 * copied CONTROL_REF path of sdk/mesa/device.c, never to a host ioctl.
 *
 * Descriptors. The winsys duplicates the descriptor it is given
 * (radeon_drm_winsys.c:848, os_dupfd_cloexec) and keys its winsys table by
 * the open file description (util/u_hash_table.c hash_fd/equal_fd: fstat
 * st_dev/st_ino/st_rdev). The host profile therefore backs each device with
 * a memfd (a real, unique file description that never reaches a host
 * device) and resolves any duplicate of it by st_dev/st_ino. The CiukiOS
 * profile keeps the classic personality's fake numbers 0x4300 + n
 * (sdk/mesa/dri_platform.c); dup/fstat/close on them are the CiukiOS libc's
 * part of the gpuplat personality (gap recorded in
 * build/codex/r300-gallium-notes.md).
 *
 * Refused: PRIME import/export (gpu-platform-complete.md 4.2: no
 * cross-process buffer sharing), with EOPNOTSUPP. */
#include "drm_thin.h"
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <xf86drm.h>
#include "util/simple_mtx.h"
#if defined(__linux__)
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#define DEVICES 16
/* libdrm retries EINTR/EAGAIN without limit; a CiukiOS device that keeps
 * answering EAGAIN (the radeon CS ioctl after a GPU reset,
 * radeon_cs_handle_lockup) gets this many retries, then the caller sees
 * EAGAIN: bounded failure instead of a spin. */
#define AGAIN_RETRIES 64
/* DRM_IOCTL_VERSION strings longer than this are refused. */
#define VERSION_STRING_MAX 4096u

struct device {
    int fd;
    void *opaque;
    int (*ioctl)(void *, unsigned, void *, size_t);
#if defined(__linux__)
    dev_t dev;
    ino_t ino;
#endif
};

static simple_mtx_t lock = _SIMPLE_MTX_INITIALIZER_NP;
static struct device devices[DEVICES];

/* The device a descriptor (or a duplicate of it) names; false if none. */
static bool lookup(int fd, struct device *out) {
    bool found = false;
#if defined(__linux__)
    struct stat st;
    if (fd < 0 || fstat(fd, &st))
        return false;
    simple_mtx_lock(&lock);
    for (unsigned i = 0; i < DEVICES && !found; i++)
        if (devices[i].ioctl && devices[i].dev == st.st_dev && devices[i].ino == st.st_ino) {
            *out = devices[i];
            found = true;
        }
#else
    unsigned i = (unsigned)fd - 0x4300u;
    simple_mtx_lock(&lock);
    if (i < DEVICES && devices[i].ioctl) {
        *out = devices[i];
        found = true;
    }
#endif
    simple_mtx_unlock(&lock);
    return found;
}

int cg_drm_open(const struct cm_display *d) {
    if (!d || !d->ioctl)
        return -EINVAL;
    simple_mtx_lock(&lock);
    unsigned i = 0;
    while (i < DEVICES && devices[i].ioctl)
        i++;
    if (i == DEVICES) {
        simple_mtx_unlock(&lock);
        return -ENOSPC;
    }
    struct device dev = {.opaque = d->opaque, .ioctl = d->ioctl};
#if defined(__linux__)
    dev.fd = memfd_create("ciuki-drm", MFD_CLOEXEC);
    struct stat st;
    if (dev.fd < 0 || fstat(dev.fd, &st)) {
        int e = errno ? errno : EIO;
        if (dev.fd >= 0)
            close(dev.fd);
        simple_mtx_unlock(&lock);
        return -e;
    }
    dev.dev = st.st_dev;
    dev.ino = st.st_ino;
#else
    dev.fd = 0x4300 + (int)i;
#endif
    devices[i] = dev;
    simple_mtx_unlock(&lock);
    return dev.fd;
}

void cg_drm_close(int fd) {
    simple_mtx_lock(&lock);
    for (unsigned i = 0; i < DEVICES; i++)
        if (devices[i].ioctl && devices[i].fd == fd) {
            memset(&devices[i], 0, sizeof(devices[i]));
#if defined(__linux__)
            close(fd);
#endif
            break;
        }
    simple_mtx_unlock(&lock);
}

/* _IOC_SIZE: bits 16..29 of the request in Linux's asm-generic/ioctl.h
 * encoding (_IOC_SIZESHIFT 16, _IOC_SIZEBITS 14) and in the CiukiOS DRM
 * encoding (sdk/mesa/compat/sys/ioccom.h _IOC). */
static size_t ioc_size(unsigned long request) { return (size_t)((request >> 16) & 0x3fffu); }

int drmIoctl(int fd, unsigned long request, void *arg) {
    struct device d;
    if (!lookup(fd, &d)) {
        errno = EBADF;
        return -1;
    }
    int r;
    unsigned tries = 0;
    do
        r = d.ioctl(d.opaque, (unsigned)request, arg, ioc_size(request));
    while ((r == -EINTR || r == -EAGAIN) && ++tries < AGAIN_RETRIES);
    if (r < 0) {
        errno = -r;
        return -1;
    }
    return 0;
}

static int forward(int fd, unsigned dir, unsigned long index, void *data, unsigned long size) {
    unsigned long request = DRM_IOC(dir, DRM_IOCTL_BASE, DRM_COMMAND_BASE + index, size);
    return drmIoctl(fd, request, data) ? -errno : 0;
}

int drmCommandNone(int fd, unsigned long index) {
    return drmIoctl(fd, DRM_IO(DRM_COMMAND_BASE + index), NULL) ? -errno : 0;
}
int drmCommandRead(int fd, unsigned long index, void *data, unsigned long size) {
    return forward(fd, DRM_IOC_READ, index, data, size);
}
int drmCommandWrite(int fd, unsigned long index, void *data, unsigned long size) {
    return forward(fd, DRM_IOC_WRITE, index, data, size);
}
int drmCommandWriteRead(int fd, unsigned long index, void *data, unsigned long size) {
    return forward(fd, DRM_IOC_READ | DRM_IOC_WRITE, index, data, size);
}

void drmFreeVersion(drmVersionPtr v) {
    if (!v)
        return;
    free(v->name);
    free(v->date);
    free(v->desc);
    free(v);
}

static void free_kernel_version(drm_version_t *v) {
    free(v->name);
    free(v->date);
    free(v->desc);
}

static char *copy_string(const char *s, size_t len) {
    char *c = malloc(len + 1);
    if (c) {
        if (len)
            memcpy(c, s, len);
        c[len] = '\0';
    }
    return c;
}

/* Two DRM_IOCTL_VERSION calls, the first for the string lengths, as libdrm.
 * The strings are bounded and NUL-terminated; a failed allocation is a NULL
 * result (libdrm would dereference it). */
drmVersionPtr drmGetVersion(int fd) {
    drm_version_t k;
    memset(&k, 0, sizeof(k));
    if (drmIoctl(fd, DRM_IOCTL_VERSION, &k))
        return NULL;
    if (k.name_len > VERSION_STRING_MAX || k.date_len > VERSION_STRING_MAX || k.desc_len > VERSION_STRING_MAX)
        return NULL;
    size_t lengths[3] = {k.name_len, k.date_len, k.desc_len};
    k.name = calloc(1, lengths[0] + 1);
    k.date = calloc(1, lengths[1] + 1);
    k.desc = calloc(1, lengths[2] + 1);
    drmVersionPtr v = NULL;
    if (k.name && k.date && k.desc && !drmIoctl(fd, DRM_IOCTL_VERSION, &k) && (v = calloc(1, sizeof(*v)))) {
        /* The kernel copies at most the lengths it was given (drm_ioctl.c
         * drm_copy_field) and reports the full ones; keep the bounded part. */
        size_t name = k.name_len < lengths[0] ? k.name_len : lengths[0];
        size_t date = k.date_len < lengths[1] ? k.date_len : lengths[1];
        size_t desc = k.desc_len < lengths[2] ? k.desc_len : lengths[2];
        v->version_major = k.version_major;
        v->version_minor = k.version_minor;
        v->version_patchlevel = k.version_patchlevel;
        v->name_len = (int)name;
        v->date_len = (int)date;
        v->desc_len = (int)desc;
        v->name = copy_string(k.name, name);
        v->date = copy_string(k.date, date);
        v->desc = copy_string(k.desc, desc);
        if (!v->name || !v->date || !v->desc) {
            drmFreeVersion(v);
            v = NULL;
        }
    }
    free_kernel_version(&k);
    return v;
}

int drmPrimeHandleToFD(int fd, uint32_t handle, uint32_t flags, int *prime_fd) {
    (void)fd;
    (void)handle;
    (void)flags;
    (void)prime_fd;
    errno = EOPNOTSUPP;
    return -EOPNOTSUPP;
}

int drmPrimeFDToHandle(int fd, int prime_fd, uint32_t *handle) {
    (void)fd;
    (void)prime_fd;
    (void)handle;
    errno = EOPNOTSUPP;
    return -EOPNOTSUPP;
}
