/* SPDX-License-Identifier: MIT
 * fx-svga round 2: the VMware SVGA3D Gallium family of the CiukiOS module
 * (libciuki-gallium.so, only the cm_* boundary visible), driven through
 * cm_create with display.driver = CG_FAMILY_SVGA and a recording kernel
 * channel on cm_display.ioctl.
 *
 * The channel is not a vmwgfx model: it answers DRM_IOCTL_VERSION and
 * DRM_VMW_GET_PARAM from a table and fails DRM_VMW_GET_3D_CAP, so every
 * scenario ends in a refusal whose exact request sequence is checked
 * against the unmodified winsys (vmw_screen_dri.c svga_drm_winsys_screen_create,
 * vmw_screen.c vmw_winsys_create, vmw_screen_ioctl.c vmw_ioctl_init) and
 * whose request numbers and argument sizes are checked against the Linux
 * v6.1.100 UAPI (include/uapi/drm/vmwgfx_drm.h, the DRM_IOCTL_VMW_*
 * definitions of drivers/gpu/drm/vmwgfx/vmwgfx_drv.c:60-151). The end-to-end
 * run on the vmwgfx port is tests/host/gallium_svga_e2e_test.c.
 *
 * fx-drmrender: the capability display is a render client; the channel
 * refuses (-EACCES, counted as refused) what Linux v6.1.100 drm_ioctl_permit
 * refuses a render-node file (tests/host/drm_render_allow.h, drm_ioctl.c and
 * vmwgfx_drv.c vmw_ioctls[]), before answering. */
#include <drm/vmwgfx_drm.h>
#include "ciuki_gallium.h"
#include "drm_render_allow.h"
#undef NDEBUG
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* vmwgfx_drv.c:60-62, 101-103, 149-151 (Linux v6.1.100). */
#define VMW_GET_PARAM DRM_IOWR(DRM_COMMAND_BASE + DRM_VMW_GET_PARAM, struct drm_vmw_getparam_arg)
#define VMW_GET_3D_CAP DRM_IOW(DRM_COMMAND_BASE + DRM_VMW_GET_3D_CAP, struct drm_vmw_get_3d_cap_arg)
/* device_include/svga_reg.h:409, 422-423 (Linux v6.1.100). */
#define CAP_3D 0x00004000u
#define CAP_GBOBJECTS 0x08000000u
#define CAP_DX 0x10000000u
/* svga3d_caps.h:52: SVGA_FIFO_3D_CAPS_LAST - SVGA_FIFO_3D_CAPS + 1 words. */
#define FIFO_3D_CAPS_BYTES (256u * 4u)

#define MAX_LOG 64
struct request {
    unsigned number;
    size_t bytes;
    uint32_t param;          /* GET_PARAM */
    uint64_t buffer;         /* GET_3D_CAP */
    uint32_t max_size;
};

struct kernel {
    const char *name;
    int major, minor;
    uint64_t params[32];     /* GET_PARAM answers; ~0: -EINVAL */
    int cap_result;          /* GET_3D_CAP */
    struct request log[MAX_LOG];
    unsigned count, other;
    unsigned refused;        /* fx-drmrender: drm_ioctl_permit's refusals */
};

static size_t copy_field(char *buffer, size_t *length, const char *value) {
    /* drm_ioctl.c:473-498 drm_copy_field: at most *length bytes, *length = strlen. */
    size_t n = strlen(value);
    size_t copy = n < *length ? n : *length;
    if (copy && buffer)
        memcpy(buffer, value, copy);
    *length = n;
    return copy;
}

static int channel(void *opaque, unsigned number, void *argument, size_t bytes) {
    struct kernel *k = opaque;
    assert(k->count < MAX_LOG);
    struct request *r = &k->log[k->count++];
    r->number = number;
    r->bytes = bytes;
    int permit = dra_render_permit(&dra_vmwgfx_table, number);   /* fx-drmrender: the display is a render client */
    if (permit) {
        k->refused++;
        return permit;
    }
    if (number == DRM_IOCTL_VERSION) {
        assert(bytes == sizeof(struct drm_version));
        struct drm_version *v = argument;
        v->version_major = k->major;
        v->version_minor = k->minor;
        v->version_patchlevel = 0;
        copy_field(v->name, &v->name_len, k->name);
        copy_field(v->date, &v->date_len, "20211206");
        copy_field(v->desc, &v->desc_len, "Linux drm driver for VMware graphics devices");
        return 0;
    }
    if (number == VMW_GET_PARAM) {
        assert(bytes == sizeof(struct drm_vmw_getparam_arg));
        struct drm_vmw_getparam_arg *a = argument;
        r->param = a->param;
        if (a->param >= 32 || k->params[a->param] == ~0ull)
            return -EINVAL;
        a->value = k->params[a->param];
        return 0;
    }
    if (number == VMW_GET_3D_CAP) {
        assert(bytes == sizeof(struct drm_vmw_get_3d_cap_arg));
        struct drm_vmw_get_3d_cap_arg *a = argument;
        r->buffer = a->buffer;
        r->max_size = a->max_size;
        return k->cap_result;
    }
    k->other++;
    return -EINVAL;
}

