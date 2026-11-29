/* Migrated Ciuki model; retained legacy copy is not a runtime dependency.
 * SPDX-License-Identifier: GPL-2.0-only */
/* CiukiOS software VGA device. No host ports, BIOS calls, allocator or clock.
 *
 * This is a device model, NOT a DOS VM or a replacement BIOS. A monitor must
 * route every guest VGA port and A0000-BFFFF access here, including DPMI maps.
 * Directly mapping these planes into a guest does NOT implement VGA latches.
 *
 * Reference: Chips & Technologies 82C452 Data Sheet, revision 2.1, September
 * 1991, standard VGA registers pp. 31-64:
 * https://www.dosdays.co.uk/media/c_and_t/82C452_VGA_Controller_Sep91.pdf
 * Cross-check: QEMU v9.2.0 hw/display/vga.c, vga_mem_readb/writeb and scanout:
 * https://github.com/qemu/qemu/blob/v9.2.0/hw/display/vga.c
 * Physical chain-4 organization follows DOSBox-X's hardware-tested generic
 * VGA_ChainedVGA_Slow_Handler (not the distinct Tseng ET4000 behavior):
 * https://github.com/joncampbell123/dosbox-x/blob/dosbox-x-v2025.05.03/src/hardware/vga_memory.cpp
 * Scanout byte/word/dword strides are cross-checked against vga_draw.cpp at
 * the same tag. Chipset-specific C&T/Tseng extended address XORs are excluded.
 * This implementation uses PHYSICAL plane addresses. Unlike QEMU's compacted
 * representation, CRTC word/dword addressing changes scanout, not CPU access.
 * For example chained CPU bytes 0..7 occupy plane addresses 0 and 4; an
 * unchained Mode X framebuffer uses consecutive addresses in each plane.
 */
#ifndef CIUKIOS_VIRTUAL_VGA_H
#define CIUKIOS_VIRTUAL_VGA_H

#include <stdint.h>

/* CVGA_DEVICE_ONLY builds only port and aperture emulation (cvga_read/
 * write_port, cvga_read/write/peek_vram) for HDPMI's protected-mode fault
 * path, whose image must stay below RVA 10000h. Mode tables, BIOS mode
 * set-up, fonts, geometry and scanout belong to CVSESSION's full copy. */
#define CVGA_PLANE_SIZE 65536UL
#define CVGA_DIRTY_GRANULE 8u       /* plane bytes represented by one dirty bit */
#define CVGA_DIRTY_BYTES 1024u      /* 65536 / 8 / 8 per plane */
#define CVGA_STATE_BYTES 267100UL
#define CVGA_BLINK_VISIBLE 1u
#define CVGA_CURSOR_VISIBLE 2u
/* fx-egavideo round 3: render flag. 9-dot text (Clocking Mode bit 0
 * clear) is drawn with eight dots per character cell: the ninth dot of
 * every cell is left out of the row (cvga_render_row8_at). */
#define CVGA_TEXT_8DOT 4u

#if defined(__WATCOMC__)
#define CVGA_CALL __cdecl
#else
#define CVGA_CALL
#endif

typedef struct cvga_state {
    uint8_t plane[4][CVGA_PLANE_SIZE];
    uint8_t latch[4];
    uint8_t seq[5], gc[9], crtc[25], attr[21];
    uint8_t dac[256][3];              /* guest/native: six or eight bits */
    uint8_t dac_bits;                 /* 8 for VBE 4F08h; otherwise standard six */
    uint8_t seq_index, gc_index, crtc_index, attr_index, attr_data_phase;
    uint8_t misc, feature, enable;
    uint8_t dac_mask, dac_index, dac_component, dac_read_mode;
    uint8_t dac_write_index;          /* 3C8h readback independent of read cursor */
    uint8_t dac_pending[3];           /* RGB write latch; CLUT commits on blue */
    uint32_t changes;                /* monotonically wrapping invalidation */
    /* Incremented only when a value read by scanout (CRTC, attribute, DAC,
     * DAC mask, clocking/reset/character-map sequencer registers, GC shift and
     * memory-map registers, misc/enable) actually changes. Latch, map-mask,
     * bit-mask and write-mode updates do not redraw anything by themselves. */
    uint32_t display_changes;
    /* One bit per 8-byte granule of each plane, set when a stored plane byte
     * changes value. A presenter consumes and clears these bits. */
    uint8_t dirty[4][CVGA_DIRTY_BYTES];
} cvga_state;
typedef char cvga_state_layout_must_match[(sizeof(cvga_state) == CVGA_STATE_BYTES) ? 1 : -1];

typedef struct cvga_geometry {
    unsigned width, height;          /* repeated rows removed only when identical */
    unsigned scan_repeat;            /* physical scanlines per returned row */
    unsigned text, char_width, char_height;
    unsigned blank;                  /* presenter must output black, not DAC[0] */
} cvga_geometry;

/* Bulk harvest of a writable chained aperture span. Physical plane offsets
 * and holes match byte stores; caller bounds the span to the 64 KiB window. */
