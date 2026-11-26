/* SPDX-License-Identifier: MIT
 * fx-nv30 round 5: a libdrm_nouveau 2.4.110 client of the real nouveau
 * module (tests/host/nv30_libdrm_client.c), run by the host test of the
 * module (tests/host/nv30_port_test.c) in the same -m32 process. Plain C
 * types only: the test side never sees libdrm's headers. */
#ifndef NV30_LIBDRM_CLIENT_H
#define NV30_LIBDRM_CLIENT_H
#include <stddef.h>
#include <stdint.h>

/* What the host gives the client: its DRM file (one Linux DRM request on
 * it), mmap/munmap of that file at a GEM mmap offset, the channel the 3D
 * model follows (with the client's index buffer mapping, which the model's
 * hook rewrites before the GPU's fetch), and the frame check of the colour
 * target at a VRAM offset (wrong channels; covered pixels in *covered). */
struct nv30l_host {
    void *ctx;
    int (*ioctl)(void *ctx, uint32_t request, void *arg);
    void *(*map)(void *ctx, uint64_t offset, uint64_t bytes);
    int (*unmap)(void *ctx, void *address, uint64_t bytes);
    void (*channel)(void *ctx, int chid, uint16_t *index_map);
    unsigned (*frame)(void *ctx, uint64_t color_offset, unsigned *covered);
};

struct nv30l_result {
    /* the first call that failed (line 0: none), its name and error */
    int failed_line, error;
    const char *failed;
    /* nouveau_drm_new / nouveau_device_new (NVIF NV_DEVICE + NV_DEVICE_V0_INFO) */
    uint32_t drm_version, chipset;
    int nvif;
    uint64_t vram_size, gart_size;
    int channel;
    /* the indexed triangle: kick, wait, the colour target's placement and
     * the frame check; the scanout clear's kick (refused) and a kick after it */
    int draw, wait, hostile, after;
    /* kicks after NVIF DEL and NEW of the 3D object under the same handle:
     * a method on its subchannel, then its bind (both refused) */
    int freed, rebind;
    uint64_t color_offset;
    unsigned bad, covered;
    /* personality traffic: MAP/UNMAP requests the client made */
    unsigned maps, unmaps;
};

int nv30l_run(const struct nv30l_host *, uint32_t chipset, uint32_t cls3d, struct nv30l_result *);
#endif