/* Open descriptors of this process (the personality's are real ones,
 * memfd_create on the host: libdrm.c cg_drm_open). */
static unsigned open_fds(void) {
    DIR *dir = opendir("/proc/self/fd");
    assert(dir);
    unsigned n = 0;
    for (struct dirent *e; (e = readdir(dir));)
        n += e->d_name[0] != '.';
    closedir(dir);
    return n;
}

/* A capability display: no plane needed (read_only), as the WGL bridge's
 * probe context; the family must still refuse before any rendering. */
static struct cm_display display_for(struct kernel *k) {
    struct cm_display d;
    memset(&d, 0, sizeof(d));
    d.driver = CG_FAMILY_SVGA;
    d.width = 64;
    d.height = 64;
    d.color_bits = 32;
    d.depth_bits = 24;
    d.double_buffer = 1;
    d.read_only = 1;
    d.render = 1;   /* fx-drmrender */
    d.opaque = k;
    d.ioctl = k ? channel : NULL;
    return d;
}

static void kernel_init(struct kernel *k, const char *name, int major, int minor) {
    memset(k, 0, sizeof(*k));
    k->name = name;
    k->major = major;
    k->minor = minor;
    for (unsigned i = 0; i < 32; i++)
        k->params[i] = ~0ull;
    k->cap_result = -EINVAL;
}

static void expect_version_pairs(const struct kernel *k, unsigned first, unsigned pairs) {
    for (unsigned i = 0; i < pairs * 2; i++) {
        assert(k->log[first + i].number == DRM_IOCTL_VERSION);
        assert(k->log[first + i].bytes == sizeof(struct drm_version));
    }
}

static void expect_params(const struct kernel *k, unsigned first, const uint32_t *params, unsigned n) {
    for (unsigned i = 0; i < n; i++) {
        const struct request *r = &k->log[first + i];
        if (r->number != VMW_GET_PARAM || r->param != params[i]) {
            fprintf(stderr, "request %u: number %#x param %u, expected GET_PARAM %u\n", first + i, r->number,
                    r->param, params[i]);
            abort();
        }
    }
}

