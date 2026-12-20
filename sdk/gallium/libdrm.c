/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 2: the libdrm personality of the CiukiOS Gallium module
 * (cg_drm.h; docs/design/gpu-platform-complete.md 7.4).
 *
 * The libdrm core entry points the Mesa 21.3.9 Gallium winsys (radeon,
 * nouveau, svga, i915) and the libdrm 2.4.110 family libraries
 * (libdrm_radeon, libdrm_nouveau, libdrm_intel) call, implemented as
 * libdrm 2.4.110's xf86drm.c implements them (line numbers of
 * libdrm-2.4.110/xf86drm.c cited per function), over the display's ioctl
 * path instead of ioctl(2). The upstream callers are compiled unchanged;
 * nothing here is family-specific.
 *
 * Differences from xf86drm.c, each because the CiukiOS transport is not
 * ioctl(2) on a device node: drmIoctl's EINTR/EAGAIN restart is bounded;
 * drmGetVersion checks its allocations (upstream drmMalloc results are
 * unchecked); drmOpen opens nothing (devices are opened only through the
 * GL front end, cg_drm_open); drmMsg has no X server debug hook. */
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__linux__)
/* cg_drm_ioctl's other descriptors: ioctl(2) of the host profile's C
 * library. The CiukiOS profiles have none (fx-i915 round 6: their
 * <sys/ioctl.h> is fx-gpuplat's compat/ciuki header, request encodings
 * only); there no descriptor but a DRM one takes requests. */
#include <sys/ioctl.h>
#define CG_HAVE_IOCTL 1
#endif
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <xf86drm.h>
#include "cg_drm.h"

#define CG_DRM_MAPPINGS 256u
#define CG_DRM_RESTARTS 65536u

/* Round 5 (finding F-G1 of fx-svga): the device keeps its own copy of the
 * display it was opened for; the frontend's cm_display (cm_create's
 * argument) need not outlive the screen. A mapping keeps the two fields its
 * UNMAP needs, so it outlives its device's close as well. */
struct cg_device {
    bool used;
    struct cm_display display;
    dev_t dev;
    ino_t ino;
    dev_t rdev;
    int fd; /* the descriptor cg_drm_open returned */
};
struct cg_mapping {
    void *address;
    size_t bytes;
    void *opaque;
    int (*ioctl)(void *, unsigned, void *, size_t);
};

static struct cg_device devices[CG_DRM_DEVICES];
static struct cg_mapping mappings[CG_DRM_MAPPINGS];

/* Every duplicate of a device descriptor refers to the same open file, so
 * the file identity names the display (util/u_hash_table.c equal_fd uses
 * the same three fields). */
static struct cg_device *device_of(int fd) {
    struct stat st;
    if (fd < 0 || fstat(fd, &st))
        return NULL;
    for (unsigned i = 0; i < CG_DRM_DEVICES; i++)
        if (devices[i].used && devices[i].dev == st.st_dev && devices[i].ino == st.st_ino &&
            devices[i].rdev == st.st_rdev)
            return &devices[i];
    return NULL;
}

const struct cm_display *cg_drm_display(int fd) {
    struct cg_device *d = device_of(fd);
    return d ? &d->display : NULL;
}

int cg_drm_open(const struct cm_display *display) {
    if (!display || !display->ioctl)
        return -EINVAL;
    unsigned slot = CG_DRM_DEVICES;
    for (unsigned i = 0; i < CG_DRM_DEVICES; i++)
        if (!devices[i].used) {
            slot = i;
            break;
        }
    if (slot == CG_DRM_DEVICES)
        return -ENOSPC;
#if defined(__linux__)
    /* Host profile: an anonymous file gives each display its own identity. */
    int fd = memfd_create("ciuki-drm", MFD_CLOEXEC);
#elif defined(CIUKI_GALLIUM_PE)
    /* PE profile (round 4): a DRM open description of the module's own
     * descriptor layer (platform/pe_files.c); its duplicates, fstat and
     * close are the module's, as the winsys call them. */
    extern int ciuki_pe_drm_descriptor(void);
    int fd = ciuki_pe_drm_descriptor();
#else
    /* CiukiOS native: the render device itself, as the native GL clients
     * open it (one display owner per boot, so one device file). */
    int fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
#endif
    if (fd < 0)
        return -errno;
    struct stat st;
    if (fstat(fd, &st)) {
        int e = -errno;
        close(fd);
        return e;
    }
    for (unsigned i = 0; i < CG_DRM_DEVICES; i++)
        if (devices[i].used && devices[i].dev == st.st_dev && devices[i].ino == st.st_ino &&
            devices[i].rdev == st.st_rdev) {
            close(fd); /* the same device file already names another display */
            return -EBUSY;
        }
    devices[slot] = (struct cg_device){true, *display, st.st_dev, st.st_ino, st.st_rdev, fd};
    return fd;
}

