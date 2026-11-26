/* SPDX-License-Identifier: MIT
 * fx-nv30 round 7: Mesa 21.3.9's nv30 driver (the -m32 Gallium module of
 * tests/host/test_nv30_port.py --mesa, softpipe + the nv30 family) as a GL
 * client of the real nouveau module, run by tests/host/nv30_port_test.c in
 * the same -m32 process (tests/host/nv30_mesa_client.c). Plain C types
 * only: the test side never sees Mesa's or libdrm's headers. */
#ifndef NV30_MESA_CLIENT_H
#define NV30_MESA_CLIENT_H
#include <stddef.h>
#include <stdint.h>

/* What the host gives the client: every request of the display
 * (cm_display.ioctl: the Linux DRM requests on the module's DRM file, the
 * personality's MAP/UNMAP through the layer's MAP, PRESENT), and the image
 * the last PRESENT showed (width x height 32-bit pixels, `pitch` pixels
 * apart; NULL before any). */
struct nv30m_host {
    void *ctx;
    int (*ioctl)(void *ctx, unsigned request, void *arg, size_t size);
    const uint32_t *(*presented)(void *ctx, unsigned *width, unsigned *height, unsigned *pitch);
};

struct nv30m_result {
    /* the first check that failed (line 0: none) */
    int failed_line;
    const char *failed;
    char renderer[32], vendor[32];
    unsigned texture_units;            /* GL_MAX_TEXTURE_IMAGE_UNITS */
    /* the frame: GL error, cm_swap's answer, the presented image */
    unsigned gl_error;
    int swap;
    unsigned presents, width, height;
    /* pixels of the clear colour, of the triangle, of neither */
    unsigned clear_pixels, covered, other;
    uint32_t centroid;
    /* personality traffic the client's display saw */
    unsigned requests, maps, unmaps;
};

int nv30m_frame(const struct nv30m_host *, uint32_t chipset, struct nv30m_result *);
#endif
