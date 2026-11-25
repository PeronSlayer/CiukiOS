/* SPDX-License-Identifier: GPL-2.0-only
 * fx-nv30 round 4: the verified-submission service of the nouveau module
 * (vpush.c), called from the listed changes 1 and 2 of
 * third_party/linux-nouveau-6.1.100/PATCHES.md (nouveau_gem.c
 * nouveau_gem_ioctl_pushbuf, nouveau_abi16.c nouveau_abi16_chan_fini;
 * docs/design/f7-family-nvidia-nv30.md section 16.4).
 *
 * ciuki_nv61_vpush_verify runs after the buffer list is validated and the
 * relocations are applied: it copies every pushed range into kernel-owned
 * memory (a pinned buffer object in the domain of the channel's push buffer,
 * which no client holds a handle to and so can never map), verifies the
 * copies with the CiukiOS verifier (verify.c) against the channel's shadow
 * state, executing the verified prefix when the verifier must read GPU
 * memory (the sync service, gpu-platform-complete.md amendment 10), and
 * returns 0 with *out set, or a refusal (-EINVAL/-EACCES, recorded).
 * ciuki_nv61_vpush_addr gives the GPU address the kernel CALLs for range i
 * (the part of its copy not yet executed; a RET stub when a sync already ran
 * all of it; `upstream` is the address upstream would CALL, unused).
 * ciuki_nv61_vpush_end fences the copies with the submission's fence (or
 * releases them at once when there is none: nothing was queued after the
 * last sync, which waited for idle) and frees the record.
 * ciuki_nv61_vpush_chan_fini releases a channel's verifier state; the
 * channel is idle. ciuki_nv61_vpush_object_fini forgets one object freed by
 * GPUOBJ_FREE (the channel is idle) and poisons the shadow registers naming
 * it (verify.h nv61_vfy_remove).
 *
 * Round 5 (listed change 4, nouveau_usif.c): libdrm_nouveau 2.4.110 creates
 * engine objects on an abi16 channel through the NVIF ioctl before it tries
 * GROBJ_ALLOC (abi16.c abi16_object: "try NVIF, if supported, before
 * calling func"), which nouveau's abi16 records do not list.
 * ciuki_nv61_vpush_usif_new records such an object (the channel named by
 * the NVIF parent handle `parent`, its handle and class; `key` is usif's
 * record) once nvkm created it; ciuki_nv61_vpush_usif_del forgets it once
 * NVIF DEL destroyed it, poisoning the shadow registers naming it as
 * ciuki_nv61_vpush_object_fini does. */
#ifndef CIUKI_NV61_VPUSH_H
#define CIUKI_NV61_VPUSH_H
struct nouveau_abi16;
struct nouveau_channel;
struct nouveau_fence;
struct drm_nouveau_gem_pushbuf;
struct drm_nouveau_gem_pushbuf_push;
struct drm_nouveau_gem_pushbuf_bo;
struct ciuki_nv61_vpush;

int ciuki_nv61_vpush_verify(struct nouveau_abi16 *, struct nouveau_channel *, struct drm_nouveau_gem_pushbuf *,
                            struct drm_nouveau_gem_pushbuf_push *, struct drm_nouveau_gem_pushbuf_bo *,
                            struct ciuki_nv61_vpush **out);
u64 ciuki_nv61_vpush_addr(struct ciuki_nv61_vpush *, int range, u64 upstream);
void ciuki_nv61_vpush_end(struct ciuki_nv61_vpush **, struct nouveau_fence *);
void ciuki_nv61_vpush_chan_fini(struct nouveau_channel *);
void ciuki_nv61_vpush_object_fini(struct nouveau_channel *, u32 handle);
struct drm_file;
void ciuki_nv61_vpush_usif_new(struct drm_file *, u64 parent, u32 handle, s32 oclass, void *key);
void ciuki_nv61_vpush_usif_del(struct drm_file *, void *key);
#endif
