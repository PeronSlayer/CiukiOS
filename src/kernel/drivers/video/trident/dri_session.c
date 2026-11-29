/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuhist round 18: the production caller of trident_dri_open_native (Trident i1 3D session). Glue only; the
 * policy is in historical/trident_layout.c (partition) and trident_3d_owner.c (binding, providers, budget).
 * fx-tridentxp round 3: one owner for every Trident 3D chip; the XP engine's buffers are read by the engine as a
 * PCI bus master (the session enables it through the retained server after open). */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include "dri.h"
#include "../historical/dri_owner.h"
#include "../historical/trident_3d_owner.h"

#define SERVER_OWNER 0x54520001u         /* the trusted native server's token; the transport never issues it */
#define REGISTER_HANDLE 0x1000u          /* opaque handle of the registers map (dri1_server_addmap) */
#define BUFFERS TRIDENT_3D_BUFFERS       /* the two staging buffers of the client (Blade pairs or XP words) */
#define BUFFER_BYTES TRIDENT_3D_BUFFER_BYTES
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
    if (!e && session.xp) {
        e = trident_3d_bus_master();
        if (e && !trident_3d_session_close()) return e;
    }
    return e;
}

int trident_3d_session_close(void)
{
    int e = trident_dri_close();
    if (e) return e;
    open_pending = false;
    return session.planned ? gpuhist_trident_3d_release(&session) : 0;
}

/* ---- fx-tridentxp round 3: the frontend's session entries ---------------------------------------------------- */
int trident_3d_query(struct trident_3d_mode *out)
{
    struct gpuhist_dri_physical p;
    if (!out) return -EINVAL;
    int e = trident_dri_describe(&p);          /* -EBUSY while a session or a native record exists */
    if (e == -EBUSY && session.planned && !open_pending && trident_dri_current()) p = session.physical, e = 0;
    if (e) return e;
    struct gpuhist_trident_layout l;
    bool xp = false;
    e = gpuhist_trident_3d_layout(&p, &l, &xp);  /* the same planner the open uses; no side effect */
    if (e) return e == -EINVAL ? -EOPNOTSUPP : e;
    *out = (struct trident_3d_mode){.generation = p.generation, .device = p.device, .revision = p.revision,
        .width = p.width, .height = p.height, .pitch = p.pitch, .cpp = p.bpp / 8u, .layout = l,
        .vram_bytes = p.framebuffer_bytes, .xp = xp, .green = trident_dri_green_bits()};
    return 0;
}

int trident_3d_window(const int32_t (*boxes)[4], unsigned count)
{
    return session.planned ? gpuhist_trident_3d_set_window(&session, boxes, count) : -ESTALE;
}
int trident_3d_fullscreen(void)
{
    if (!session.planned) return -ESTALE;
    gpuhist_trident_3d_set_fullscreen(&session);
    return 0;
}
int trident_3d_binding(unsigned owner, struct gpuhist_trident_binding *out)
{
    return session.planned ? gpuhist_trident_3d_binding(&session, owner, session.generation, false, out) : -ESTALE;
}
int trident_3d_bus_master(void)
{
    struct gpuhist_dri_owner *o = trident_dri_current();
    if (!session.planned || !o) return -ESTALE;
    if (!session.xp) return 0;
    int e = gpuhist_dri_transport_enter_server(&o->transport);
    if (e) return e;
    e = dri1_server_bus_master(&o->server);
    int left = gpuhist_dri_transport_leave(&o->transport);
    return e ? e : left;
}