void cvga_store_chain4_span(cvga_state *, unsigned at, const uint8_t *, unsigned bytes);
/* Checked by the monitor: unchained A000 64 KiB, identity mode 0 or
 * mode-1 MOVSB from VRAM. RAM source points at the first element (also DF).
 * Zero declines with no effects. Marks only the destination granules. */
int cvga_planar_run(cvga_state *, unsigned dest, const uint8_t *ram_source,
                    unsigned vga_source, unsigned size, unsigned count,
                    int backwards, int move, uint32_t value);

/* Standard IBM VGA BIOS parameter-table values for one mode. seq holds SR1-SR4
 * (SR0 is always 03h after a mode set); attr holds AR00-AR13 (AR14 = 0). The
 * test harness cross-checks these arrays against the QEMU/SeaVGABIOS ROM. */
typedef struct cvga_mode_params {
    uint8_t mode, text, columns, rows, char_height, palette;
    uint16_t page_bytes, segment, width, height;
    uint8_t seq[4], misc, crtc[25], attr[20], gc[9];
} cvga_mode_params;

void CVGA_CALL cvga_init(cvga_state *v);
/* Register presets only; DAC and font are supplied by the guest/BIOS adapter.
 * Supported: text 00h-03h, 16-colour planar 0Dh/0Eh/10h/12h, 2-colour 11h and
 * 256-colour 13h. mode may contain bit 7 (preserve video memory). Other modes,
 * including CGA 04h-06h and monochrome 07h/0Fh, return 0 without changing
 * state. preserve_vram also overrides clearing. No BIOS-data updates. A
 * non-preserving set clears all four planes to zero, including plane 2.
 */
int CVGA_CALL cvga_set_bios_mode(cvga_state *v, unsigned mode, int preserve_vram);
/* NULL for unsupported modes. Bit 7 is ignored. */
const cvga_mode_params *CVGA_CALL cvga_find_mode(unsigned mode);
/* Direct plane store for firmware-level operations (virtual BIOS glyphs,
 * scrolls, pixels) that real VGA firmware performs by reprogramming the
 * sequencer/graphics controller. Marks damage; never touches latches.
 * plane < 4 and at < 65536 are the caller's responsibility. */
void CVGA_CALL cvga_store_plane(cvga_state *v, unsigned plane, unsigned at, uint8_t value);
/* Installs one exact caller-provided 256 x 16 font into plane 2, font bank 0. */
void CVGA_CALL cvga_load_font_8x16(cvga_state *v, const uint8_t *font4096);
/* status1 is supplied by monitor timing: bit 0 display-disabled, bit 3 retrace.
 * It is never advanced as a side effect of polling a port.
 */
uint8_t CVGA_CALL cvga_read_port(cvga_state *v, uint16_t port, uint8_t status1);
void CVGA_CALL cvga_write_port(cvga_state *v, uint16_t port, uint8_t value);
/* Full physical guest address, not an unchecked offset. Out-of-aperture reads
 * return FF and writes are ignored. Read accesses load all four VGA latches.
 */
uint8_t CVGA_CALL cvga_read_vram(cvga_state *v, uint32_t address);
/* The plane (0..3) a CPU write to A0000-AFFFF stores unchanged, or -1: the map
 * mask selects exactly one plane, write mode 0, no set/reset, rotate or logical
 * operation, bit mask FFh, neither chain-4 nor odd/even, 64 KiB window at
 * A0000h. Then mapping that plane's memory at the window is exact for writes
 * (latches are unused); reads return that plane without loading the latches.
 * Any register write must re-evaluate it, so a latch copy (write mode 1)
 * traps again before its latch-loading reads. */
int CVGA_CALL cvga_direct_plane(const cvga_state *v);
/* Identity chain-4 mode-13h accesses. A linear byte o corresponds to plane
 * o & 3, physical plane offset o & FFFCh. Reads return that byte without
 * latch loading; latches are unused by the permitted write-mode-0 stores. */
int CVGA_CALL cvga_direct_linear(const cvga_state *v);
/* The plane (0..3) a CPU read from A0000-AFFFF returns unchanged, or -1: the
 * same window conditions, read mode 0 and latch-independent write mode 0
 * (bit mask FFh, no logical operation). Masked/logical mode-0 stores and
 * modes 1-3 need latch-loading reads and must trap. */
int CVGA_CALL cvga_direct_read_plane(const cvga_state *v);
void CVGA_CALL cvga_write_vram(cvga_state *v, uint32_t address, uint8_t value);
/* The value cvga_read_vram would return, WITHOUT loading the latches or any
 * other side effect. For monitors/diagnostics only; guest reads must use
 * cvga_read_vram because real hardware always loads the latches. */