void cg_drm_close(int fd) {
    for (unsigned i = 0; i < CG_DRM_DEVICES; i++)
        if (devices[i].used && devices[i].fd == fd) {
            devices[i] = (struct cg_device){0};
            close(fd);
            return;
        }
}

/* xf86drm.c:623-632. ioctl(2) on a DRM descriptor becomes the display's
 * ioctl path (its -errno result becomes -1 with errno, as ioctl(2)); the
 * restart on EINTR/EAGAIN is kept, bounded. */
int drmIoctl(int fd, unsigned long request, void *arg) {
    const struct cg_device *d = device_of(fd);
    if (!d) {
        errno = EBADF;
        return -1;
    }
    uint32_t bytes = CG_DRM_IOC_SIZE(request);
    if (bytes && !arg) {
        errno = EFAULT;
        return -1;
    }
    for (unsigned n = 0;; n++) {
        int e = d->display.ioctl(d->display.opaque, (unsigned)request, arg, bytes);
        if (!e)
            return 0;
        errno = e < 0 ? -e : EIO;
        if ((errno != EINTR && errno != EAGAIN) || n + 1 >= CG_DRM_RESTARTS)
            return -1;
    }
}

/* ioctl(2) called directly on a DRM descriptor by upstream units that do
 * not go through drmIoctl (fx-i915: Mesa 21.3.9
 * src/gallium/winsys/i915/drm/i915_drm_winsys.c:27 DRM_IOCTL_I915_GETPARAM,
 * libdrm 2.4.110 intel/intel_bufmgr_gem.c:2509 DRM_IOCTL_I915_GEM_SET_TILING,
 * which open-codes drmIoctl's restart because the kernel overwrites its
 * input on the error path). Bound in place of ioctl into those units by
 * drm_platform_ioctl.h: one attempt on the display's ioctl path with
 * ioctl(2)'s return convention; any other descriptor is the C library's. */
int cg_drm_ioctl(int fd, unsigned long request, ...) {
    va_list ap;
    va_start(ap, request);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    const struct cg_device *d = device_of(fd);
    if (!d) {
#ifdef CG_HAVE_IOCTL
        return ioctl(fd, request, arg);
#else
        errno = ENOTTY;
        return -1;
#endif
    }
    uint32_t bytes = CG_DRM_IOC_SIZE(request);
    if (bytes && !arg) {
        errno = EFAULT;
        return -1;
    }
    int e = d->display.ioctl(d->display.opaque, (unsigned)request, arg, bytes);   /* round 6: the device's own copy (fx-gpuplat round 5) */
    if (!e)
        return 0;
    errno = e < 0 ? -e : EIO;
    return -1;
}

/* xf86drm.c:3025-3123. */
int drmCommandNone(int fd, unsigned long index) {
    unsigned long request = DRM_IO(DRM_COMMAND_BASE + index);
    if (drmIoctl(fd, request, NULL))
        return -errno;
    return 0;
}
int drmCommandRead(int fd, unsigned long index, void *data, unsigned long size) {
    unsigned long request = DRM_IOC(DRM_IOC_READ, DRM_IOCTL_BASE, DRM_COMMAND_BASE + index, size);
    if (drmIoctl(fd, request, data))
        return -errno;
    return 0;
}
int drmCommandWrite(int fd, unsigned long index, void *data, unsigned long size) {
    unsigned long request = DRM_IOC(DRM_IOC_WRITE, DRM_IOCTL_BASE, DRM_COMMAND_BASE + index, size);
    if (drmIoctl(fd, request, data))
        return -errno;
    return 0;
}
int drmCommandWriteRead(int fd, unsigned long index, void *data, unsigned long size) {
    unsigned long request =
        DRM_IOC(DRM_IOC_READ | DRM_IOC_WRITE, DRM_IOCTL_BASE, DRM_COMMAND_BASE + index, size);
    if (drmIoctl(fd, request, data))
        return -errno;
    return 0;
}