int main(void) {
    assert(VMW_GET_PARAM == 0xC0106440u);  /* _IOWR('d', 0x40, 16 bytes) */
    assert(VMW_GET_3D_CAP == 0x4010644Du); /* _IOW('d', 0x4d, 16 bytes) */
    struct kernel k;
    struct cm_display d;

    /* 1. No channel: the personality has no device to open. */
    d = display_for(NULL);
    assert(!cm_create(&d, NULL));
    printf("PASS svga no-channel: cm_create refused, no request\n");

    /* 2. Another kernel driver behind the device. */
    kernel_init(&k, "radeon", 2, 20);
    d = display_for(&k);
    assert(!cm_create(&d, NULL));
    assert(k.count == 2);
    expect_version_pairs(&k, 0, 1);
    printf("PASS svga wrong-driver: %u requests (DRM_IOCTL_VERSION x2), refused before the winsys\n", k.count);

    /* 3. vmwgfx older than 2.17: the winsys would log through the VMware
     * backdoor (vmw_msg.c:451-466); refused before the winsys. */
    kernel_init(&k, "vmwgfx", 2, 16);
    d = display_for(&k);
    assert(!cm_create(&d, NULL));
    assert(k.count == 2);
    printf("PASS svga vmwgfx-2.16: refused before the winsys (%u requests)\n", k.count);

    /* 4. vmwgfx 2.20 without 3D (vmw_screen_ioctl.c:1013-1019: PARAM_3D == 0
     * -> "No 3D enabled", out_no_3d). Repeated past the 8 devices of the
     * personality (cg_drm.h CG_DRM_DEVICES) and the family's 8 screen
     * records: every descriptor the family and the winsys opened (the
     * winsys' own dup, vmw_screen.c:153, closed at out_no_ioctl :206-207)
     * was closed again and no record is left. */
    unsigned fds = open_fds();
    for (unsigned round = 0; round < 40; round++) {
        kernel_init(&k, "vmwgfx", 2, 20);
        k.params[DRM_VMW_PARAM_3D] = 0;
        d = display_for(&k);
        assert(!cm_create(&d, NULL));
        /* family check, svga_drm_winsys_screen_create (vmw_screen_dri.c:101),
         * vmw_ioctl_init (vmw_screen_ioctl.c:988) */
        assert(k.count == 7);
        expect_version_pairs(&k, 0, 3);
        const uint32_t p[] = {DRM_VMW_PARAM_3D};
        expect_params(&k, 6, p, 1);
        assert(!k.other && !k.refused);
    }
    assert(open_fds() == fds);
    printf("PASS svga no-3d: 7 requests (VERSION x6, GET_PARAM 3D) x40 rounds, descriptors released (%u open "
           "before and after)\n", fds);

    /* 5. Legacy (host-backed) 3D, no GB objects: the winsys reaches
     * GET_3D_CAP with the FIFO caps block size (vmw_screen_ioctl.c:1148-1166,
     * 1181-1200); the kernel fails it -> out_no_caps. */
    kernel_init(&k, "vmwgfx", 2, 20);
    k.params[DRM_VMW_PARAM_3D] = 1;
    k.params[DRM_VMW_PARAM_FIFO_HW_VERSION] = 0x20001; /* SVGA3D_HWVERSION_WS8_B1 */
    k.params[DRM_VMW_PARAM_HW_CAPS] = CAP_3D;
    k.params[DRM_VMW_PARAM_MAX_SURF_MEMORY] = 128u << 20;
    d = display_for(&k);
    assert(!cm_create(&d, NULL));
    {
        expect_version_pairs(&k, 0, 3);
        const uint32_t p[] = {DRM_VMW_PARAM_3D, DRM_VMW_PARAM_FIFO_HW_VERSION, DRM_VMW_PARAM_HW_CAPS,
                              DRM_VMW_PARAM_MAX_SURF_MEMORY};
        expect_params(&k, 6, p, 4);
        assert(k.count == 11);
        assert(k.log[10].number == VMW_GET_3D_CAP && k.log[10].max_size == FIFO_3D_CAPS_BYTES && k.log[10].buffer);
        assert(!k.other && !k.refused);
    }
    printf("PASS svga legacy-3d: 11 requests, GET_3D_CAP of %u bytes into a client buffer, refused at caps\n",
           FIFO_3D_CAPS_BYTES);

    /* 6. Guest-backed VGPU10 (VirtualBox 7 VMSVGA10 / VMware): the GB branch
     * of vmw_ioctl_init (:1054-1147) in upstream order; GET_3D_CAP asks for
     * the 3D_CAPS_SIZE the kernel reported (Linux 6.1.100: 262 devcaps). */
    kernel_init(&k, "vmwgfx", 2, 20);
    k.params[DRM_VMW_PARAM_3D] = 1;
    k.params[DRM_VMW_PARAM_FIFO_HW_VERSION] = 0x20001;
    k.params[DRM_VMW_PARAM_HW_CAPS] = CAP_3D | CAP_GBOBJECTS | CAP_DX;
    k.params[DRM_VMW_PARAM_MAX_MOB_MEMORY] = 256u << 20;
    k.params[DRM_VMW_PARAM_MAX_MOB_SIZE] = 128u << 20;
    k.params[DRM_VMW_PARAM_DX] = 1;
    k.params[DRM_VMW_PARAM_HW_CAPS2] = 0;
    k.params[DRM_VMW_PARAM_SM4_1] = 1;
    k.params[DRM_VMW_PARAM_SM5] = 0;
    k.params[DRM_VMW_PARAM_3D_CAPS_SIZE] = 262u * 4u;
    d = display_for(&k);
    assert(!cm_create(&d, NULL));
    {
        expect_version_pairs(&k, 0, 3);
        const uint32_t p[] = {DRM_VMW_PARAM_3D,          DRM_VMW_PARAM_FIFO_HW_VERSION, DRM_VMW_PARAM_HW_CAPS,
                              DRM_VMW_PARAM_MAX_MOB_MEMORY, DRM_VMW_PARAM_MAX_MOB_SIZE,  DRM_VMW_PARAM_DX,
                              DRM_VMW_PARAM_HW_CAPS2,    DRM_VMW_PARAM_SM4_1,           DRM_VMW_PARAM_SM5,
                              DRM_VMW_PARAM_3D_CAPS_SIZE};
        expect_params(&k, 6, p, 10);
        assert(k.count == 17);
        assert(k.log[16].number == VMW_GET_3D_CAP && k.log[16].max_size == 262u * 4u && k.log[16].buffer);
        assert(!k.other && !k.refused);
    }
    printf("PASS svga gb-vgpu10: 17 requests in vmw_ioctl_init's order, GET_3D_CAP of 1048 bytes, refused at caps\n");

    /* 7. The software family is unaffected by the registry change. */
    struct cm_display s;
    memset(&s, 0, sizeof(s));
    s.driver = CG_FAMILY_SOFTPIPE;
    s.width = s.height = 16;
    s.color_bits = 32;
    s.read_only = 1;
    struct cm_context *c = cm_create(&s, NULL);
    assert(c);
    cm_destroy(c);
    printf("PASS families: softpipe and svga registered, softpipe capability context created\n");
    return 0;
}
