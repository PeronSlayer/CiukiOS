/* SPDX-License-Identifier: MIT
 * fx-r300 rounds 2-3: the Gallium r300 family of the CiukiOS module (ATI
 * Radeon R300/R350/RV350/RV380 and R420/R423/RV410; contract
 * docs/design/f7-family-radeon-r300.md, gpu-platform-complete.md 7.3).
 *
 * The screen is created exactly as Mesa 21.3.9's DRM target helper does it
 * (src/gallium/auxiliary/target-helpers/drm_helper.h:185-191,
 * pipe_r300_create_screen): the upstream radeon winsys constructor with the
 * upstream r300 screen constructor, radeon_drm_winsys_create(fd, config,
 * r300_screen_create). Not taken from there: debug_screen_wrap (the
 * GALLIUM_TRACE/RBUG/DDEBUG/NOOP wrappers, drivers the module does not
 * build) and the driconf option cache (config->options; r300 reads none).
 *
 * CiukiOS glue around that call (no upstream logic changed):
 *  - the device descriptor comes from the module's libdrm personality
 *    (fx-gpuplat round 2: libdrm.c, cg_drm.h; round 3 of this lane replaced
 *    the lane's thin drm_thin.c with it) and stays open while the screen
 *    lives: screen->destroy is wrapped to close it after the upstream
 *    destroy (the winsys keeps and closes its own duplicate). cg_drm_open
 *    keeps the cm_display POINTER it is given, and the frontend passes its
 *    caller's display (cm_create's argument, a local of cm_device_context),
 *    so this file opens the device on its own copy of the display, which
 *    lives in the screen's slot until the device is closed;
 *  - buffer objects are mapped through the personality: the radeon winsys
 *    units are compiled with drm_platform.h forced in (sdk/gallium/build.py
 *    LIBRARY_FORCED_INCLUDE), so radeon_bo_do_map's os_mmap of the DRM
 *    descriptor (radeon_drm_bo.c:473) is a CG_DRM_IOCTL_MAP request;
 *  - three probes refuse a device before the upstream code runs, because
 *    upstream does not fail boundedly there:
 *      DRM_IOCTL_VERSION must answer: the winsys dereferences drmGetVersion's
 *        result unchecked (radeon_drm_winsys.c:155-157);
 *      RADEON_INFO_DEVICE_ID must be an R300/R4xx entry of Mesa's own
 *        r300_pci_ids.h: the winsys also accepts R600 and SI IDs
 *        (radeon_drm_winsys.c:179-197) and r300_parse_chipset abort()s on any
 *        ID outside the r300 table (r300_chipset.c:77-79); IGP (RS4xx/RS6xx)
 *        and R5xx IDs are outside this lane (design section 2);
 *      RADEON_INFO_ACCEL_WORKING2 must be non-zero: the kernel withdrew
 *        acceleration (firmware, ring or IB test failure; design section 5).
 *        Upstream Mesa does not ask for r300 (only Hawaii,
 *        radeon_drm_winsys.c:548-556); the X.Org DDX of the same chips asks
 *        and falls back to unaccelerated output
 *        (xf86-video-ati 6.14.6 src/radeon_kms.c RADEONIsAccelWorking).
 *  - present refuses (-EOPNOTSUPP): the kernel present path (a blit into
 *    the display owner's scanout buffer object, gpu-platform-complete.md
 *    4.8) is a later round of fx-r300, and a frame is never reported shown
 *    before it reached the display. */
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <xf86drm.h>
#include "radeon_drm.h"
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include "pipe/p_screen.h"
#include "radeon/radeon_winsys.h"
#include "radeon/drm/radeon_drm_public.h"
#include "r300/r300_public.h"
#include "util/simple_mtx.h"

/* Mesa families of include/pci_ids/r300_pci_ids.h this lane admits: the
 * discrete R3xx/R4xx parts. Linux v6.1.100 groups the same IDs as
 * CHIP_R300/R350/RV350/RV380 and CHIP_R420/R423/RV410 (Mesa's RV370 IDs are
 * Linux RV380 ones, its R430/R480/R481 Linux R420/R423 ones; the host test
 * checks the two tables against each other). */
static const char *const admitted_families[] = {"R300", "R350",  "RV350", "RV370", "RV380", "R420",
                                                "R423", "R430",  "R480",  "R481",  "RV410"};

