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
struct mesa_drm_stats { uint64_t submissions,words,draws,rejected,vertex_checks,target_checks,copied_bytes,recopied_bytes,flushes,fences,partial; };
struct mesa_drm *mesa_drm_create(const struct mesa_drm_host *,const struct mesa_drm_config *);
void mesa_drm_destroy(struct mesa_drm *);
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

/* Private diagnostic observer: only successful, fully staged/verified buffers.
 * The callback must consume borrowed bytes before returning. */
typedef void (*mesa_drm_capture_fn)(void *,const uint32_t [4],const void *,const void *,const void *,bool);
void mesa_drm_set_capture(struct mesa_drm *,mesa_drm_capture_fn,void *);
#endif
