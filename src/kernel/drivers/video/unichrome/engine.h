/* Native glue, SPDX-License-Identifier: GPL-2.0-only. Private driver API. */
#ifndef CIUKI_UNICHROME_ENGINE_H
#define CIUKI_UNICHROME_ENGINE_H
#include <ciuki/display_driver.h>

#define UC_MMIO_BYTES 0x10000u
#define UC_WAIT_US 20000u
#define UC_POLL_LIMIT 65536u
#define UC_SCRATCH_BYTES 4096u
struct uc_io {
    void *ctx;
    uint32_t (*read)(void *, unsigned);
    void (*write)(void *, unsigned, uint32_t);
    uint8_t (*indexed)(void *, bool, uint8_t);
    uint64_t (*now)(void *);
    void (*drain)(void *);
    bool (*valid)(void *);
    void (*indexed_write)(void *, bool, uint8_t, uint8_t);
    uint8_t (*input_status)(void *);
};
struct uc_engine {
    struct uc_io io;
    const struct fb_device *fb;
    struct accel_ops ops;
    uint8_t *scratch;
    uint32_t scratch_offset, status, saved[17], generation;
    uint32_t resident_first,resident_end;
    uint32_t recovery_resident_first,recovery_resident_end;
    uint32_t resident_max_rows;
    bool early_cle266;
    uint64_t operations, timeouts;
    bool active, quarantined, cpu_safe, saved_valid, touched, verified_write;
    bool transport_saved, mmio_changed;
    uint8_t saved_sr10, saved_sr1a;
    const char *reason;
    int (*pause)(void *);
    void *pause_ctx;
    /* One owner: the DRM ring is quiesced before native engine access. */
    struct uc_via_device *drm;
    int (*drm_start)(struct uc_engine *, uint32_t, uint32_t);
    int (*drm_stop)(struct uc_engine *);
    int (*drm_quiesce)(struct uc_engine *);
    void *(*drm_map_create)(void *);
    int (*drm_map_control)(void *, uint32_t, uint32_t, void *, uint32_t);
    int (*drm_map_close)(void *);
    struct uc3d_device *render;
    uint32_t lease_epoch;
    uint32_t session_generation;
    bool session_away;
    bool session_admission_held, session_admission;
    bool recovering, retiring;
    int (*access_session)(struct uc_engine *, bool resume);
    int (*render_session)(struct uc_engine *, bool resume);
    int (*render_recover)(struct uc_engine *, unsigned phase);
};
int uc_engine_init(struct uc_engine *, const struct fb_device *, const struct uc_io *,
                   uint8_t *, uint32_t);
void uc_engine_quarantine(struct uc_engine *, const char *);
int uc_engine_probe(void *);
int uc_engine_quiesce(struct uc_engine *);
/* The leading edge of vertical retrace on Input Status 1 bit 3 (io.input_status):
 * 0, -EIO for a lost device (255) or -ETIMEDOUT after 80 ms of io.now. */
int uc_engine_retrace(const struct uc_io *);
bool uc_pci_supported(const struct pci_func *);
extern const struct display_driver unichrome_driver;
#endif
