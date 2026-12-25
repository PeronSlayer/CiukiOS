/* Source-backed transport/layout helpers; no silicon qualification claim.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_SAVAGE3D_PRIVATE_H
#define CIUKI_SAVAGE3D_PRIVATE_H
#include "../render3d.h"
#include "savage2d.h"
uint32_t savage3d_fixed_ieee(uint32_t, unsigned);
/* Canonical serializer fixture; hardware variant reverses integer depth. */
int savage3d_triangle_packet(const struct render3d_vertex [3], uint32_t [22]);
int savage3d_hw_triangle_packet(const struct render3d_vertex [3], uint32_t [22]);
/* Pro/SuperSavage texture subtiles are 8x8 (Savage4 differs). The legacy
 * pack wrapper covers one ARGB8888 level; mip helpers cover tiny tails. */
int savage3d_texture_offset(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t *);
int savage3d_pack_texture(void *, size_t, const uint32_t *, uint32_t, uint32_t);
int savage3d_mip_offset(const struct render3d_resource *, unsigned, unsigned, unsigned, uint32_t *);
uint32_t savage3d_texture_bytes(const struct render3d_resource *);
/* Checked plan only; callers must subtract every registry reservation first. */
struct savage3d_plan {
    struct render3d_extent color[2], depth, texture;
    uint32_t color_pitch, depth_pitch, free_bytes, largest_bytes;
};
int savage3d_plan_vram(uint32_t, const struct render3d_extent *, unsigned,
                      uint32_t, uint32_t, struct savage3d_plan *);
struct savage3d_device;
struct mesa_drm_config;
struct savage3d_saved_state { uint32_t tile, bitmap[4], write_mask, power; };
int savage3d_mesa_queue(struct savage3d_device *,const struct mesa_drm_config *,const uint32_t *,unsigned);
/* fx-q3cpu round 4: the same words continued without a fence (a Mesa
 * command buffer's earlier faked-DMA flushes; the last one is fenced). */
int savage3d_mesa_queue_more(struct savage3d_device *,const struct mesa_drm_config *,const uint32_t *,unsigned);
int savage3d_mesa_wait(struct savage3d_device *,uint64_t);
int savage3d_mesa_sync(struct savage3d_device *);
/* fx-q3cpu round 5: the DRI screen's shadow status page
 * (savage2d_shadow_enable) inside this device's presenter 3D section, with
 * no Mesa claim held. 0, or the engine's fault. */
int savage3d_mesa_shadow(struct savage3d_device *,volatile uint32_t *page,uint32_t phys);
/* fx-q3cpu round 6: savage2d_shadow_disable in the same section. */
int savage3d_mesa_shadow_off(struct savage3d_device *,const char *reason);
int savage3d_mesa_poll(struct savage3d_device *);
/* fx-q3submit: hands the engine the deferred words that fit, without a
 * wait (savage3d.c). 1 while words still wait, 0, or the fault's error. */
int savage3d_mesa_drain(struct savage3d_device *);
int savage3d_mesa_guards(struct savage3d_device *,const struct mesa_drm_config *,bool);
int savage3d_mesa_guards_sample(struct savage3d_device *,const struct mesa_drm_config *);
int savage3d_mesa_pixel(struct savage3d_device *,const struct mesa_drm_config *,unsigned,uint32_t *);
int savage3d_mesa_retire(struct savage3d_device *,const struct mesa_drm_config *);
int savage3d_mesa_submit(struct savage3d_device *,const struct mesa_drm_config *,const uint32_t *,unsigned);
int savage3d_mesa_transfer(struct savage3d_device *,const struct mesa_drm_config *,unsigned,uint32_t,void *,uint32_t,bool);
/* Texture write after the verifier's last overlapping reader ticket only;
 * preserves the retained claim and its unrelated in-flight commands. */
int savage3d_mesa_upload(struct savage3d_device *,const struct mesa_drm_config *,uint32_t,void *,uint32_t,uint64_t);
/* fx-hllight (owner decision 2026-12-22, texture_stage.h): the same texture
 * write while its last reader is still in flight, without a wait: the bytes
 * into the client's staging ring, and (Part 2, the fold) the 2D copy's words
 * into its pending prefix, which the owner feeds in front of its next
 * control's words (savage3d_mesa_queue_prefixed) or as a batch of their own.
 * 0, -EAGAIN when it cannot be staged (nothing written; the caller waits for
 * the reader as before), -ENOSPC when the prefix or the ring is full
 * (nothing written; the owner sends the prefix and retries once), or the
 * engine's error. */
