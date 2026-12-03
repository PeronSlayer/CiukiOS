/* Private kernel platform boundary for Glide's VSA-100 board routines.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_GLIDE_NAPALM_H
#define CIUKI_GLIDE_NAPALM_H
#include <stdint.h>
#include <stdbool.h>
struct tdfx_napalm_io {
    void *ctx;
    int (*config_read)(void *, unsigned chip, unsigned offset, uint32_t *);
    int (*config_write)(void *, unsigned chip, unsigned offset, uint32_t);
    int (*read)(void *, unsigned chip, unsigned offset, uint32_t *);
    int (*write)(void *, unsigned chip, unsigned offset, uint32_t);
    int (*port_read)(void *, unsigned chip, unsigned offset, unsigned width, uint32_t *);
    int (*port_write)(void *, unsigned chip, unsigned offset, unsigned width, uint32_t);
    /* Must reserve all proposed decode ranges before the first PCI write.
     * Called with the exact BAR/decode values mapSlavePhysical will use. */
    int (*reserve)(void *, unsigned chips, uint32_t master_regs, uint32_t master_fb,
                   uint32_t slave_fb, uint32_t io_base);
    uint64_t (*now)(void *);
};
struct tdfx_napalm_mode {
    unsigned chips, band_height, bpp;
    bool sli, aa, analog;
    unsigned aa_sample_high;
    uint32_t memory_bytes, aa_color, aa_depth, aa_depth_end;
};
/* The upstream statics are serialized across callers. An error never
 * releases the owner's leases or implies that a writer is idle. */
int tdfx_port_napalm_map(const struct tdfx_napalm_io *, unsigned chips);
int tdfx_port_napalm_mode(const struct tdfx_napalm_io *, const struct tdfx_napalm_mode *);
int tdfx_port_napalm_render(const struct tdfx_napalm_io *, unsigned chips, unsigned band_log2,
                            unsigned samples, uint32_t fbz_mode, bool enabled);
#endif
