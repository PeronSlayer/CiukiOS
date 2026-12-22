/* SPDX-License-Identifier: MIT
 * Private owner interface. All offsets are inside one process's reserved
 * heap. The outer transport authenticates the display lease for every call. */
#ifndef CIUKI_MESA_DRM_H
#define CIUKI_MESA_DRM_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
struct mesa_drm;
struct mesa_drm_host {
    void *ctx;
    void *(*alloc)(void *,size_t);
    void (*free)(void *,void *);
    int (*submit)(void *,const uint32_t *,unsigned);
    /* Both absent: explicitly synchronous adapter. Both present: submit
     * posts PIO; tail identifies it and wait proves an ordered prefix. */
    uint64_t (*tail)(void *);
    int (*wait)(void *,uint64_t);
    /* fx-q3cpu round 4, optional: a faked-DMA flush that the same ioctl
     * continues (Linux savage_dma_alloc's flush of a full faked buffer):
     * the words without a fence; the ioctl's last flush goes to submit,
     * whose fence covers them. Absent: every flush goes to submit. */
    int (*submit_more)(void *,const uint32_t *,unsigned);
    /* fx-anim3d round 2, optional: the command buffer being verified will
     * make the engine read [at, at + bytes) of the client's card texture
     * heap (an enabled texture unit's whole footprint, texture_valid). A
     * client whose texture heap is zeroed lazily (savage3d_owner.c
     * mesa_open, as Linux TTM clears a buffer at its first use) zeroes the
     * pages of that range it has not written yet before the words reach
     * the engine. 0, or an error that refuses the command. */
    int (*use)(void *,uint32_t,uint32_t);
    /* fx-anim3d round 3 (lead decision 2026-11-22 11:32 item 2), optional:
     * the command buffer being verified will make the engine touch the
     * pixels [x1,x2) x [y1,y2) of the client's plane (CIUKI_DRM_FRONT, BACK
     * or DEPTH): a draw (its vertices' bounds inside the clip rectangle
     * being emitted, the colour target and, with zBufEn, the depth plane),
     * a CLEAR or a SWAP (their boxes). covered: every byte of the tiles
     * wholly inside the box is written by the command itself (a CLEAR with
     * the full write mask, a SWAP's front destination), so those need no
     * zeroing. Every client's planes are zeroed lazily, page by page at
     * their first use (savage3d_owner.c mesa_plane_use, as Linux TTM clears
     * a buffer object when it is allocated). 0, or an error that refuses
     * the command. */
    int (*plane)(void *,unsigned,int32_t,int32_t,int32_t,int32_t,int);
};
/* The faked-DMA buffer of Linux savage_bci.c (SAVAGE_FAKE_DMA_SIZE bytes:
 * four pages of SAVAGE_DMA_PAGE_SIZE dwords). */
#define MESA_DRM_DMA_WORDS 4096u
struct mesa_drm_config {
    uint32_t chipset,width,height,color_bits,depth_bits;
    uint32_t heap_first,heap_bytes;
    uint32_t front,back,depth,color_pitch,depth_pitch,texture,texture_bytes;
    /* fx-agpport: the client's AGP texture heap (GPU address in the AGP
     * aperture and size); zero bytes without AGP. As Savage DRM's
     * agp_textures map (savage_bci.c savage_do_init_bci). */
    uint32_t agp_texture,agp_texture_bytes;
};
/* fx-q3perf4: vertex_checks/target_checks count the CiukiOS per-vertex and
 * per-target validations (each unique vertex and layout once per command
 * buffer; targets once per state change). */
/* fx-q3cpu round 3: copied_bytes is the single copy of the command
 * buffers (stage_copy), recopied_bytes what upstream copied again because a
 * buffer was not where its own allocation landed (0 by construction),
 * flushes the fake-DMA flushes handed to host.submit. */
/* fx-q3cpu round 4: fences counts the flushes handed to submit (one per
 * ioctl that emitted words; flushes - fences went to submit_more), partial
 * the refused command buffers whose emitted prefix reached the engine (as
 * Linux; the client goes on). draws counts vertex-buffer draws as upstream
 * dispatches them, once per clip rectangle. */
/* fx-q3cpu2: bounds counts the draws whose pixel bounds were computed for
 * host.plane or a front-plane hook, bounds_skipped the draws that needed
 * none (mesa_drm_set_plane_pending). */
/* Round 2: vertex_bytes is the vertex data the command buffers named,
 * vertex_skipped the leading part of it that was not copied because no
 * draw of its command buffer named it (stage_copy). */
/* fx-q3net2: host_buffers, flushes (and control starts) that took the
 * host's faked-DMA buffer (mesa_drm_set_dma_buffer). */