struct savage_stage;
int savage3d_mesa_stage_upload(struct savage3d_device *,const struct mesa_drm_config *,struct savage_stage *,
                               uint32_t,const void *,uint32_t);
/* fx-hllight Part 2: savage3d_mesa_queue (fence) or _queue_more (no fence)
 * with `np` words queued right in front of the words under the same claim,
 * unfenced (np may be 0); *ticket (optional): the tail once the words are
 * taken, read before the claim is parked. */
int savage3d_mesa_queue_prefixed(struct savage3d_device *,const struct mesa_drm_config *,const uint32_t *,unsigned,
                                 const uint32_t *,unsigned,bool fence,uint64_t *ticket);
/* savage3d_mesa_poll; `keep` (the caller has words of its own to queue
 * first): at the hold's expiry nothing is released and 1 is returned. */
int savage3d_mesa_poll_held(struct savage3d_device *,bool keep);
int savage3d_mesa_present(struct savage3d_device *,const struct mesa_drm_config *,const struct fb_device *);
/* CIUKI_DRM_PRESENT_PLANE: the same copy from the named drawable plane
 * (CIUKI_DRM_FRONT or CIUKI_DRM_BACK); neither plane is written. */
int savage3d_mesa_present_plane(struct savage3d_device *,const struct mesa_drm_config *,const struct fb_device *,uint32_t);
/* fx-q3scanout (owner decision 2026-12-04, docs/validation/fx-q3scanout.md):
 * the front buffer of an exclusive full-screen client is the scanout, as
 * upstream's is the screen (Linux v6.1.100 savage_state.c
 * savage_dispatch_swap writes BCI_CMD_DEST_GBD; xf86-video-savage 2.3.9
 * savage_accel.c 1322 frontOffset = pScrn->fbOffset). SAVAGE_CMD_SWAP then
 * copies back plane -> scanout and the lease's presentation copies nothing.
 * savage3d_mesa_scanout_front: the proof, repeated at every swap, and the
 * destination words: the lease, generation and pixel layout of the
 * presentation copy (scanout_valid), a client of exactly the mode's size, a
 * linear mapped scanout, and the retained ring Mesa's stream goes through.
 * 0 with the offset and descriptor (the presentation copy's PBD words),
 * -EOPNOTSUPP otherwise (nothing touched). */
int savage3d_mesa_scanout_front(struct savage3d_device *,const struct mesa_drm_config *,const struct fb_device *,
                                uint32_t *offset,uint32_t *bd);
/* savage3d_mesa_queue / _queue_more for words that write the scanout (a swap
 * or front clear of such a client): the batch is the engine's visible one
 * (savage2d.h drm_visible: hang range, the desktop's CPU presents) and, once
 * fenced, the presentation ticket. */
int savage3d_mesa_queue_scanout(struct savage3d_device *,const struct mesa_drm_config *,const uint32_t *,unsigned,bool fence);
/* fx-hllight Part 2: the same with the client's pending staged copies in
 * front (savage3d_mesa_queue_prefixed). */
int savage3d_mesa_queue_scanout_prefixed(struct savage3d_device *,const struct mesa_drm_config *,const uint32_t *,unsigned,
                                         const uint32_t *,unsigned,bool fence);
/* The lease's presentation of such a client: the ordering, the wait for the
 * swap before the last one and the guard samples of savage3d_mesa_present
 * (with present_overlap off on the SuperSavage: its barrier, as before),
 * and no copy (the frame's swap wrote the scanout). */
int savage3d_mesa_publish(struct savage3d_device *,const struct mesa_drm_config *,const struct fb_device *);
/* The scanout's pixels copied into the private front plane (queued behind
 * everything submitted, fenced): the client's 3D engine is about to render
 * into its front buffer, which must be the tiled plane again. The words are
 * the owner's capture (savage3d.c capture) with the Mesa plane's descriptor. */