/* xf86drm.c:1243-1251. */
void drmFreeVersion(drmVersionPtr v) {
    if (!v)
        return;
    free(v->name);
    free(v->date);
    free(v->desc);
    free(v);
}

/* xf86drm.c:1263-1271 drmFreeKernelVersion. */
static void free_kernel_version(drm_version_t *v) {
    if (!v)
        return;
    free(v->name);
    free(v->date);
    free(v->desc);
    free(v);
}

/* xf86drm.c:1313-1345: DRM_IOCTL_VERSION twice (the string lengths, then
 * the strings into buffers one byte longer), the strings terminated, the
 * result copied as drmCopyVersion (1284-1295) does. */
drmVersionPtr drmGetVersion(int fd) {
    drmVersionPtr r = NULL;
    drm_version_t *v = calloc(1, sizeof(*v));
    if (!v)
        return NULL;
    if (drmIoctl(fd, DRM_IOCTL_VERSION, v))
        goto out;
    if ((v->name_len && !(v->name = calloc(1, v->name_len + 1))) ||
        (v->date_len && !(v->date = calloc(1, v->date_len + 1))) ||
        (v->desc_len && !(v->desc = calloc(1, v->desc_len + 1))))
        goto out;
    if (drmIoctl(fd, DRM_IOCTL_VERSION, v)) {
        drmMsg("DRM_IOCTL_VERSION: %s\n", strerror(errno));
        goto out;
    }
    if (v->name_len)
        v->name[v->name_len] = '\0';
    if (v->date_len)
        v->date[v->date_len] = '\0';
    if (v->desc_len)
        v->desc[v->desc_len] = '\0';
    if (!(r = calloc(1, sizeof(*r))))
        goto out;
    r->version_major = v->version_major;
    r->version_minor = v->version_minor;
    r->version_patchlevel = v->version_patchlevel;
    r->name_len = (int)v->name_len;
    r->date_len = (int)v->date_len;
    r->desc_len = (int)v->desc_len;
    /* strdup of a NULL string (a zero length) is what upstream does; it
     * is undefined, so an empty string stands for it. */
    r->name = strdup(v->name ? v->name : "");
    r->date = strdup(v->date ? v->date : "");
    r->desc = strdup(v->desc ? v->desc : "");
    if (!r->name || !r->date || !r->desc) {
        drmFreeVersion(r);
        r = NULL;
    }
out:
    free_kernel_version(v);
    return r;
}

/* xf86drm.c:1382-1396. */
int drmGetCap(int fd, uint64_t capability, uint64_t *value) {
    struct drm_get_cap cap;
    memset(&cap, 0, sizeof(cap));
    cap.capability = capability;
    int ret = drmIoctl(fd, DRM_IOCTL_GET_CAP, &cap);
    if (ret)
        return ret;
    *value = cap.value;
    return 0;
}

/* xf86drm.c:1398-1407. */
int drmSetClientCap(int fd, uint64_t capability, uint64_t value) {
    struct drm_set_client_cap cap;
    memset(&cap, 0, sizeof(cap));
    cap.capability = capability;
    cap.value = value;
    return drmIoctl(fd, DRM_IOCTL_SET_CLIENT_CAP, &cap);
}

/* xf86drm.c:3305-3336. The kernel refuses PRIME (no cross-process buffer
 * sharing, doc 4.2): the request still goes to it, so the refusal is the
 * kernel's own answer. */
int drmPrimeHandleToFD(int fd, uint32_t handle, uint32_t flags, int *prime_fd) {
    struct drm_prime_handle args;
    memset(&args, 0, sizeof(args));
    args.fd = -1;
    args.handle = handle;
    args.flags = flags;
    int ret = drmIoctl(fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &args);
    if (ret)
        return ret;
    *prime_fd = args.fd;
    return 0;
}
int drmPrimeFDToHandle(int fd, int prime_fd, uint32_t *handle) {
    struct drm_prime_handle args;
    memset(&args, 0, sizeof(args));
    args.fd = prime_fd;
    int ret = drmIoctl(fd, DRM_IOCTL_PRIME_FD_TO_HANDLE, &args);
    if (ret)
        return ret;
    *handle = args.handle;
    return 0;
}

/* xf86drm.c:3338-3345. */
int drmCloseBufferHandle(int fd, uint32_t handle) {
    struct drm_gem_close args;
    memset(&args, 0, sizeof(args));
    args.handle = handle;
    return drmIoctl(fd, DRM_IOCTL_GEM_CLOSE, &args);
}