struct mesa_drm_stats { uint64_t submissions,words,draws,rejected,vertex_checks,target_checks,copied_bytes,recopied_bytes,flushes,fences,partial,bounds,bounds_skipped,vertex_bytes,vertex_skipped,host_buffers; };
/* fx-gtamenu (directive item 4: per texture, its format, size, levels,
 * upload path and result): the texture units the verifier saw on draws
 * since the last mesa_drm_take_textures. checks: texture-state validations
 * (targets_valid, once per command buffer and STATE command that draws);
 * none: of those, the ones with no unit enabled (Mesa clears a unit's
 * enable when GL_TEXTURE_2D is off); unit[n]: the ones with unit n enabled;
 * refused: the ones the texture checks refused. kinds: up to
 * MESA_DRM_TEX_KINDS distinct enabled units by the hardware's own view:
 * TexDescr format (Savage4 series: Mesa 7.11.2 savage_3d_reg.h TFT_*, 0
 * S3TC4Bit (DXT1), 3 ARGB8888, 4 ARGB1555, 5 ARGB4444, 6 RGB565, 8 S3TC4A4Bit
 * (DXT3), 9 S3TC4CA4Bit (DXT5), 12 L8, 14 I8, 15 A8; Savage3D series:
 * savage_3d_reg.h TFT_S3D_*), log2 width and height, levels and heap (0
 * card, 1 AGP: the texAddr location bits); other: validations whose kind
 * found no free slot. Numbers only, no texel or address. */
#define MESA_DRM_TEX_KINDS 8u
struct mesa_drm_tex_kind { uint8_t unit,format,wlog,hlog,levels,heap; uint32_t count; };
struct mesa_drm_textures { uint32_t checks,none,unit[2],refused,other; struct mesa_drm_tex_kind kinds[MESA_DRM_TEX_KINDS]; };
/* fx-q3scanout (owner decision 2026-12-04; docs/validation/fx-q3scanout.md):
 * the front-plane hooks of a host (mesa_drm_set_front), kept out of
 * mesa_drm_host so its positional initializers stay valid. Both are called
 * with the host's ctx; without them nothing changes. */
struct mesa_drm_front_hooks {
    /* The command buffer being verified writes the front plane with the 2D
     * engine: a SAVAGE_CMD_SWAP (kind 2: its one box is the whole drawable;
     * 1: any other boxes) or a SAVAGE_CMD_CLEAR with SAVAGE_FRONT (kind 0),
     * called before any of its words is emitted. Kind 3 only tells the host
     * that a draw renders into the private front plane with the 3D engine
     * (the scanout is not named). The host of an exclusive
     * full-screen client may answer a whole swap by naming the scanout as
     * the front plane (mesa_drm_front_target), as upstream's swap writes the
     * screen (Linux v6.1.100 savage_state.c savage_dispatch_swap,
     * BCI_CMD_DEST_GBD); it proves the scanout again at every later call and
     * may name the private plane again. 0, or an error that refuses the
     * command. */
    int (*front2d)(void *,int kind);
    /* Required once front2d named the scanout: a
     * draw is about to render into the front plane with the 3D engine, which
     * needs a tiled destination (xf86-video-savage 2.3.9 savage_driver.c
     * "Direct Rendering requires a tiled framebuffer"); the scanout is
     * linear. The words upstream emitted so far have been handed to submit.
     * The host copies the scanout into the private front plane, names it
     * again (mesa_drm_front_target(m,0,0)) and keeps it for this client. 0,
     * or an error that refuses the command. */
    int (*front_leave)(void *);
};
struct mesa_drm *mesa_drm_create(const struct mesa_drm_host *,const struct mesa_drm_config *);
void mesa_drm_destroy(struct mesa_drm *);
/* Last physical reader ticket for a checked byte range of either texture
 * heap (4 KiB conservative granularity). Zero means no outstanding proof
 * is needed. A failed transport or an unfinished verifier refuses it. */
int mesa_drm_texture_ticket(struct mesa_drm *,bool,uint32_t,uint32_t,uint64_t *);
/* fx-hllight: the owner queued a 2D copy that writes this byte range of a
 * texture heap when the engine passes `ticket` (a GPU-ordered upload,
 * texture_stage.h). The range's pages age to at least that ticket, so a
 * later upload or CPU write of them is ordered after the copy, as after a
 * verified reader. 0, -EINVAL (bad range, no ticket, synchronous host) or
 * -EIO (failed transport). */
int mesa_drm_texture_written(struct mesa_drm *,bool,uint32_t,uint32_t,uint64_t);
/* fx-q3scanout: the front plane SAVAGE_CMD_SWAP and SAVAGE_CMD_CLEAR write
 * (drm_savage_private_t front_offset/front_bd, which upstream takes from the
 * DDX: savage_bci.c savage_do_init_bci). bd != 0: the scanout at `offset`
 * with the linear bitmap descriptor `bd` (the owner's presentation copy's
 * destination words). bd == 0: the client's private front plane again
 * (config.front, its tiled descriptor). Data only: no upstream code path
 * changes. The 3D destination (DESTCTRL, targets_valid) and the client's
 * layout never change. */