int savage3d_mesa_capture(struct savage3d_device *,const struct mesa_drm_config *,const struct fb_device *);
/* CPU access to the front buffer of such a client (CIUKI_DRM_READ/UPLOAD of
 * CIUKI_DRM_FRONT): the scanout's linear rows after the engine's barrier,
 * `first`/`bytes` as savage3d_mesa_transfer (the plane's rows of width
 * pixels). */
int savage3d_mesa_transfer_scanout(struct savage3d_device *,const struct mesa_drm_config *,const struct fb_device *,
                                   uint32_t first,void *data,uint32_t bytes,bool write);
/* fx-glwindow: the plane into a window's visible boxes; returns after the copy completed. */
struct render3d_window;
int savage3d_mesa_present_window(struct savage3d_device *,const struct mesa_drm_config *,const struct fb_device *,uint32_t,
                                 const struct render3d_window *);
/* fx-gpuhist round 26 (lead decision 2): the CPU copy of a 16-bit frame of the other layout than the desktop's
 * (savage3d.c mesa_present_cpu). `sink(ctx, line, line_bytes, rect)` receives each piece of the frame as it is read
 * (rect = {0, 0, destination x, y on the screen, pixels, 1}, line holding those pixels) and writes it to the screen;
 * the 2D engine's copy is not issued. The barrier before the read is savage3d_mesa_sync's. */
typedef int (*savage3d_cpu_sink)(void *ctx,const volatile void *line,uint32_t line_bytes,const uint32_t rect[6]);
int savage3d_mesa_present_cpu(struct savage3d_device *,const struct mesa_drm_config *,const struct fb_device *,
                              uint32_t plane,const struct render3d_window *,savage3d_cpu_sink,void *);
const struct render3d_backend *savage3d_backend(void);
#define SAVAGE3D_ALIAS_BYTES (1024u * 8192u)
#define SAVAGE3D_MESA_HOLD_US 20000u
#define SAVAGE3D_BATCH_WORDS (256u * 28u)
/* fx-glperf2: a recorded native job also holds its write mask, clears,
 * 17 state registers and copy around the triangle list (at most 61 words). */
#define SAVAGE3D_RECORD_EXTRA 128u
/* fx-t29: windows of one triangle list. Each 20 ms window is fenced and
 * proven complete before the next (savage2d_render3d_stream); a list that
 * needs more windows than this is refused with the engine idle. 8 windows
 * admit 256 triangles at up to 625 us of feeding each. */
#define SAVAGE3D_STREAM_WINDOWS 8u
#define SAVAGE3D_TEXTURE_MIN (256u * 1024u)
/* fx-q3-savage: the texture size the heap admits (Mesa savage rule). */
#define SAVAGE3D_TEXTURE_LOG2_MAX 10u
uint32_t savage3d_texture_limit(uint32_t pool);
#define SAVAGE3D_PROBE_TOTAL_US 20000000u
#define SAVAGE3D_PROBE_CLIENT_US 5000000u
#define SAVAGE3D_PROBE_PHASE_US 500000u
/* Owner decision 2026-11-10: the precision oracle gates perspective only
 * when set (host tests, investigations); diagnostics otherwise. */
extern bool savage3d_precision_gate;
/* Without the gate: the largest D24 difference from the reference taken as
 * the chip's sample point (2^16 of 2^24, 0.4% of the range). */
#define SAVAGE3D_D24_TOLERANCE 65536
/* fx-t34: a probe yield shorter than this is scheduler latency and does not
 * spend a hardware phase allowance (T23 528d22de: 38 yields, 13.6 ms each
 * on average); a longer gap is contention and still counts. */
#define SAVAGE3D_PROBE_YIELD_CREDIT_US 100000u
#define SAVAGE3D_PROBE_MARKER_US 1000000u
/* img25 BEGIN waited 3.244 s in VFS. Keep CLEAR's separate 1 s reserve
 * inside the attempt; this never authorizes a failed BEGIN. */
#define SAVAGE3D_PROBE_BEGIN_US 4000000u
/* One absolute deadline for each runtime CPU transfer: the uploads of one
 * job, or one on-demand attachment download, including its guards. Windows
 * of 128 accesses yield the presenter mutex; none restarts the deadline. */
