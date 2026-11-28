/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuhist round 18: the production caller of s3virge_dri_open_native (ViRGE 3D session). Glue only: every
 * policy lives in historical/s3v_layout.c (partition), s3v_3d_owner.c (pins, providers, budget) and the
 * retained owner (dri_owner.c); the physical facts come from s3virge_dri_describe under the display
 * reservation. No client record decides anything here. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/kernel.h>
#include "dri.h"
#include "../historical/dri_owner.h"
#include "../historical/s3v_3d_owner.h"
#include "../historical/s3v_dma.h"

#define SERVER_OWNER 0x53330001u         /* the trusted native server's token; the transport never issues it */
#define REGISTER_HANDLE 0x1000u          /* opaque handle of the registers map (dri1_server_addmap) */
static struct gpuhist_s3v_3d session;
static drm_s3v_init_t init;
static char busid[24];
static const struct dri1_server_version version = {2, 0, 0, "20020630", "S3 ViRGE"};
static bool open_pending;                 /* a failed open may have retained the owner: close first */

static void put_decimal(char **at, unsigned value)
{
    char digits[10];
    unsigned n = 0;
    do { digits[n++] = (char)('0' + value % 10u); value /= 10u; } while (value);
    while (n) *(*at)++ = digits[--n];
}

const struct gpuhist_s3v_3d *s3virge_3d_session(void) { return session.planned ? &session : NULL; }

int s3virge_3d_session_open(unsigned texture_bytes)
{
    if (open_pending || session.planned) return -EBUSY;
    struct gpuhist_dri_physical p;
    int e = s3virge_dri_describe(&p);
    if (e) return e;
    e = gpuhist_s3v_3d_plan(&session, &p, texture_bytes);
    if (e) return e;
    /* "PCI:bus:slot:function", the form the original DDX's drmOpen/SetBusid compares */
    char *at = busid;
    memcpy(at, "PCI:", 4); at += 4;
    put_decimal(&at, p.bus); *at++ = ':';
    put_decimal(&at, p.slot); *at++ = ':';
    put_decimal(&at, p.function); *at = 0;
    unsigned sarea = gpuhist_s3v_sarea_offset();
    const struct gpuhist_s3v_layout *l = &session.layout;
    init = (drm_s3v_init_t){.func = S3V_INIT_DMA, .pcimode = 1, .mmio_offset = REGISTER_HANDLE,
        .sarea_priv_offset = sarea,
        .front_offset = 0, .front_width = p.width, .front_height = p.height, .front_pitch = p.pitch,
        .back_offset = l->back, .back_width = p.width, .back_height = p.height, .back_pitch = p.pitch,
        .depth_offset = l->depth, .depth_width = p.width, .depth_height = p.height, .depth_pitch = p.pitch,
        .texture_offset = l->texture};
    struct gpuhist_dri_owner_config c = {
        .storage = NULL,
        .budget = gpuhist_s3v_3d_budget(S3V_DMA_BUF_NR, S3V_DMA_BUF_SZ, sizeof(drm_s3v_sarea_t),
                                        GPUHIST_S3V_3D_FAMILY_BYTES),
        .hardware = {.live = s3virge_dri_live},
        .dma = {.generation = p.generation, .buffers = S3V_DMA_BUF_NR, .bytes = S3V_DMA_BUF_SZ,
                .sarea_offset = sarea, .sarea_bytes = sizeof(drm_s3v_sarea_t),
                .register_token = p.register_token, .register_bytes = p.register_bytes,
                .register_handle = REGISTER_HANDLE},
        .server = {.generation = p.generation, .owner = SERVER_OWNER, .framebuffer = p.framebuffer,
                   .framebuffer_bytes = p.framebuffer_bytes, .registers = p.registers,
                   .register_bytes = p.register_bytes, .driver = "s3v", .busid = busid, .version = &version},
        .init = &init};
    if (!c.budget) { (void)gpuhist_s3v_3d_release(&session); return -EINVAL; }
    gpuhist_s3v_3d_providers(&session, &c.hardware);
    c.hardware.live = s3virge_dri_live;
    open_pending = true;
    e = s3virge_dri_open_native(&c, &session.layout);
    if (e && !s3virge_dri_current()) {
        /* A failed open with nothing retained: the session record ends here. A retained owner keeps it
         * (its providers point into it) until s3virge_3d_session_close proves the close. */
        if (!s3virge_dri_close()) { open_pending = false; (void)gpuhist_s3v_3d_release(&session); }
    } else if (!e) open_pending = false;
    return e;
}

int s3virge_3d_session_close(void)
{
    int e = s3virge_dri_close();
    if (e) return e;
    open_pending = false;
    return session.planned ? gpuhist_s3v_3d_release(&session) : 0;
}
