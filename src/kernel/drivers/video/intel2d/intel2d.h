/* Ciuki private transport interface. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_INTEL2D_PRIVATE_H
#define CIUKI_INTEL2D_PRIVATE_H
#include <ciuki/display_driver.h>

#define INTEL_RING_BYTES 65536u
#define INTEL_DMA_PAGES 25u /* ring (16), physical HWS (1), scanline scratch (8) */
#define INTEL_DMA_BYTES (INTEL_DMA_PAGES * 4096u)
#define INTEL_TAIL 0x2030u
#define INTEL_HEAD 0x2034u
#define INTEL_START 0x2038u
#define INTEL_CTL 0x203cu
#define INTEL_HWS 0x2080u
#define INTEL_MODE 0x209cu
#define INTEL_INSTDONE 0x2090u
#define INTEL_HIC 0x70u
#define INTEL_PGTBL 0x2020u
#define INTEL_IDLE (1u << 9)
#define INTEL_SEQ 0x40u
#define INTEL_SCRATCH 0x80u
#define INTEL_WAIT_US 50000u
#define INTEL_POLL_LIMIT 100000u

/* Per-chip evidence gate; see intel-ring-gtt-reservation.md, Amendments 1 and 2. */
struct intel_chip {
    uint16_t device, bridge;
    bool gen2;
    uint32_t idle_mask;
    const char *refusal;
};
const struct intel_chip *intel_chip_lookup(uint16_t);

/* One deadline, presenter slice and frozen-clock cap for the entire call. */
struct intel_wait {
    uint64_t deadline, slice;
    unsigned polls;
};
struct intel_io {
    void *ctx;
    uint32_t (*read)(void *, uint32_t);
    void (*write)(void *, uint32_t, uint32_t);
    uint32_t (*pte)(void *, unsigned);
    void (*set_pte)(void *, unsigned, uint32_t);
    /* Clean WB storage, order CPU WC writes, drain chipset write buffers. */
    int (*publish)(void *, const void *, unsigned, struct intel_wait *);
    uint32_t (*status)(void *, volatile uint32_t *);
    uint64_t (*now)(void *);
    void (*relax)(void *);
    bool (*valid)(void *); /* pinned display/registry generation and scanout */
};
int intel_hic_flush(const struct intel_io *, struct intel_wait *,
                    int (*pause)(void *), void *pause_arg);
struct intel_engine {
    const struct intel_chip *chip;
    struct intel_io io;
    struct fb_device fb;
    struct accel_ops ops;
    uint32_t *memory;
    uint32_t physical, gpu, tail, seq, pgtbl;
    /* Optional renderer backing produced/pinned by this same 2D owner.
     * It precedes the ring in both the contiguous allocation and aperture.
     * saved_heap is preallocated outside presenter; never a stack array. */
    uint32_t heap_physical, heap_gpu, heap_pages, *saved_heap;
    unsigned entries, first;
    uint32_t saved_ptes[INTEL_DMA_PAGES], saved_ring[4], saved_hws;
    /* fx-i915: the engine is leased to the Linux i915 port (handover);
     * the registers it found there, which the port must put back. */
    uint32_t handed_hws, handed_hwstam;
    bool mapped, touched, active, quarantined, cpu_safe, pending, stopped, handed;
    const char *reason;
    uint64_t operations, waits, fallbacks;
    int (*pause)(void *);
    void *pause_arg;
};
bool intel_mode_valid(const struct fb_device *);
int intel_reserve(struct intel_engine *, const struct fb_device *, const struct intel_io *,
                  uint32_t *, uint32_t, unsigned, uint16_t device);
int intel_engine_start(struct intel_engine *);
int intel_engine_stop(struct intel_engine *);
/* Presenter held; one overall deadline. Genuine FILL/COPY and pixel readback,
 * restoring scanout bytes only after completion/idle has proved CPU safety. */
int intel_engine_selfcheck(struct intel_engine *, uint64_t deadline);
int intel_engine_heap(struct intel_engine *, uint32_t physical, unsigned pages, uint32_t *saved);
int intel_engine_idle(struct intel_engine *, uint64_t deadline);
/* fx-i915 (docs/design/f7-family-intel-gen2-gen3.md, "Hand-over"): the
 * window the owner reserves for the Linux v6.1.100 i915 port under 3d=probe:
 * the port's fixed objects (16 KiB ring, status page, the 256 KiB scratch of
 * the i830 CS-TLB workaround, intel-gtt's scratch page), a 256 KiB batch
 * pool, two colour planes and a depth plane of the mode at 32 bpp and a
 * 2 MiB texture pool. */
#define INTEL_I915_FIXED_BYTES ((4u + 1u + 64u + 1u + 64u) * 4096u)
#define INTEL_I915_TEXTURE_BYTES (2u << 20)
uint32_t intel_i915_window_bytes(unsigned width, unsigned height);
/* Leases the engine to the i915 port: proves the ring idle, stops it and
 * restores every register and GTT entry (intel_engine_stop), then reports
 * the window (the renderer heap: GTT entries heap_gpu/4096 on, invalid as
 * leased, backed by heap_physical) and the HWS_PGA and HWSTAM values the
 * port must put back. Gen2 with a reserved heap only. While handed, start
 * and every 2D operation refuse; stop is a no-op. */
struct intel_handover {
    uint32_t heap_physical, heap_gpu, heap_pages, hws, hwstam, pgtbl;
};
int intel_engine_handover(struct intel_engine *, struct intel_handover *);
/* After the port's destroy returned 0: checks that the port put back the
 * window entries and HWS_PGA/HWSTAM, then starts the 2D ring again and runs
 * the 2D self-check. A refusal leaves the engine handed (not started). */
int intel_engine_takeback(struct intel_engine *, uint64_t deadline);
void intel_engine_quarantine(struct intel_engine *, const char *);
extern const struct display_driver intel2d_gen2_driver, intel2d_gen3_driver;
#endif