#define SAVAGE3D_READBACK_US 200000u
#define SAVAGE3D_REVALIDATE_US 50000u
#define SAVAGE3D_MODE_READY_US 2000000u
/* fx-savage3d: the marker CLEAR runs after every hardware write ended and
 * the engine is restored; a slow or failed CLEAR (T23 img8: -205 after
 * 3.7 s of first-boot disk contention) is retried with its own budget
 * instead of leaving a retained marker that refuses every later boot. */
#define SAVAGE3D_MARKER_TRIES 10u
#define SAVAGE3D_MARKER_RETRY_MS 1000u
/* fx-savage3d: MM48C24, the BCI power management register (RE046-B
 * p. 228, BCI index 5Fh; Mesa savage_bci.h CRI_BCI_Power). S3's own
 * SuperSavage/IXC display driver (s3ssav.dll 6.13.10.1290 for 1014:01FC and
 * 6.13.10.1270) writes 1F17h after enabling the BCI: automatic 3D/2D/MC
 * clock management plus the engine enables. Only bits 3-0 and 11-8 are
 * documented, so only those are compared. */
#define SAVAGE3D_BCI_POWER 0x48c24u
#define SAVAGE3D_VENDOR_POWER 0x00001f17u
#define SAVAGE3D_POWER_DOCUMENTED 0x00000f0fu
/* fx-savage3d2: RE046-B p. 228 bit 8 (3D) is "0 = clock enabled, 1 =
 * disabled"; the T23 firmware leaves 3F00h (A3D=0, bit 8=1: 3D clock off).
 * Bits 12-15 are reserved; the SuperSavage IX/C reads bit 13 back as 1
 * whatever is written (1F17h -> 3F17h), which is why only the documented
 * bits are compared. */
#define SAVAGE3D_POWER_3D_OFF 0x00000100u
/* fx-savage3d2: shared registers a job has changed and not yet restored.
 * A failure with none outstanding, on an idle, unquarantined engine and
 * without a guard overrun, is contained: the 2D engine is not charged. */
#define SAVAGE3D_DIRTY_TILE 1u
#define SAVAGE3D_DIRTY_POWER 2u
#define SAVAGE3D_DIRTY_BCI 4u
#define SAVAGE3D_DIRTY_DIAGNOSTIC 8u
/* One record per step of the first qualification job: the 2D owner's last
 * MM48C60/MM48C64 reads before and after it (no extra status reads), the
 * register the step writes or verifies and its readback, and the time. */
#define SAVAGE3D_STEPS 12u
struct savage3d_step {
    const char *name;
    uint32_t reg, value, status_before, status_after, event_after;
    uint32_t us;
    int error;
};
/* First minimum job only: bounded, idle CPU observations around each GPU
 * stage. Values are native VRAM (D16 is reversed), not shadow expectations.
 * The physical color read independently checks the MM48C40 aperture alias. */
#define SAVAGE3D_PROBE_POINTS 4u
#define SAVAGE3D_PROBE_STAGES 4u
struct savage3d_probe_sample {
    const char *stage;
    uint32_t status, event, tile_color, tile_depth;
    uint32_t color[SAVAGE3D_PROBE_POINTS];
    uint32_t physical_color[SAVAGE3D_PROBE_POINTS];
    uint32_t copy[SAVAGE3D_PROBE_POINTS];
    uint32_t depth[SAVAGE3D_PROBE_POINTS];
    uint32_t valid; /* bit 0 color/physical, bit 1 copy, bit 2 depth */
    uint32_t us;
    int error;
};
#define SAVAGE3D_PROFILE_KINDS 6u
/* fx-t34: MIPMAP LEVEL BIAS for mipmapped samplers (RE046-B p. 190-191,
 * TexCtrl bits 11-3, S4.4), Mesa 7.7's SAVAGE4_LOD_OFFSET (savagetex.c 55,
 * 1374), and the LOD offset it gives in Q8 (10/16 level). */
