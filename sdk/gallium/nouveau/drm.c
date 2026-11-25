/* SPDX-License-Identifier: MIT
 * fx-nv30: the libdrm core entry points the libdrm 2.4.110 libdrm_nouveau
 * units and the Mesa 21.3.9 nouveau driver call (nm of the four units:
 * drmIoctl, drmCommand{None,Read,Write,WriteRead}, drmGetVersion,
 * drmFreeVersion, drmCloseBufferHandle, drmPrime{HandleToFD,FDToHandle},
 * drmOpen, drmClose), implemented as libdrm's own xf86drm.c implements
 * them (line numbers of libdrm-2.4.110/xf86drm.c cited per function) over
 * the CiukiOS DRM transport instead of ioctl(2): see cg_drm.h.
 *
 * SEAM(fx-gpuplat round 2, design 7.4): the shared Gallium personality
 * (drmIoctl and friends for every Gallium family) is being written in that
 * lane. When it lands, the libdrm functions below are deleted in favour of
 * it (the linker reports the duplicate names); the device descriptors and
 * the MAP/UNMAP/PRESENT requests move with them if that lane adopts them.
 * Nothing here is nouveau-specific except that libdrm_nouveau is its only
 * caller today. */
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <xf86drm.h>
#include "cg_drm.h"

#define CG_IOC_SIZE(request) ((uint32_t)(((request) >> 16) & 0x3fffu))
#define CG_DEVICES 8u
#define CG_MAPPINGS 256u

struct device {
    const struct cm_display *display;
    dev_t dev;
    ino_t ino;
    int fd; /* the descriptor cg_drm_open returned */
};
struct mapping {
    void *address;
    size_t bytes;
    const struct cm_display *display;
};

static struct device devices[CG_DEVICES];
static struct mapping mappings[CG_MAPPINGS];

/* Every duplicate of a device descriptor refers to the same open file, so
 * the file identity (st_dev, st_ino) names the display. */
static const struct cm_display *display_of(int fd) {
    struct stat st;
    if (fd < 0 || fstat(fd, &st))
        return NULL;
    for (unsigned i = 0; i < CG_DEVICES; i++)
        if (devices[i].display && devices[i].dev == st.st_dev && devices[i].ino == st.st_ino)
            return devices[i].display;
    return NULL;
}

int cg_drm_open(const struct cm_display *display) {
    if (!display || !display->ioctl)
        return -EINVAL;
    unsigned slot = CG_DEVICES;
    for (unsigned i = 0; i < CG_DEVICES; i++)
        if (!devices[i].display) {
            slot = i;
            break;
        }
    if (slot == CG_DEVICES)
        return -ENOSPC;
#if defined(__linux__)
    /* Host profile: an anonymous file gives each display its own identity. */
    int fd = memfd_create("ciuki-drm", MFD_CLOEXEC);
#else
    /* CiukiOS native profile: the render device itself (as the native GL
     * clients open it, apps/desktop/anim3d_mesa.c). One device per boot.
     * SEAM(fx-gpuplat round 4): the PE profile needs CRT descriptors. */
    int fd = open("/dev/dri/card0", O_RDWR);
#endif
    if (fd < 0)
        return -errno;
    struct stat st;
    if (fstat(fd, &st)) {
        int e = -errno;
        close(fd);
        return e;
    }
    for (unsigned i = 0; i < CG_DEVICES; i++)
        if (devices[i].display && devices[i].dev == st.st_dev && devices[i].ino == st.st_ino) {
            close(fd); /* the same device file already names another display */
            return -EBUSY;
        }
    devices[slot] = (struct device){display, st.st_dev, st.st_ino, fd};
    return fd;
}

void cg_drm_close(int fd) {
    for (unsigned i = 0; i < CG_DEVICES; i++)
        if (devices[i].display && devices[i].fd == fd) {
            devices[i] = (struct device){0};
            close(fd);
            return;
        }
}

/* xf86drm.c:623-632. ioctl(2) on a DRM descriptor becomes the display's
 * ioctl callback; its -errno result becomes -1 with errno, as ioctl(2). The
 * transport is synchronous, so the EINTR/EAGAIN restart has nothing to do. */
int drmIoctl(int fd, unsigned long request, void *arg) {
    const struct cm_display *d = display_of(fd);
    if (!d) {
        errno = EBADF;
        return -1;
    }
    uint32_t bytes = CG_IOC_SIZE(request);
    if (bytes && !arg) {
        errno = EFAULT;
        return -1;
    }
    int e = d->ioctl(d->opaque, (unsigned)request, arg, bytes);
    if (e) {
        errno = e < 0 ? -e : EIO;
        return -1;
    }
    return 0;
}

