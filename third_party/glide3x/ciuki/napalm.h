/* Private kernel platform boundary for Glide's VSA-100 board routines.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_GLIDE_NAPALM_H
#define CIUKI_GLIDE_NAPALM_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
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
/* Pure capture of the complete original _grEnableSliCtrl, no device access. */
int tdfx_port_napalm_masks(unsigned chips, unsigned band_log2, uint32_t fbz_mode, uint32_t masks[4]);
/* Pure capture of Glide's complete FSAA topology/table/offset logic. The
 * optional jitter callback returns the same encoded 3.4 value as upstream
 * GLIDE_34GETENV; it runs without device authority. legacy_offsets means
 * FX_GLIDE_AA_SAMPLE was present (upstream selects a different table).
 * Output is unchanged on failure. No sample count is silently reduced. */
struct tdfx_napalm_aa_request {
    unsigned chips, samples, band_log2;
    uint32_t fbz_mode;
    bool force_old, legacy_offsets;
    void *ctx;
    uint32_t (*jitter)(void *, const char *, uint32_t);
};
struct tdfx_napalm_aa_plan {
    unsigned sli_count, samples_per_chip, sample_offset_index;
    bool secondary;
    uint32_t sli[4], aa[4];
};
int tdfx_port_napalm_aa_plan(const struct tdfx_napalm_aa_request *, struct tdfx_napalm_aa_plan *);
/* A caller-owned snapshot for the original mode routine, taken after BAR
 * reservation/relocation and with all producers excluded. Initialize it
 * to zero; valid state remains owned until end succeeds. No command or
 * write-only rendering register is treated as readable state. */
#define TDFX_NAPALM_CONFIG_COUNT 10u
#define TDFX_NAPALM_STATE_REGS 25u
struct tdfx_napalm_state {
    unsigned chips;
    bool valid;
    uint32_t config[4][TDFX_NAPALM_CONFIG_COUNT];
    uint32_t registers[4][TDFX_NAPALM_STATE_REGS];
    uint8_t crtc[4][32];
    uint8_t sequencer[4][5];
    uint8_t graphics[4][9];
    uint8_t attribute[4][21];
    uint8_t selectors[4][6]; /* CRTC, sequencer, graphics, attribute, misc, enable */
};
/* Begin calls the complete upstream mode routine. Any error attempts an
 * independent rollback. restored=false means authority must be retained.
 * End refuses a live FIFO/busy chip before changing any saved control and
 * verifies every restored readable control before invalidating the state. */
int tdfx_port_napalm_begin(const struct tdfx_napalm_io *, const struct tdfx_napalm_mode *,
                          struct tdfx_napalm_state *, bool *restored);
int tdfx_port_napalm_end(const struct tdfx_napalm_io *, struct tdfx_napalm_state *, bool *restored);
int tdfx_port_napalm_offscreen_begin(const struct tdfx_napalm_io *, unsigned chips,
                                    struct tdfx_napalm_state *, bool *restored);
/* Recovery of an offscreen slave has no active display to reset. Calls
 * the original h3InitResetAll, disables its abandoned FIFO, then proves
 * raw STATUS/depth on every slave. Never replays an interrupted stream. */
int tdfx_port_napalm_reset_slaves(const struct tdfx_napalm_io *, unsigned chips);
/* Raw, bounded proof for the complete board, with FIFO 0 and FIFO 1
 * disabled. May be used without a mode transaction, before CPU access or
 * assignment handback. Performs no write, reset or mode change. */
int tdfx_port_napalm_idle(const struct tdfx_napalm_io *, unsigned chips);
/* Offscreen counterpart of minihwc's hwcAAReadRegion16. The owner must
 * exclude every producer and own both decode ranges before prepare returns.
 * read_lfb addresses the current master aperture after upstream remapping.
 * Buffers use the upstream packed SLI rows and 128-byte x 32-line tiles.
 * The output has four uint16_t components (B,G,R,A) per pixel; shift is
 * log2(samples), exactly as the original resolve returns it. */
enum tdfx_napalm_format { TDFX_NAPALM_565, TDFX_NAPALM_1555, TDFX_NAPALM_8888 };
/* Individually owned apertures need no BAR remapping. The original whole
 * hwcReadRegion* bodies still gather their packed scanlines/components. */
struct tdfx_napalm_gather {
    void *ctx;
    int (*read)(void *, unsigned chip, uint32_t offset, unsigned bytes, uint32_t *);
    unsigned chips;
    enum tdfx_napalm_format format;
    uint32_t width, height, x, y, read_width, read_height;
};
int tdfx_port_napalm_gather(const struct tdfx_napalm_gather *, uint16_t *, size_t);
/* Independent-aperture FSAA gather: sample 0/1 names the primary/secondary
 * attachment on that die. The callback owns and bounds those attachments.
 * Output contains sums, not averaged colour. Validate with aa_plan before
 * allocating attachments; a plan with inconsistent contributors refuses
 * before any attachment read. An access error invalidates partial output. */
struct tdfx_napalm_sample_gather {
    struct tdfx_napalm_aa_request aa;
    void *ctx;
    int (*read)(void *, unsigned chip, unsigned sample, uint32_t offset, unsigned bytes, uint32_t *);
    enum tdfx_napalm_format format;
    uint32_t width, height, x, y, read_width, read_height;
};
int tdfx_port_napalm_gather_samples(const struct tdfx_napalm_sample_gather *, uint16_t *, size_t, unsigned *shift);
struct tdfx_napalm_readback {
    unsigned chips, sli_count, samples;
    enum tdfx_napalm_format format;
    uint32_t width, height, x, y, read_width, read_height;
    uint32_t color, color_second, tile_stride, lfb_stride, memory_bytes;
    /* A disjoint, registry-owned decode even on a one-chip board. */
    uint32_t temporary_bar;
    bool second_buffer;
};
struct tdfx_napalm_readback_io {
    const struct tdfx_napalm_io *registers;
    void *ctx;
    int (*prepare)(void *, const struct tdfx_napalm_readback *);
    int (*read_lfb)(void *, uint32_t offset, unsigned bytes, uint32_t *);
};
/* result and scratch must be disjoint, each read_width*read_height*8
 * bytes. On failure result/shift are unchanged; restored says whether all
 * mutated controls have their original values. It is not an idle proof. */
int tdfx_port_napalm_readback(const struct tdfx_napalm_readback_io *,
    const struct tdfx_napalm_readback *, uint16_t *result, uint16_t *scratch,
    size_t scratch_bytes, unsigned *shift, bool *restored);
#endif