#define SAVAGE3D_MIP_DBIAS 10u
#define SAVAGE3D_MIP_LOD_BIAS_Q8 (SAVAGE3D_MIP_DBIAS*16u)
#define SAVAGE3D_PROFILE_POINTS 16u
struct savage3d_precision_profile {
    bool valid[SAVAGE3D_PROFILE_KINDS];
    uint8_t red[SAVAGE3D_PROFILE_KINDS][SAVAGE3D_PROFILE_POINTS];
    uint16_t x[SAVAGE3D_PROFILE_POINTS];
    int error; unsigned failed_kind;
    uint64_t us, elapsed_us; /* engine windows (kept out of fullsize_us) and wall clock */
};
struct savage3d_probe_result {
    bool valid;
    uint32_t color, copy, depth, edge, outside_color, outside_depth;
    uint32_t failures;
};
#define SAVAGE3D_CHECK_COLOR 1u
#define SAVAGE3D_CHECK_COPY 2u
#define SAVAGE3D_CHECK_DEPTH 4u
#define SAVAGE3D_CHECK_EDGE 8u
#define SAVAGE3D_CHECK_OUTSIDE_COLOR 16u
#define SAVAGE3D_CHECK_OUTSIDE_DEPTH 32u
#define SAVAGE3D_CHECK_GOURAUD 64u
#define SAVAGE3D_CHECK_FULL_COPY 128u
/* Lead-accepted img23 SuperSavage RGB deviation, see fx-t24-savage3d.md.
 * Scalar/minimum/full-size only: the projective oracle retains its separate
 * UV/LOD witness and one final channel level. COPY equality stays exact. */
#define SAVAGE3D_COLOR_ERROR 3u
/* fx-t31: significant bits of the float the chip keeps in a 24-bit Z word. */
#define SAVAGE3D_D24_SIGNIFICANT_BITS 16u
uint32_t savage3d_d24_truncate(uint32_t word);
#define SAVAGE3D_SWEEP_CASES 14u
/* Private boot evidence, never a public control or an admission result. */
struct savage3d_sweep_result {
    const char *name;
    uint32_t state[17];
    uint32_t before[4], after[4], copy[4], depth[4], linear[4];
    uint32_t valid, failures, mask, format, status, event, us, reset;
    int error;
};
/* Read-only register evidence of the first qualification job (T23 trial
 * records; never a decision input beyond the documented checks). */
struct savage3d_evidence {
    bool valid, job_done, power_left;
    uint32_t bci_power, bci_control, status, event, tile0, agd;
    uint32_t local_ctrl, zbuf_ctrl;
    uint32_t power_written, power_readback, power_restored;
    uint64_t job_us;
    unsigned step_count;
    struct savage3d_step steps[SAVAGE3D_STEPS];
    uint32_t bases[4], texture[4];
    uint32_t state[17], vertex[22];
    uint32_t copy_words[9];
    unsigned state_count, vertex_count, sample_count;
    struct savage3d_probe_sample samples[SAVAGE3D_PROBE_STAGES];
    struct savage3d_probe_result results[3];
    /* First minimum's canonical readback and emitted words, not MMIO reads. */
    bool minimum_read, minimum_state_valid, minimum_draw_valid;
    uint32_t minimum_color, minimum_copy, minimum_depth, minimum_second;
    uint32_t minimum_outside, minimum_depth_outside;
    uint32_t minimum_state[17], minimum_draw[22];
    uint32_t minimum_base[4], minimum_texel;
    /* On a restored pixel mismatch only: same scratch triangle without a
     * texture, first without Z then with LESS/D16. Never admits hardware. */
    unsigned diagnostic_count;
    struct { int error; uint32_t color, copy, depth; } diagnostic[2];
    bool sweep_ran;
    unsigned sweep_count;
    int sweep_error;
    uint32_t sweep_working;
    struct savage3d_sweep_result sweep[SAVAGE3D_SWEEP_CASES];
};
/* Linear offsets are absolute VRAM bytes; aperture offsets are alias-local.
 * Only the owner creates these callbacks/mappings. No client sees them. */
struct savage3d_memory {
    void *ctx;
    uint32_t (*read)(void *, bool aperture, uint32_t, unsigned);
    void (*write)(void *, bool aperture, uint32_t, uint32_t, unsigned);
    int (*enter)(void *, uint32_t);
    void (*leave)(void *);
};
enum savage3d_probe_work_kind {
    SAVAGE3D_PROBE_NONE, SAVAGE3D_PROBE_REFERENCE, SAVAGE3D_PROBE_READ,
    SAVAGE3D_PROBE_COMPARE
};
/* Private, single background worker. Persistent cursors survive every yield;
 * a new scene resets only its scalar job and comparison hashes. */