/* xf86drm.c:1180 drmOpen finds a device node by driver name or bus id
 * (only libdrm_nouveau's nouveau_device_open calls it; Mesa opens its
 * devices with nouveau_drm_new on a descriptor it was given). CiukiOS opens
 * a device only through the GL front end (cg_drm_open), never by scanning
 * device nodes: nothing is found, as drmOpen answers without a node. */
int drmOpen(const char *name, const char *busid) {
    (void)name;
    (void)busid;
    errno = ENODEV;
    return -1;
}

/* xf86drm.c:1687-1700: forget the descriptor, close it. */
int drmClose(int fd) {
    for (unsigned i = 0; i < CG_DRM_DEVICES; i++)
        if (devices[i].used && devices[i].fd == fd) {
            cg_drm_close(fd);
            return 0;
        }
    return close(fd);
}

/* xf86drm.c:580-601 without the X server's drm_server_info hook. */
void drmMsg(const char *format, ...) {
    const char *env = getenv("LIBGL_DEBUG");
    if (env && strstr(env, "verbose")) {
        va_list ap;
        va_start(ap, format);
        vfprintf(stderr, format, ap);
        va_end(ap);
    }
}

/* drm_mmap/os_mmap of a DRM descriptor: a MAP request of its display.
 * Other descriptors and anonymous memory are the C library's mmap. */
void *cg_drm_mmap(void *address, size_t bytes, int prot, int flags, int fd, uint64_t offset) {
    const struct cg_device *d = fd >= 0 ? device_of(fd) : NULL;
    if (!d)
        return mmap(address, bytes, prot, flags, fd, (off_t)offset);
    if (address || !bytes) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    unsigned slot = CG_DRM_MAPPINGS;
    for (unsigned i = 0; i < CG_DRM_MAPPINGS; i++)
        if (!mappings[i].address) {
            slot = i;
            break;
        }
    if (slot == CG_DRM_MAPPINGS) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    struct cg_drm_map map = {.offset = offset, .bytes = bytes, .prot = (uint32_t)prot};
    int e = d->display.ioctl(d->display.opaque, CG_DRM_IOCTL_MAP, &map, sizeof(map));
    if (e || !map.address || map.address != (uint64_t)(uintptr_t)map.address) {
        errno = e < 0 ? -e : EINVAL;
        return MAP_FAILED;
    }
    mappings[slot] = (struct cg_mapping){(void *)(uintptr_t)map.address, bytes, d->display.opaque, d->display.ioctl};
    return mappings[slot].address;
}

int cg_drm_munmap(void *address, size_t bytes) {
    for (unsigned i = 0; i < CG_DRM_MAPPINGS; i++)
        if (mappings[i].address && mappings[i].address == address) {
            if (mappings[i].bytes != bytes) {
                errno = EINVAL;
                return -1;
            }
            const struct cg_mapping m = mappings[i];
            struct cg_drm_unmap unmap = {(uint64_t)(uintptr_t)address, bytes};
            int e = m.ioctl(m.opaque, CG_DRM_IOCTL_UNMAP, &unmap, sizeof(unmap));
            /* EACCES: the kernel has no client for this device any more (a
             * revoked lease, a closed or reaped client, a quarantined device;
             * drm.c drm_control), so no later UNMAP through it can succeed.
             * The client file's release closes the vma (its pages revoked)
             * and the process's mapping goes with the process. The saved
             * release is dropped so it neither holds the slot nor outlives
             * its device; the caller still learns the refusal. Any other
             * refusal (EBUSY: a frame or transition in flight) keeps it for
             * a retry. */
            if (e == -EACCES) mappings[i] = (struct cg_mapping){0};
            if (e) {
                errno = e < 0 ? -e : EIO;
                return -1;
            }
            mappings[i] = (struct cg_mapping){0};
            return 0;
        }
    return munmap(address, bytes);
}

int cg_drm_retire(void *opaque) {
    for (unsigned i = 0; i < CG_DRM_DEVICES; i++)
        if (devices[i].used && devices[i].display.opaque == opaque) return -EBUSY;
    for (unsigned i = 0; i < CG_DRM_MAPPINGS; i++) {
        if (!mappings[i].address || mappings[i].opaque != opaque) continue;
        /* EACCES dropped the record (cg_drm_munmap): nothing left to retry. */
        if (cg_drm_munmap(mappings[i].address, mappings[i].bytes) && errno != EACCES) return -errno;
    }
    return 0;
}
