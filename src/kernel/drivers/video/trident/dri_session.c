/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuhist round 18: the production caller of trident_dri_open_native (Trident i1 3D session). Glue only; the
 * policy is in historical/trident_layout.c (partition) and trident_3d_owner.c (binding, providers, budget).
 * The XP series is not opened here: it needs the exact-chip flow control of the fx-tridentxp lane. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include "dri.h"
#include "../historical/dri_owner.h"
#include "../historical/trident_3d_owner.h"

#define SERVER_OWNER 0x54520001u         /* the trusted native server's token; the transport never issues it */
#define REGISTER_HANDLE 0x1000u          /* opaque handle of the registers map (dri1_server_addmap) */
#define BUFFERS 4u                       /* 12-byte (register, value) pairs: 341 per 4 KiB buffer */
#define BUFFER_BYTES 4096u
static struct gpuhist_trident_3d session;
static char busid[24];
static const struct dri1_server_version version = {1, 0, 0, "20030403", "Trident CyberBladeXP"};
static bool open_pending;

static void put_decimal(char **at, unsigned value)
{
    char digits[10];
    unsigned n = 0;
    do { digits[n++] = (char)('0' + value % 10u); value /= 10u; } while (value);
    while (n) *(*at)++ = digits[--n];
}

const struct gpuhist_trident_3d *trident_3d_session(void) { return session.planned ? &session : NULL; }

int trident_3d_session_open(void)
{
    if (open_pending || session.planned) return -EBUSY;
    struct gpuhist_dri_physical p;
    int e = trident_dri_describe(&p);
    if (e) return e;
    e = gpuhist_trident_3d_plan(&session, &p);
    if (e) return e;
    char *at = busid;
    memcpy(at, "PCI:", 4); at += 4;
    put_decimal(&at, p.bus); *at++ = ':';
    put_decimal(&at, p.slot); *at++ = ':';
    put_decimal(&at, p.function); *at = 0;
    struct gpuhist_dri_owner_config c = {
        .storage = NULL,
        .budget = gpuhist_trident_3d_budget(BUFFERS, BUFFER_BYTES),
        .hardware = {.live = trident_dri_live},
        .dma = {.generation = p.generation, .buffers = BUFFERS, .bytes = BUFFER_BYTES,
                .sarea_offset = gpuhist_trident_sarea_offset(), .sarea_bytes = gpuhist_trident_sarea_bytes(),
                .register_token = p.register_token, .register_bytes = p.register_bytes,
                .register_handle = REGISTER_HANDLE},
        .server = {.generation = p.generation, .owner = SERVER_OWNER, .framebuffer = p.framebuffer,
                   .framebuffer_bytes = p.framebuffer_bytes, .registers = p.registers,
                   .register_bytes = p.register_bytes, .driver = "trident_dri", .busid = busid, .version = &version}};
    if (!c.budget) { (void)gpuhist_trident_3d_release(&session); return -EINVAL; }
    gpuhist_trident_3d_providers(&session, &c.hardware);
    c.hardware.live = trident_dri_live;
    open_pending = true;
    e = trident_dri_open_native(&c);
    if (e && !trident_dri_current()) {
        if (!trident_dri_close()) { open_pending = false; (void)gpuhist_trident_3d_release(&session); }
    } else if (!e) open_pending = false;
    return e;
}

int trident_3d_session_close(void)
{
    int e = trident_dri_close();
    if (e) return e;
    open_pending = false;
    return session.planned ? gpuhist_trident_3d_release(&session) : 0;
}