struct savage3d_probe_work {
    enum savage3d_probe_work_kind kind;
    bool active;
    struct render3d_job scalar;
    unsigned resource, row, column;
    uint32_t hardware_hash, reference_hash;
    uint32_t levels[2][8];
};
struct savage3d_device {
    /* Qualification phase wall time: scalar, upload/guards, engine, read,
     * compare, and (fx-t30 review F1) the wait for engine ownership before
     * a window (probe_enter's -EBUSY retries and their yields), which is
     * never engine time. Owner records scheduler time separately. */
    uint64_t probe_cost[6];
    /* Last reference cursor: phase, triangle, row, column. A timed-out
     * reference has not compared pixels; retain its progress separately. */
    uint32_t probe_reference[4];
    struct savage3d_probe_work probe_work;
    struct savage2d *engine;
    struct savage3d_memory memory;
    /* fx-anim3d round 2, optional (memory.ctx): `bytes` of the linear heap
     * at the absolute VRAM offset written as one block through the owner's
     * kernel-only write-combined alias of the heap and drained before it
     * returns (Linux v6.1 savage_driver_firstopen maps the frame buffer
     * _DRM_WRITE_COMBINING for exactly these client uploads). -EOPNOTSUPP
     * without such an alias: the caller stores word by word. */
    int (*write_block)(void *, uint32_t, const void *, uint32_t);
    /* Optional, between bounded windows of an entered job (memory.ctx):
     * releases only the presenter mutex and yields; the claim is kept. */
    void (*job_yield)(void *);
    /* fx-q3disp, optional: the same release, sleeping one scheduler tick
     * (engine->stream_sleep). Returns 0 when it slept. */
    int (*job_sleep)(void *);
    /* fx-gq3, optional: the same release, the line logged and flush_ms
     * scheduler ticks slept (engine->stream_notice). */
    void (*job_notice)(void *, const char *, unsigned);
    struct render3d_extent heap;
    uint32_t generation;
    uint32_t texture_bytes;
    bool qualified, probing, locked, lost;
    /* fx-savagefam: admitted as X.Org admits DRI (savage3d_owner.c
     * family_admission), without the SuperSavage's native probe: the Mesa
     * path only (docs/design/savage-family-3d.md section 3). */
    bool upstream;
    /* The saved state and reset hook outlive submit's stack. Only the
     * display worker resumes this retained drawing claim. */
    struct savage3d_saved_state mesa_saved;
    bool mesa_active, mesa_parked;
    /* fx-q3mesa3: now_us of the last accepted stream submission; the
     * periodic poll keeps a drained claim for SAVAGE3D_MESA_HOLD_US. */
    uint64_t mesa_queued_us;
    void (*mesa_park)(void *);
    int (*mesa_resume)(void *,uint32_t);
    /* fx-agpport Part B: the ring ticket of the last queued presentation
     * copy (0: none). The next presentation waits for this ticket alone,
     * as Mesa 7.11.2 savageSwapBuffers waits for lastSwap
     * (savageioctl.c:460-461): one frame in flight, never a drain. */
    uint64_t present_ticket;
    /* fx-q3scanout: the presentation ticket before the last fenced scanout
     * batch (the swap of the frame before; savage3d_mesa_publish waits for
     * it alone), and the counters of the records: swaps whose destination
     * was the scanout, presentations without a copy, scanout -> private
     * front copies. */
    uint64_t present_previous;
    uint64_t scanout_swaps, publishes, front_captures;
    /* fx-q3scanout: a batch that writes the whole visible scanout was named
     * (drm_visible raised) or the CPU wrote the scanout inside the claim; the
     * owner's park/leave tells the lease's software pointer once
     * (render3d.h fbdev_render3d_scanout_written) and clears it. */
    bool scanout_written;
    /* fx-agpport Part B switch (display3d.cfg present_overlap=1), set by the
     * owner at each Mesa open. Off: the synchronous presentation of before. */
    bool present_overlap;
    bool diagnosing; /* Auxiliary draws cannot qualify the original minimum. */
    bool fullsize_qualified, fullsize_testing, perspective_qualified;
    bool depth24_qualified, depth24_testing, color565_qualified, color565_testing;
    uint32_t sample_delta_q16, filter_fraction_bits, precision_samples;
    uint32_t measured_filter_levels[2];
    /* fx-t31 review: hardware sampling profile drawn after the precision
     * gate (never a decision input): row 0 red at profile_x for the
     * perspective ramp (kind 0), the same ramp affine (1), a trilinear
     * texture whose level l is red 16*l+8 at sixteen repeats (2: the
     * chip's LOD and its bias unit), and a two-texel 0/255 column pattern
     * magnified sixteen times (3: the texel-centre convention). */
    struct savage3d_precision_profile profile;
    int32_t precision_error;
    uint32_t precision_phase;
    /* fx-t34: oracle work of the precision gate (savage3d_precision.h
     * precision_expired steps): total (saturating), the largest single
     * pixel, and whether a pixel or phase hit its step bound. */
    uint32_t precision_steps, precision_pixel_steps;
    bool precision_capped;
    uint32_t mode_width, mode_height;
    uint32_t sample_count, reference_checksum, hardware_checksum;
    uint32_t max_channel_error, max_depth_error;
    int32_t depth24_shift[2]; /* fx-t34: D24 change to the 1/8-pixel sample point, min/max */
    uint64_t fullsize_us;
    uint32_t commands[SAVAGE3D_BATCH_WORDS+SAVAGE3D_RECORD_EXTRA];
    /* fx-glperf2: native render3d jobs on the retained ring (switch
     * present_overlap=1, docs/design/savage-async-submission.md). recording:
     * packet() appends to commands[record_count] instead of sending.
     * native_ring: the retained claim (mesa_active) was taken by native jobs
     * and is retired by the render3d maintenance hook. Trial evidence:
     * batches queued, drains for CPU access, deferred copies executed on
     * demand, scanout read-backs. */
    bool recording, native_ring;
    unsigned record_count;
    uint64_t native_batches, native_drains, materialized, captures;
    struct render3d_service *consumer;
    void (*lost_notify)(void *);
    uint64_t packets, triangles, copies, scanouts;
    uint64_t window_copies; /* fx-glwindow: clip-box copies of windowed swaps */
    /* Trial evidence: on-demand downloads and CPU target uploads (pixels),
     * uploads skipped because the job initialized the whole attachment. */
    uint64_t downloads, download_pixels, uploads, upload_pixels, upload_skips;
    /* fx-q3-savage: runtime transfer slices that reached the bound and were
     * resumed by a later slice (back-pressure, not a failure). */
    uint64_t transfer_slices;
    /* fx-anim3d round 2: Mesa texture bytes written through the
     * write-combined heap alias (savage3d_device.write_block), and word by word. */
    uint64_t texture_wc_bytes, texture_uc_bytes;
    /* fx-hllight: GPU-ordered texture copies queued (texture_stage.h). */
    uint64_t staged_copies;
    uint64_t slice_started, readback_until;
    /* fx-savprobe: completed qualification CPU windows (at most 128 reads
     * or writes) whose wall time reached 1 ms, and the longest of them;
     * evidence, not a refusal (savage3d.c cpu_window). */
    uint32_t late_windows;
    uint64_t late_window_us;
    bool window_refused;   /* fx-savprobe3: a CPU window refused at SAVAGE3D_PROBE_PHASE_US (time the probe did not run) */
    uint32_t failed_phase, expected, actual, guard_offset;
    /* fx-t30: the sampled pixel a full-size/attachment comparison refused
     * (T23 img30: 15:0, a centre exactly on the hypotenuse of triangle 0). */
    uint32_t fail_x, fail_y;
    bool fail_valid; /* set by a comparison refusal only */
    /* fx-savage3d: a clean pre-command refusal names its reason (with
     * expected/actual). */
    const char *refusal;
    /* fx-savage3d2: SAVAGE3D_DIRTY_* of the current job. refused: a
     * contained qualification failure (3D refused for this boot, the 2D
     * engine and the claims kept); contained: the last loss or refusal
     * left the shared engine idle and restored. */
    uint32_t dirty;
    bool refused, contained;
    /* fx-t26 (lead decision 2026-11-06): the gate in which a 3D command
     * never completed (hang_gate, its mode size), and whether that gate was
     * optional with the CR66 reset proving the engine idle and every
     * borrowed register restored (optional_hang: the qualified minimum is
     * kept, the optional gates stop for this boot). job_saved points at the
     * running job's saved registers for the 2D owner's reset hook. */
    bool optional_hang;
    /* fx-t29 (lead decision on review item 6): an optional gate hung and
     * the reset met only X.Org SavageGEReset's test (savage2d's 3D-only
     * containment). The minimum is kept pending the 2D recovery: once
     * the re-initialised engine proves strict idle and passes its BCI
     * self-test, the registers the job borrowed (pending_tile/power) are
     * given back, the claims released and the minimum probe re-run; only
     * a failing minimum turns 3D off for the boot. */
    bool ge_pending, pending_valid;
    uint32_t pending_tile, pending_power;
    const char *hang_gate;
    uint32_t hang_width, hang_height;
    const void *job_saved;
    /* fx-t29 trial evidence: the first 3D stream of this qualification that
     * needed more than one window, timed out or hung (gate named), and the
     * window count of the last list. */
    struct savage_stream_record stream_evidence;
    const char *stream_gate;
    bool stream_final; /* fx-t30: the kept record is a failed stream */
    uint32_t stream_width, stream_height, stream_noted_windows;
    unsigned stream_windows;
    struct savage3d_evidence evidence;
    unsigned minimum_round;
    /* Nonzero only inside the contained, bounded boot diagnostic. */
    unsigned sweep_active;
    uint32_t sweep_options;
    /* Private qualification callbacks: called only outside engine ownership. */
    void *probe_ctx;
    int (*probe_checkpoint)(void *);
    void (*probe_phase)(void *, const char *, unsigned, bool, int);
    /* Begin/end one bounded, progressing window, outside engine ownership.
     * CPU time extends wall time; hardware windows retain their watchdogs. */
    int (*probe_slice)(void *, enum savage3d_probe_work_kind, bool);
    bool probe_transfers;
    int (*reserve)(void *);
    void (*unreserve)(void *);
    void (*detach_owner)(void *);
};
int savage3d_mode_heap(const struct savage2d *, const struct fb_device *, uint32_t,
                       struct render3d_extent *, uint32_t *required);
