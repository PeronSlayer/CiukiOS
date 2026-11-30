/* SPDX-License-Identifier: GPL-2.0-only
 * fx-sis315 round 4: the SiS 315/330 provider's side of the 3D session unit
 * (src/kernel/drivers/video/sis/sis315_3d_gl.c) for host fixtures that compile that unit itself.
 * register.c supplies these accessors in the kernel (sis315_3d_engine/pci/blocked/quarantine) and
 * engine.c the DDX idle and mode checks (sis_sync, sis_mode_supported); here they are one engine
 * record whose 3D queue writer, idle proof and screen-to-screen copy the fixture chooses.
 * Include after sis315_3d_gl.c (or its header). */
#ifndef CIUKI_SIS315_PROVIDER_FIXTURE_H
#define CIUKI_SIS315_PROVIDER_FIXTURE_H
#include <string.h>

static struct sis_engine sis315_fx_engine;
static struct pci_func sis315_fx_pci;
static bool sis315_fx_blocked;
static unsigned sis315_fx_quarantines, sis315_fx_syncs;
static const char *sis315_fx_reason;
static int sis315_fx_sync_error;      /* the next sis_sync answers this (0: idle) */
static int (*sis315_fx_on_sync)(void); /* optional: the chip finishes its queue (0) or hangs */

struct sis_engine *sis315_3d_engine(void) { return &sis315_fx_engine; }
const struct pci_func *sis315_3d_pci(void) { return &sis315_fx_pci; }
bool sis315_3d_blocked(void) { return sis315_fx_blocked; }
void sis315_3d_quarantine(const char *why)
{
    /* register.c quarantine(): the provider stops accepting work, the engine is marked. */
    sis315_fx_quarantines++;
    sis315_fx_reason = why;
    sis315_fx_engine.quarantined = true;
    sis315_fx_blocked = true;
}
int sis_sync(void *ctx)
{
    struct sis_engine *e = ctx;
    sis315_fx_syncs++;
    if (sis315_fx_sync_error) return sis315_fx_sync_error;
    if (sis315_fx_on_sync) {
        int r = sis315_fx_on_sync();
        if (r) return r;
    }
    e->cpu_safe = true;
    return 0;
}
bool sis_mode_supported(const struct fb_device *d) { return d && (d->bpp == 16 || d->bpp == 32); }

/* A SiS 315 provider in the given mode: PCI device (0x0325 class 0x400, 0x0330 class 0x800),
 * frame buffer at BAR 0, the DDX's cursor (and queue) at the top of 16 MiB. */
static void sis315_fx_provider(uint16_t device, const struct fb_device *fb,
                               int (*queue3d)(struct sis_engine *, const uint32_t *, unsigned))
{
    memset(&sis315_fx_engine, 0, sizeof(sis315_fx_engine));
    memset(&sis315_fx_pci, 0, sizeof(sis315_fx_pci));
    sis315_fx_pci.vendor = 0x1039;
    sis315_fx_pci.device = device;
    sis315_fx_pci.bar[0] = fb->phys;
    sis315_fx_engine.fb = *fb;
    sis315_fx_engine.generation = SIS_315;
    sis315_fx_engine.active = sis315_fx_engine.cpu_safe = true;
    sis315_fx_engine.cursor_offset = (16u << 20) - (1u << 20);
    sis315_fx_engine.ddx_queue3d = queue3d;
    sis315_fx_blocked = false;
    sis315_fx_quarantines = sis315_fx_syncs = 0;
    sis315_fx_reason = 0;
    sis315_fx_sync_error = 0;
    sis315_fx_on_sync = 0;
}
#endif