static const struct {
    uint32_t id;
    const char *family;
} chips[] = {
#define CHIPSET(pci_id, name, family) {pci_id, #family},
#include "pci_ids/r300_pci_ids.h"
#undef CHIPSET
};

static bool admitted(uint32_t id) {
    for (unsigned i = 0; i < sizeof(chips) / sizeof(chips[0]); i++) {
        if (chips[i].id != id)
            continue;
        for (unsigned f = 0; f < sizeof(admitted_families) / sizeof(admitted_families[0]); f++)
            if (!strcmp(chips[i].family, admitted_families[f]))
                return true;
        return false;
    }
    return false;
}

static bool info(int fd, uint32_t request, uint32_t *value) {
    struct drm_radeon_info q;
    memset(&q, 0, sizeof(q));
    q.request = request;
    q.value = (uint64_t)(uintptr_t)value;
    return drmCommandWriteRead(fd, DRM_RADEON_INFO, &q, sizeof(q)) == 0;
}

/* Open screens, their device descriptors and the display copy each
 * descriptor names (one per display device). A slot is reserved (busy)
 * from the start of screen_create until its screen is destroyed. */
#define SCREENS 16
static simple_mtx_t lock = _SIMPLE_MTX_INITIALIZER_NP;
static struct {
    bool busy;
    struct pipe_screen *screen;
    void (*destroy)(struct pipe_screen *);
    int fd;
    struct cm_display display;
} screens[SCREENS];

static void slot_release(unsigned slot) {
    simple_mtx_lock(&lock);
    memset(&screens[slot], 0, sizeof(screens[slot]));
    simple_mtx_unlock(&lock);
}

static void screen_destroy(struct pipe_screen *screen) {
    unsigned slot = SCREENS;
    simple_mtx_lock(&lock);
    for (unsigned i = 0; i < SCREENS; i++)
        if (screens[i].busy && screens[i].screen == screen)
            slot = i;
    simple_mtx_unlock(&lock);
    if (slot == SCREENS)
        return;
    /* The upstream destroy still issues ioctls on the winsys' duplicate,
     * which names this slot's display: close the device, then free the slot. */
    screens[slot].destroy(screen);
    cg_drm_close(screens[slot].fd);
    slot_release(slot);
}

static struct pipe_screen *screen_create(const struct cm_display *d) {
    if (!d || !d->ioctl)
        return NULL;
    simple_mtx_lock(&lock);
    unsigned slot = 0;
    while (slot < SCREENS && screens[slot].busy)
        slot++;
    if (slot < SCREENS) {
        screens[slot].busy = true;
        screens[slot].display = *d;
        screens[slot].fd = -1;
    }
    simple_mtx_unlock(&lock);
    if (slot == SCREENS)
        return NULL;
    int fd = cg_drm_open(&screens[slot].display);
    if (fd < 0) {
        slot_release(slot);
        return NULL;
    }
    struct pipe_screen *screen = NULL;
    drmVersionPtr version = drmGetVersion(fd);
    uint32_t id = 0, accel = 0;
    if (version && info(fd, RADEON_INFO_DEVICE_ID, &id) && admitted(id) &&
        info(fd, RADEON_INFO_ACCEL_WORKING2, &accel) && accel) {
        struct pipe_screen_config config;
        memset(&config, 0, sizeof(config));
        struct radeon_winsys *rw = radeon_drm_winsys_create(fd, &config, r300_screen_create);
        if (rw)
            screen = rw->screen;
    }
    drmFreeVersion(version);
    if (!screen) {
        cg_drm_close(fd);
        slot_release(slot);
        return NULL;
    }
    simple_mtx_lock(&lock);
    screens[slot].screen = screen;
    screens[slot].destroy = screen->destroy;
    screens[slot].fd = fd;
    screen->destroy = screen_destroy;
    simple_mtx_unlock(&lock);
    return screen;
}

static int present(const struct cm_display *d, struct pipe_screen *screen, struct pipe_context *pipe,
                   struct pipe_resource *color) {
    (void)d;
    (void)screen;
    (void)pipe;
    (void)color;
    return -EOPNOTSUPP;
}

const struct cg_family cg_r300_family = {
    .id = CG_FAMILY_R300,
    .name = "r300",
    .screen_create = screen_create,
    .present = present,
};