void mesa_drm_front_target(struct mesa_drm *,uint32_t offset,uint32_t bd);
void mesa_drm_set_front(struct mesa_drm *,const struct mesa_drm_front_hooks *);
bool mesa_drm_front_scanout(const struct mesa_drm *);
/* Private UAPI command argument after the outer transport has copied it and
 * replaced all client pointers with checked kernel buffers. */
int mesa_drm_ioctl(struct mesa_drm *,unsigned,void *,size_t);
int mesa_drm_start(struct mesa_drm *);
int mesa_drm_wire_control(struct mesa_drm *,unsigned,unsigned,void *,uint32_t,uint32_t *);
/* fx-q3cpu round 3: CIUKI_DRM_CONTROL_REF. For DRM_SAVAGE_BCI_CMDBUF the
 * record's ranges are read through read(ctx,dst,address,bytes), once each
 * (0 or an error); the other commands take a NULL record. */
struct ciuki_drm_cmdbuf_ref;
int mesa_drm_wire_control_ref(struct mesa_drm *,unsigned,unsigned,const struct ciuki_drm_cmdbuf_ref *,
    int (*)(void *,void *,uintptr_t,uint32_t),void *,uint32_t *);
void mesa_drm_get_stats(const struct mesa_drm *,struct mesa_drm_stats *);
/* fx-gtamenu: copy the texture record and start a new one. */
void mesa_drm_take_textures(struct mesa_drm *,struct mesa_drm_textures *);
/* fx-hlstep (diagnostic only, driver rule 1): what refused the last control.
 * Mesa's savage driver ends the program on a refused command buffer
 * (savageioctl.c savageFlushCmdBufLocked: "cmdbuf ioctl returned", exit),
 * and Linux names the refusing check in the kernel log (DRM_ERROR); this is
 * that text. One record per refused control, the first check that refused:
 * - site/line: the function, upstream's (third_party/linux-savage-drm:
 *   its DRM_ERROR, line = the line in that file) or the port's own check
 *   (mesa_drm.c, line 0);
 * - text: upstream's DRM_ERROR text, or the port's offending values;
 * - at/header: the command being dispatched (index in 64-bit units and the
 *   two words of its drm_savage_cmd_header_t: cmd, prim or global, skip or
 *   count, count or start, start), at = UINT32_MAX before upstream's walk;
 * - size, vb_size, vb_stride, nbox, prefix: the buffer (64-bit command
 *   units, vertex bytes, stride in dwords, boxes, the skipped vertex prefix);
 * - words: what the control handed to the engine before the refusal.
 * count is the number of refused controls so far; 0 = none yet. */
struct mesa_drm_refusal {
    uint64_t count;
    int error;
    unsigned command,line;
    const char *site;
    char text[120];
    uint32_t at,header[2];
    uint32_t size,vb_size,vb_stride,nbox,prefix,words;
};
void mesa_drm_get_refusal(const struct mesa_drm *,struct mesa_drm_refusal *);
/* fx-q3cpu2, optional companion of host.plane (a call of its own, so the
 * positional host tables of the tests and of the owner stay as they are):
 * pending(ctx, plane) is nonzero while a host.plane call naming that plane
 * (CIUKI_DRM_FRONT, BACK or DEPTH) could still do something, i.e. while a
 * page of it waits for its first use. Zero for every plane a draw touches
 * (its colour target and, with zBufEn, the depth plane): the host.plane
 * calls would return 0 without an effect, so the verifier does not compute
 * the draw's pixel bounds for them (two float conversions per index of
 * every draw; once the planes have been used, which a game's first frames
 * do, nothing reads the result). Not set: host.plane is asked for every
 * draw, as before. */
void mesa_drm_set_plane_pending(struct mesa_drm *,int (*pending)(void *,unsigned));
/* fx-q3net2, optional (kept out of mesa_drm_host so its positional
 * initializers stay valid): the buffer (MESA_DRM_DMA_WORDS words) upstream
 * writes its next faked-DMA words into, or NULL for the verifier's own.
 * Asked with no word in the faked buffer: when a control starts and after
 * every flush handed to submit/submit_more. A buffer the host keeps after a
 * flush (lent to its queue, submitq.h drm_submitq_lend) is never returned
 * again before every word of it was handed to the engine, so the words the
 * engine reads are those the verifier wrote. */
void mesa_drm_set_dma_buffer(struct mesa_drm *,uint32_t *(*buffer)(void *));

/* Private diagnostic observer: only successful, fully staged/verified buffers.
 * The callback must consume borrowed bytes before returning. */
typedef void (*mesa_drm_capture_fn)(void *,const uint32_t [4],const void *,const void *,const void *,bool);
void mesa_drm_set_capture(struct mesa_drm *,mesa_drm_capture_fn,void *);
#endif