/* xf86drm.c:3025-3123. */
int drmCommandNone(int fd, unsigned long index) {
    return drmIoctl(fd, DRM_IO(DRM_COMMAND_BASE + index), NULL) ? -errno : 0;
}
int drmCommandRead(int fd, unsigned long index, void *data, unsigned long size) {
    unsigned long request = DRM_IOC(DRM_IOC_READ, DRM_IOCTL_BASE, DRM_COMMAND_BASE + index, size);
    return drmIoctl(fd, request, data) ? -errno : 0;
}
int drmCommandWrite(int fd, unsigned long index, void *data, unsigned long size) {
    unsigned long request = DRM_IOC(DRM_IOC_WRITE, DRM_IOCTL_BASE, DRM_COMMAND_BASE + index, size);
    return drmIoctl(fd, request, data) ? -errno : 0;
}
int drmCommandWriteRead(int fd, unsigned long index, void *data, unsigned long size) {
    unsigned long request =
        DRM_IOC(DRM_IOC_READ | DRM_IOC_WRITE, DRM_IOCTL_BASE, DRM_COMMAND_BASE + index, size);
    return drmIoctl(fd, request, data) ? -errno : 0;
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

static void free_kernel_version(drm_version_t *v) {
    if (!v)
        return;
    free(v->name);
    free(v->date);
    free(v->desc);
    free(v);
}

static char *dup_or_empty(const char *s) { return strdup(s ? s : ""); }

/* xf86drm.c:1314-1345: two DRM_IOCTL_VERSION calls (lengths, then the
 * strings), strings terminated here, copied as drmCopyVersion (1284-1295). */
drmVersionPtr drmGetVersion(int fd) {
    drm_version_t *v = calloc(1, sizeof(*v));
    drmVersionPtr r = NULL;
    if (!v)
        return NULL;
    if (drmIoctl(fd, DRM_IOCTL_VERSION, v))
        goto out;
    if (v->name_len && !(v->name = calloc(1, v->name_len + 1)))
        goto out;
    if (v->date_len && !(v->date = calloc(1, v->date_len + 1)))
        goto out;
    if (v->desc_len && !(v->desc = calloc(1, v->desc_len + 1)))
        goto out;
    if (drmIoctl(fd, DRM_IOCTL_VERSION, v))
        goto out;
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
    r->name = dup_or_empty(v->name);
    r->date = dup_or_empty(v->date);
    r->desc = dup_or_empty(v->desc);
    if (!r->name || !r->date || !r->desc) {
        drmFreeVersion(r);
        r = NULL;
    }
out:
    free_kernel_version(v);
    return r;
}

/* xf86drm.c:3338-3345. */
int drmCloseBufferHandle(int fd, uint32_t handle) {
    struct drm_gem_close args;
    memset(&args, 0, sizeof(args));
    args.handle = handle;
    return drmIoctl(fd, DRM_IOCTL_GEM_CLOSE, &args);
}

/* xf86drm.c:3305-3336. The kernel refuses PRIME (no cross-process buffer
 * sharing, gpuplat 4.2); the request still goes to it, so the refusal is the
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

/* xf86drm.c:1180 (drmOpen by name/bus id, used only by libdrm's
 * nouveau_device_open) and 1687 (drmClose of such a descriptor): CiukiOS
 * opens a device only through the GL front end (cg_drm_open), never by
 * scanning device nodes, so there is nothing to open or close here. */
int drmOpen(const char *name, const char *busid) {
    (void)name;
    (void)busid;
    errno = ENODEV;
    return -ENODEV;
}
int drmClose(int fd) {
    (void)fd;
    return 0;
}

/* libdrm_macros.h:57-60 drm_mmap/drm_munmap, bound here by platform.h. */
void *cg_drm_mmap(void *address, size_t bytes, int prot, int flags, int fd, uint64_t offset) {
    (void)flags;
    const struct cm_display *d = display_of(fd);
    if (!d || address || !bytes) {
        errno = d ? EINVAL : EBADF;
        return MAP_FAILED;
    }
    unsigned slot = CG_MAPPINGS;
    for (unsigned i = 0; i < CG_MAPPINGS; i++)
        if (!mappings[i].address) {
            slot = i;
            break;
        }
    if (slot == CG_MAPPINGS) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    struct cg_drm_map map = {.offset = offset, .bytes = bytes, .prot = (uint32_t)prot};
    int e = d->ioctl(d->opaque, CG_DRM_IOCTL_MAP, &map, sizeof(map));
    if (e || !map.address || map.address != (uint64_t)(uintptr_t)map.address) {
        errno = e < 0 ? -e : EINVAL;
        return MAP_FAILED;
    }
    mappings[slot] = (struct mapping){(void *)(uintptr_t)map.address, bytes, d};
    return mappings[slot].address;
}

int cg_drm_munmap(void *address, size_t bytes) {
    for (unsigned i = 0; i < CG_MAPPINGS; i++)
        if (mappings[i].address && mappings[i].address == address) {
            if (mappings[i].bytes != bytes) {
                errno = EINVAL;
                return -1;
            }
            const struct cm_display *d = mappings[i].display;
            struct cg_drm_unmap unmap = {(uint64_t)(uintptr_t)address, bytes};
            mappings[i] = (struct mapping){0};
            int e = d->ioctl(d->opaque, CG_DRM_IOCTL_UNMAP, &unmap, sizeof(unmap));
            if (e) {
                errno = e < 0 ? -e : EIO;
                return -1;
            }
            return 0;
        }
    /* Not a device mapping: an ordinary one of the process. */
    return munmap(address, bytes);
}