/* fx-savagefam: the same off-screen extent for a chip the X.Org DDX runs DRI
 * on other than the SuperSavage; required = three tiled planes at the mode
 * (SavageCheckAvailableRamFor3D), their guards and the minimum texture pool. */
int savage3d_family_heap(const struct savage2d *, const struct fb_device *, uint32_t,
                         struct render3d_extent *, uint32_t *);
/* Source-complete positive qualification, entered only after claims and a
 * fresh durable operation marker. All scratch is inside device.heap. */
int savage3d_probe(struct savage3d_device *);
int savage3d_color565_probe(struct savage3d_device *, struct render3d_service *);
int savage3d_depth24_probe(struct savage3d_device *, struct render3d_service *);
int savage3d_fullsize_probe(struct savage3d_device *, struct render3d_service *);
void savage3d_bind_vfs(struct vfs *);
void savage3d_boot_diagnostic(struct savage2d *, const struct fb_device *);
void savage3d_desktop_presented(uint32_t);
/* fx-kmod K2: s3savage_driver.qualification_report (display_driver.h): the
 * background qualification as bounded copies; called under the binding's
 * entry, never by name from built-in code. */
struct display_3d_report;
void savage3d_qualification_report(struct display_3d_report *);
int savage3d_owner_stop(struct savage2d *);
/* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 2): the attempt
 * ENDs (AGP heap, shadow page) a Mesa client's clean close owed while it ran
 * inside the accelerator stop (fbdev presenter held), written here: the 2D
 * activation's attempt_retire (shutdown=false) and the power settle
 * (shutdown=true), no presenter. 0, or -EBUSY when the store was busy. */
struct vfs;
int savage3d_attempt_owed(struct vfs *, bool shutdown);
int savage3d_owner_prepare(uint32_t);
int savage3d_owner_attach(struct render3d_service *, const struct render3d_host *, uint32_t);
bool savage3d_owner_admission_pending(uint32_t);   /* fx-glqual: read-only, render3d_backend.admission_pending */
/* fx-t29: give back a ge_pending job's borrowed MM48C40/MM48C24 once the
 * 2D owner proved the whole engine idle again; caller entered (locked). */
int savage3d_pending_restore(struct savage3d_device *);
#endif