uint8_t CVGA_CALL cvga_peek_vram(const cvga_state *v, uint32_t address);
/* Supported scanout: normal-address VGA text, 16-colour planar graphics,
 * mode 13h and unchained 256-colour (Mode X), with CRTC start, pitch, split,
 * horizontal panning, font banks, cursor and blink. CGA shift/interleave,
 * custom shift-load/count divisors, VBE and chipset extensions return 0.
 * Extended-memory-disable compatibility mappings are deliberately unsupported;
 * memory accesses return FF/ignore writes while SR04 bit 1 is clear.
 */
int CVGA_CALL cvga_get_geometry(const cvga_state *v, cvga_geometry *g);
/* Visible text cells, using the same CRTC start/pitch/split as scanout.
 * Returns the total column count, or zero for graphics/invalid rows. */
unsigned cvga_text_chunk(const cvga_state *, unsigned row, unsigned column,
                         uint8_t *characters, unsigned capacity, unsigned *rows);
/* No partial output: insufficient capacity or unsupported mode returns 0.
 * Outputs DAC indexes after attribute lookup and pixel mask, not RGB. A
 * blanked screen emits zero indexes; geometry.blank tells the presenter to
 * bypass the DAC and use black even when palette entry zero is nonblack.
 * Blink/cursor phases are explicitly supplied; no timer or host coupling.
 */
unsigned CVGA_CALL cvga_render_row8(const cvga_state *v, unsigned y, uint8_t *dest,
                                   unsigned capacity, unsigned frame_flags);
/* fx-egavideo: the per-frame scanout values a VGA CRTC latches. The start
 * address (CR0Ch/CR0Dh) and the byte pan (CR08h bits 5-6) are latched at
 * the start of vertical retrace and the pel pan (AR13h) at its end, so a
 * guest that writes the start, waits for retrace and then writes the pel
 * pan (Commander Keen's VW_SetScreen) never shows a new start with the
 * old pan (DOSBox Staging v0.82.2 vga_draw.cpp VGA_DisplayStartLatch at
 * vrstart, VGA_PanningLatch at vrend). cvga_scan_latch fills one from the
 * live registers. The *_at forms render, address or check damage with
 * the given latch; a NULL latch means the live registers, exactly the
 * forms without the suffix. */
typedef struct cvga_latch { uint16_t start; uint8_t pel_pan, byte_pan; } cvga_latch;
void cvga_scan_latch(const cvga_state *v, cvga_latch *latch);
unsigned cvga_render_row8_at(const cvga_state *v, const cvga_latch *latch, unsigned y, uint8_t *dest,
                             unsigned capacity, unsigned frame_flags);
int cvga_row_reads_dirty_at(const cvga_state *v, const cvga_latch *latch, unsigned y,
                            const uint8_t dirty[4][CVGA_DIRTY_BYTES]);
int cvga_chain4_row_at(const cvga_state *v, const cvga_latch *latch, unsigned y, unsigned *base, unsigned *pan);
int cvga_modex_row_at(const cvga_state *v, const cvga_latch *latch, unsigned y, unsigned *base, unsigned *pan);
/* 1 when geometry row y (as used by cvga_render_row8) reads a plane byte in a
 * granule set in dirty[][], else 0. Text-mode font (plane 2) dependencies are
 * NOT included: a presenter must redraw all text rows when plane 2 changes.
 * Returns 1 (conservatively) for unsupported/unrenderable geometry. */
int CVGA_CALL cvga_row_reads_dirty(const cvga_state *v, unsigned y,
                                   const uint8_t dirty[4][CVGA_DIRTY_BYTES]);
/* Byte-addressed, unchained indexed scanout only. Uses the generic row
 * setup for split/preset/pan; caller caches the resulting row addresses. */
int cvga_chain4_row(const cvga_state *v, unsigned y, unsigned *base, unsigned *pan);
int cvga_chain4_dirty(unsigned base, unsigned pan, unsigned width,
                      const uint8_t dirty[4][CVGA_DIRTY_BYTES]);
int cvga_modex_row(const cvga_state *, unsigned y, unsigned *base, unsigned *pan);
int cvga_modex_dirty(unsigned base, unsigned pan, unsigned width,
                     const uint8_t dirty[4][CVGA_DIRTY_BYTES]);

/* fx-gamesquit round 4: sets bit (a & 7) of used[p][a >> 3] for every plane
 * byte p:a that scanout reads (the addresses cvga_render_row8 reads for
 * every geometry row, plus the two text font banks in plane 2); bits
 * already set stay set. 1, or 0 for unrenderable geometry (nothing
 * defined); a blanked screen reads nothing. A screen snapshot reads only
 * these bytes from the adapter. */
int CVGA_CALL cvga_scanout_bytes(const cvga_state *v, uint8_t used[4][CVGA_PLANE_SIZE / 8]);

/* 1 when text row y (geometry row) shows a blinking character with blink
 * enabled, or a scanline of the visible text cursor: the only pixels that
 * change with the CVGA_BLINK_VISIBLE / CVGA_CURSOR_VISIBLE phases. 0 for
 * graphics, blanked or unrenderable geometry. */
int CVGA_CALL cvga_row_phase_sensitive(const cvga_state *v, unsigned y);

#endif
