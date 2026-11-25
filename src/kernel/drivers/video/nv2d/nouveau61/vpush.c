/* SPDX-License-Identifier: GPL-2.0-only
 * fx-nv30 round 4: verified submissions for the nouveau module
 * (ciuki_nv61_vpush.h; docs/design/f7-family-nvidia-nv30.md sections 15.1
 * and 16.4; fx-gpuplat decision D5; fx-nv30 round 4 lead decisions 2, 3
 * and 8).
 *
 * Upstream nouveau_gem_ioctl_pushbuf CALLs the client's own push buffer
 * (nouveau_gem.c:851-855); listed change 1 makes it CALL the copies made
 * here instead. Per channel the verifier keeps its shadow (verify.h), created
 * at the first submission and released by listed change 2 with the abi16
 * channel. The channel's objects are read from nouveau's own abi16 records
 * at every submission (nouveau_abi16.h: the VRAM/GART DMA objects of
 * nouveau_channel_init, the GROBJ_ALLOC objects and NOTIFIEROBJ_ALLOC DMA
 * objects on abi16_chan->notifiers), so an object created any other way (the
 * NVIF ioctl) is unknown to the verifier and its bind is refused.
 *
 * The copies live in a nouveau buffer object of the kernel's own client
 * (nouveau_bo_new on drm->client, as the channel push buffers and fence
 * pages are): no GEM handle names it, so no client can map it; it is placed
 * in the domain of the channel's push buffer, which the channel's push DMA
 * object covers (nouveau_chan.c:188-235), pinned and mapped while the
 * submission runs, fenced with the submission's fence afterwards (TTM keeps
 * it until the fence signals) and kept as the channel's spare when idle.
 *
 * Sync (verify.h nv61_vfy_reader.sync; gpu-platform-complete.md amendment
 * 10): before the verifier reads GPU memory written earlier in the same
 * submission, the verified words before (range, word) are queued (CALLs of
 * the copies; a partial range ends at a RET written into the copy over the
 * header at `word`, restored after the wait), fenced, waited for, and the
 * graphics engine is waited idle (PGRAPH_STATUS, NV04_PGRAPH_STATUS
 * 0x400700, as nvkm's gr/nv04.c nv04_gr_idle polls it). Since round 7 the
 * wait and the idle poll are the layer's sync service (linuxdrm_vsync,
 * gpu-platform-complete.md 14.2): its bounded uninterruptible fence wait
 * and its hung-wait quarantine.
 *
 * Fragment programs (lead decision 3; design section 16.5): the verifier
 * hands every 16 bytes its scan read to own_append, so the copy in the
 * channel's program area (struct vchan own: pinned for the channel's life,
 * since a primitive can continue in the next submission) is exactly what
 * was checked. At own_end
 * the kernel writes FP_ACTIVE_PROGRAM (copy address | the DMA_TEXTURE0/1
 * selector that names the channel's whole DMA object of the copy's domain)
 * on the draw's 3D subchannel into the two words before the burst header:
 * the sync of that burst has already executed them, and every range copy
 * starts with two spare words for a burst at its first word. The burst is
 * then CALLed from that method, so the GPU fetches the kernel's program,
 * never the client's memory, which the client's CPU (GART) or another of its
 * channels could rewrite between the scan and the fetch (section 15.1
 * limit 1). The sync of each drawing burst waits until the GPU is idle
 * before the scan, so every earlier program copy has been fetched: one
 * program area, as large as the scan's bound, serves every draw.
 *
 * Index data (round 5; round-4 lead decision 3, its second half; design
 * section 17.1): the channel's index area (struct vchan idx: pinned and
 * mapped for the channel's life, created at the channel's first IDXBUF
 * method) is where the GPU fetches every VB_INDEX_BATCH. The verifier
 * rewrites, in the kernel's copy of the stream, the client's IDXBUF_OFFSET
 * to the area's address and its IDXBUF_FORMAT DMA bit to the DMA_VTXBUF slot
 * that names the channel's whole object of the area's domain, copies the
 * indices each batch reads, exactly as its scan read them, into the area,
 * and rewrites the batch's START to the copy. The area is as large as one
 * burst of upstream batches can read (nv30_vbo.c:495-509: 2047 words of 256
 * indices, 4 bytes each); every burst with an index batch is preceded by a
 * sync that waited for the GPU to be idle, so each burst fills it from its
 * start. Its address never changes while the channel lives, because the
 * GPU's IDXBUF_OFFSET names it between submissions and a primitive can
 * continue in the next one. */
#include "nouveau_drv.h"
#include "nouveau_dma.h"
#include "nouveau_fence.h"
#include "nouveau_abi16.h"
#include "nouveau_chan.h"
#include "nouveau_bo.h"
#include "nouveau_gem.h"
#include <nvif/push206e.h>
#include "verify.h"
#include "ciuki_nv61_vpush.h"
#include "port.h"
#include <linuxdrm.h>          /* round 7: the layer's sync service (linuxdrm_vsync) */

#define VCHANS 32                      /* PFIFO channels of NV40 (fifo/nv40.c) */
#define PREAMBLE 2u                    /* spare words before each range copy */
#define FP_AREA (4096u * 32u)          /* the scan's bound: 4096 instructions, each with a constant */
#define IDX_AREA (2u << 20)            /* >= 2047 * 256 * 4 bytes: one burst of upstream index batches */
#define VSYNC_TIMEOUT_MS 2000          /* bounded like nouveau_fence_wait's 15 s, shorter for a sync */
#define RET_NV25 0x00020000u           /* NV25+ RET (nouveau_gem.c:932-943 suffix0) */

struct vchan {
    struct nouveau_channel *chan;
    struct nv61_vfy *vfy;
    struct nouveau_bo *spare;          /* an idle copy object, unpinned */
    /* Round 4 review: the fragment program area, pinned and mapped for the
     * channel's life. A primitive can span submissions (libdrm flushes a
     * full push buffer between VERTEX_BEGIN_END and its STOP, nv30_push.c
     * BEGIN_NI04 -> PUSH_SPACE), and the GPU keeps fetching the program the
     * BEGIN's submission named after that submission's fence signalled, so
     * the area cannot live in a copy object recycled at that fence. It is
     * rewritten only by a later drawing burst's scan, after that burst's sync
     * waited for the GPU to be idle. */
    struct nouveau_bo *own;
    /* Round 5: the index area, pinned and mapped for the channel's life
     * (created at the first IDXBUF method; NULL before). */
    struct nouveau_bo *idx;
};

static struct vchan vchans[VCHANS];

/* Round 5 (listed change 4): engine objects created through the NVIF ioctl
 * on an abi16 channel (usif_object_new with parent_abi16), keyed by usif's
 * record; released by NVIF DEL or with their channel. */
#define VUSIFS 128
static struct vusif {
    void *key;
    struct nouveau_channel *chan;
    u32 handle;
    s32 oclass;
} vusifs[VUSIFS];
static u32 vusif_lost;                 /* records the table could not hold: their binds are refused */

struct ciuki_nv61_vpush {
    struct nouveau_drm *drm;
    struct vchan *vc;
    struct nouveau_bo *bo;             /* the copies, pinned and mapped */
    u32 *map;
    u32 nranges, stub;                 /* stub: byte offset of a RET-only range */
    u32 base[NOUVEAU_GEM_MAX_PUSH];    /* byte offset of range i's copy (after its preamble) */
    s32 count[NOUVEAU_GEM_MAX_PUSH];   /* its words */
    s32 start[NOUVEAU_GEM_MAX_PUSH];   /* first word not yet executed (-PREAMBLE..count) */
    u32 fp_len;                        /* bytes of the program copy being built in vc->own */
    u32 owned, owned_indices;
    struct drm_nouveau_gem_pushbuf_bo *bo_list;
    u32 nbuffers;
    u32 syncs;
    u32 partial_at, partial_saved;     /* the header a sync replaced with a RET */
};

static struct vchan *vchan_of(struct nouveau_channel *chan, bool create)
{
    struct vchan *free = NULL;
    for (int i = 0; i < VCHANS; i++) {
        if (vchans[i].chan == chan)
            return &vchans[i];
        if (!vchans[i].chan && !free)
            free = &vchans[i];
    }
    if (!create || !free)
        return NULL;
    free->vfy = kzalloc(sizeof(*free->vfy), GFP_KERNEL);
    if (!free->vfy)
        return NULL;
    free->chan = chan;
    nv61_vfy_init(free->vfy, chan->drm->client.device.info.chipset);
    return free;
}

static void vchan_release(struct vchan *vc)
{
    if (vc->spare)
        nouveau_bo_ref(NULL, &vc->spare);
    if (vc->own) {
        nouveau_bo_unmap(vc->own);
        nouveau_bo_unpin(vc->own);
        nouveau_bo_ref(NULL, &vc->own);
    }
    if (vc->idx) {
        nouveau_bo_unmap(vc->idx);
        nouveau_bo_unpin(vc->idx);
        nouveau_bo_ref(NULL, &vc->idx);
    }
    kfree(vc->vfy);
    memset(vc, 0, sizeof(*vc));
}

void ciuki_nv61_vpush_chan_fini(struct nouveau_channel *chan)
{
    struct vchan *vc = vchan_of(chan, false);
    if (vc)
        vchan_release(vc);
    for (int i = 0; i < VUSIFS; i++)    /* also when the channel never submitted */
        if (vusifs[i].key && vusifs[i].chan == chan)
            memset(&vusifs[i], 0, sizeof(vusifs[i]));
}

/* listed change 4 (nouveau_usif.c usif_object_new, after nvkm created the
 * object): `parent` is nvif_handle(&chan->chan->user) of the abi16 channel
 * nouveau_abi16_usif resolved (nouveau_abi16.c:418-423). Runs under the
 * client's mutex (usif_ioctl), as every abi16 ioctl and GEM_PUSHBUF do. */
void ciuki_nv61_vpush_usif_new(struct drm_file *f, u64 parent, u32 handle, s32 oclass, void *key)
{
    struct nouveau_cli *cli = nouveau_cli(f);
    struct nouveau_abi16 *abi16 = cli ? cli->abi16 : NULL;   /* nouveau_drv.h: void * */
    struct nouveau_abi16_chan *ac;
    struct nouveau_channel *chan = NULL;
    if (!abi16)
        return;
    list_for_each_entry(ac, &abi16->channels, head)
        if (ac->chan && nvif_handle(&ac->chan->user) == parent)
            chan = ac->chan;
    if (!chan)
        return;                        /* a device-level object: not a channel's */
    for (int i = 0; i < VUSIFS; i++)
        if (!vusifs[i].key) {
            vusifs[i] = (struct vusif){key, chan, handle, oclass};
            return;
        }
    vusif_lost++;
    ldrm_record("[nouveau61] NVIF object %08x class %04x on channel %d not admitted by the verifier (table full)",
                handle, (u32)oclass, chan->chid);
}

/* listed change 4 (nouveau_usif.c usif_ioctl, NVIF DEL done, before the
 * record is freed): as GPUOBJ_FREE (ciuki_nv61_vpush_object_fini). */
void ciuki_nv61_vpush_usif_del(struct drm_file *f, void *key)
{
    (void)f;
    for (int i = 0; i < VUSIFS; i++)
        if (vusifs[i].key == key) {
            struct vchan *vc = vchan_of(vusifs[i].chan, false);
            if (vc)
                nv61_vfy_remove(vc->vfy, vusifs[i].handle);
            memset(&vusifs[i], 0, sizeof(vusifs[i]));
            return;
        }
}

/* listed change 2 (nouveau_abi16_ioctl_gpuobj_free, after
 * nouveau_channel_idle): the freed object's handle leaves the shadow and
 * every shadow register naming it is poisoned, because the channel's context
 * keeps the instance PFIFO resolved, which nvkm may give to another object
 * (verify.h nv61_vfy_remove). */
void ciuki_nv61_vpush_object_fini(struct nouveau_channel *chan, u32 handle)
{
    struct vchan *vc = vchan_of(chan, false);
    if (vc)
        nv61_vfy_remove(vc->vfy, handle);
}

/* Where a validated buffer object of the submission is, from TTM's own
 * record (nouveau_bo.c nouveau_bo_move_ntfy sets nvbo->offset), never from
 * the client's presumed fields: validate_list keeps the client's
 * presumed.domain when its offset is right and any of its domain bits
 * matches (nouveau_gem.c:561-566), so VRAM|GART there names a VRAM object.
 * 0, or -EINVAL for a placement the GPU cannot reach (system memory). */
static int placement(struct nouveau_bo *nvbo, u32 *domain, u64 *offset)
{
    switch (nvbo->bo.resource->mem_type) {
    case TTM_PL_VRAM: *domain = NV61_VFY_VRAM; break;
    case TTM_PL_TT: *domain = NV61_VFY_GART; break;
    default: return -EINVAL;
    }
    *offset = nvbo->offset;
    return 0;
}

/* The verifier's view of the channel's objects, rebuilt from nouveau's
 * records: the channel's whole VRAM and GART DMA objects (nouveau_chan.c
 * nouveau_channel_init: [0, ram_user) and the GART aperture), every
 * NOTIFIEROBJ_ALLOC DMA object over its notifier memory
 * (nouveau_abi16.c:566-597), every GROBJ_ALLOC object with its class; a
 * handle that left the list is removed from the shadow. */
static int sync_objects(struct nouveau_drm *drm, struct nouveau_abi16_chan *ac, struct nv61_vfy *v)
{
    struct nouveau_channel *chan = ac->chan;
    struct nouveau_abi16_ntfy *ntfy;
    u64 gart = drm->agp.bridge ? drm->agp.size : drm->client.vmm.vmm.limit;
    int ret = 0;

    for (u32 i = 0; i < v->live.nobjects; i++) {
        bool found = false;
        list_for_each_entry(ntfy, &ac->notifiers, head)
            found |= !ntfy->node && ntfy->object.handle == v->live.objects[i].handle;
        for (int k = 0; k < VUSIFS && !found; k++)
            found = vusifs[k].key && vusifs[k].chan == chan && vusifs[k].handle == v->live.objects[i].handle;
        if (!found) {
            nv61_vfy_remove(v, v->live.objects[i].handle);
            i--;
        }
    }
    v->ndmas = 0;
    ret = nv61_vfy_add_dma(v, chan->vram.handle, NV61_VFY_VRAM, 1, 0, drm->client.device.info.ram_user - 1);
    if (!ret && gart)
        ret = nv61_vfy_add_dma(v, chan->gart.handle, NV61_VFY_GART, 1, 0, gart - 1);
    list_for_each_entry(ntfy, &ac->notifiers, head) {
        if (ret)
            break;
        if (ntfy->node) {
            u64 at = ac->ntfy->offset + ntfy->node->offset;
            ret = nv61_vfy_add_dma(v, ntfy->object.handle,
                                   ac->ntfy->bo.resource->mem_type == TTM_PL_VRAM ? NV61_VFY_VRAM : NV61_VFY_GART,
                                   0, at, at + ntfy->node->length - 1);
        } else {
            bool known = false;
            for (u32 i = 0; i < v->live.nobjects; i++)
                known |= v->live.objects[i].handle == ntfy->object.handle;
            if (!known)
                ret = nv61_vfy_add_object(v, ntfy->object.handle, (u32)ntfy->object.oclass);
        }
    }
    /* Round 5 (listed change 4): the channel's engine objects created through NVIF */
    for (int k = 0; k < VUSIFS && !ret; k++) {
        bool known = false;
        if (!vusifs[k].key || vusifs[k].chan != chan)
            continue;
        for (u32 i = 0; i < v->live.nobjects; i++)
            known |= v->live.objects[i].handle == vusifs[k].handle;
        if (!known)
            ret = nv61_vfy_add_object(v, vusifs[k].handle, (u32)vusifs[k].oclass);
    }
    return ret;
}

/* fx-nv30 round 10 (design 22.2): a kernel read of an object's contents (a
 * pushed range, index data, a fragment program) is a CPU access, so it
 * follows pre-NV50 nouveau's CPU access rule for VRAM above BAR1
 * (nouveau_bo.c:1217-1260 nouveau_ttm_fault_reserve_notify, the client
 * fault's rule): an object that does not end below `mappable` (BAR1's size,
 * nouveau_bo.c:1222) is moved below it, its placements then limited to
 * [0, mappable) as upstream leaves them. The submission is reserved and
 * validated (validate_init), so the move runs under its reservation; the
 * client's relocations were applied for the old offset, so the submission
 * answers -EAGAIN and libdrm restarts it (xf86drm.c drmIoctl's EINTR/EAGAIN
 * loop, kept bounded in sdk/gallium/libdrm.c), whose validation finds the
 * object moved and applies the relocations again (nouveau_gem.c
 * validate_list presumed offsets, nouveau_gem_pushbuf_reloc_apply). No room
 * below BAR1: -ENOMEM, the submission is refused (recorded). */
static int cpu_reachable(struct nouveau_bo *nvbo)
{
    struct ttm_resource *res = nvbo->bo.resource;
    u64 mappable = ciuki_nv61_env ? (u64)ciuki_nv61_env->cfg.bar_bytes[1] >> PAGE_SHIFT : 0;
    u64 before;
    vm_fault_t fault;
    if (!res || res->mem_type != TTM_PL_VRAM || !mappable || res->start + res->num_pages < mappable)
        return 0;
    before = res->start;
    fault = nouveau_ttm_fault_reserve_notify(&nvbo->bo);
    if (fault) {
        ldrm_record("[nouveau61] VRAM object at 0x%llx above BAR1: no room below it for a kernel read",
                    (unsigned long long)before << PAGE_SHIFT);
        return fault == VM_FAULT_NOPAGE ? -EAGAIN : -ENOMEM;
    }
    if (nvbo->bo.resource->start == before)
        return 0;
    ciuki_nv61_env->stats.cpu_moves++;
    ldrm_record("[nouveau61] VRAM object moved from 0x%llx below BAR1 for a kernel read; the submission restarts",
                (unsigned long long)before << PAGE_SHIFT);
    return -EAGAIN;
}

/* The kernel's view of GPU memory for the verifier: a byte range inside one
 * buffer of this submission, through that object's kernel mapping (VRAM
 * through the owner's aperture, GART through the bound pages). */
struct reader_ctx {
    struct ciuki_nv61_vpush *vp;
    struct nouveau_channel *chan;
    int partial;                       /* round 7: vsync_queue ended a copy with a RET */
};

static int vreader_read(void *ctx, u32 domain, u64 address, void *out, u32 bytes)
{
    struct reader_ctx *rc = ctx;
    struct ciuki_nv61_vpush *vp = rc->vp;
    for (u32 i = 0; i < vp->nbuffers; i++) {
        struct drm_nouveau_gem_pushbuf_bo *b = &vp->bo_list[i];
        struct nouveau_bo *nvbo = (void *)(unsigned long)b->user_priv;
        u32 dom;
        u64 at;
        bool iomem;
        void *virt;
        if (placement(nvbo, &dom, &at) || dom != domain || address < at || address - at > nvbo->bo.base.size ||
            bytes > nvbo->bo.base.size - (address - at))
            continue;
        if (!nvbo->kmap.virtual) {
            int ret = cpu_reachable(nvbo);   /* round 10 */
            /* A verified prefix already ran (vsync): a restart would run it
             * twice, so this submission is refused; the object stays below
             * BAR1 for the next one. */
            if (ret == -EAGAIN && vp->syncs) {
                ldrm_record("[nouveau61] pushbuf refused: an object moved below BAR1 after a verified prefix ran");
                ret = -EFAULT;
            }
            if (!ret)
                ret = ttm_bo_kmap(&nvbo->bo, 0, nvbo->bo.resource->num_pages, &nvbo->kmap);
            if (ret)
                return ret;
            nvbo->validate_mapped = true;   /* validate_fini unmaps (nouveau_gem.c:395-398) */
        }
        virt = (u8 *)ttm_kmap_obj_virtual(&nvbo->kmap, &iomem) + (address - at);
        if (iomem)
            memcpy_fromio(out, (void __iomem *)virt, bytes);
        else
            memcpy(out, virt, bytes);
        return 0;
    }
    return -EFAULT;
}

/* gpu-platform-complete.md amendment 10, the module's side: queue the
 * verified words not yet queued before (range, word). */
static int queue_prefix(struct ciuki_nv61_vpush *vp, struct nouveau_channel *chan, u32 range, u32 word)
{
    struct nvif_push *push = chan->chan.push;
    u32 calls = 0, saved = 0, at = 0;
    bool partial = false;
    int ret;

    for (u32 r = 0; r <= range && r < vp->nranges; r++)
        calls += vp->start[r] < (r < range ? vp->count[r] : (s32)word);
    if (!calls)
        return 0;
    ret = PUSH_WAIT(push, calls * 2);
    if (ret)
        return ret;
    for (u32 r = 0; r <= range && r < vp->nranges; r++) {
        s32 end = r < range ? vp->count[r] : (s32)word;
        if (vp->start[r] >= end)
            continue;
        if (end < vp->count[r]) {
            /* end the partial copy at `word` with a RET; restored after */
            at = vp->base[r] / 4 + (u32)end;
            saved = vp->map[at];
            vp->map[at] = RET_NV25;
            partial = true;
        }
        PUSH_CALL(push, vp->bo->offset + vp->base[r] + (s64)vp->start[r] * 4);
        PUSH_DATA(push, 0);
        vp->start[r] = end;
    }
    if (partial) {
        vp->partial_at = at;           /* restored by vsync after the wait */
        vp->partial_saved = saved;
    }
    return partial ? 1 : 0;
}

/* NV04_PGRAPH_STATUS (0x400700) reads 0 when every PGRAPH unit is idle
 * (nvkm/engine/gr/nv04.c nv04_gr_idle). Round 7: one poll; the layer's sync
 * service (linuxdrm_vsync) repeats it at its wait steps within its bound. */
static int vsync_idle(void *ctx)
{
    struct reader_ctx *rc = ctx;
    struct nvif_object *dev = &rc->vp->drm->client.device.object;
    if (!dev->map.ptr)
        return 0;
    return nvif_rd32(dev, 0x400700) ? -EBUSY : 0;
}

/* Round 7: queue_prefix of the layer's sync service (fx-gpuplat round 5,
 * gpu-platform-complete.md 14.2): the verified words before (range, word)
 * queued (queue_prefix above), then a fence emitted behind them on the same
 * channel. The fence is emitted even when nothing new was queued: it then
 * covers the channel's earlier work, which a read of GPU memory written by
 * an earlier submission also needs. The layer takes a reference of the
 * fence's dma_fence and drops it after the wait. */
static struct dma_fence *vsync_queue(void *ctx, uint32_t range, uint32_t word)
{
    struct reader_ctx *rc = ctx;
    struct nouveau_fence *fence = NULL;
    struct dma_fence *f;
    int partial = queue_prefix(rc->vp, rc->chan, range, word), ret;
    if (partial < 0)
        return ERR_PTR(partial);
    rc->partial = partial;
    ret = nouveau_fence_new(rc->chan, false, &fence);
    if (ret)
        return ERR_PTR(ret);
    f = dma_fence_get(&fence->base);
    nouveau_fence_unref(&fence);
    return f;
}

static int vsync(void *ctx, u32 range, u32 word)
{
    struct reader_ctx *rc = ctx;
    struct ciuki_nv61_vpush *vp = rc->vp;
    const struct linuxdrm_vsync service = {.ctx = rc, .queue_prefix = vsync_queue, .engines_idle = vsync_idle};
    int ret;

    rc->partial = 0;
    ret = linuxdrm_vsync(&service, range, word, VSYNC_TIMEOUT_MS);
    if (rc->partial)
        vp->map[vp->partial_at] = vp->partial_saved;
    vp->syncs++;
    ciuki_nv61_env->stats.verifier_syncs++;
    if (ret)
        ldrm_record("[nouveau61] verifier sync on channel %d: %d", rc->chan->chid, ret);
    return ret;
}

/* ---- fragment program copies (verify.h own_*) ---------------------------- */
static int own_begin(void *ctx)
{
    ((struct reader_ctx *)ctx)->vp->fp_len = 0;
    return 0;
}

static int own_append(void *ctx, const u32 w[4])
{
    struct ciuki_nv61_vpush *vp = ((struct reader_ctx *)ctx)->vp;
    if (vp->fp_len + 16 > FP_AREA)
        return -ENOSPC;
    memcpy((u8 *)vp->vc->own->kmap.virtual + vp->fp_len, w, 16);
    vp->fp_len += 16;
    return 0;
}

static int own_end(void *ctx, u32 range, u32 word, u32 subc, u32 dma0, u32 dma1)
{
    struct reader_ctx *rc = ctx;
    struct ciuki_nv61_vpush *vp = rc->vp;
    struct nouveau_channel *chan = rc->chan;
    struct nouveau_bo *own = vp->vc->own;
    u32 whole = own->bo.resource->mem_type == TTM_PL_VRAM ? chan->vram.handle : chan->gart.handle;
    u32 sel = dma0 == whole ? 1 : dma1 == whole ? 2 : 0, at;
    u64 address = own->offset;
    if (!sel || range >= vp->nranges || subc > 7 || !vp->fp_len)
        return -EACCES;
    if (address & 0x3f || address > 0xffffffffull)
        return -EACCES;          /* FP_ACTIVE_PROGRAM holds a 64-byte aligned 32-bit offset */
    /* The burst's sync executed every word before it (start == word); the
     * two words before the header are then spent and take the method. A
     * second program for the same burst cannot be placed. */
    at = vp->base[range] / 4 + word;
    if (vp->start[range] == (s32)word - 2 && vp->map[at - 2] == (1u << 18 | subc << 13 | 0x08e4u))
        return vp->map[at - 1] == ((u32)address | sel) ? 0 : -EACCES;
    if (vp->start[range] != (s32)word)
        return -EACCES;
    vp->map[at - 2] = 1u << 18 | subc << 13 | 0x08e4u;
    vp->map[at - 1] = (u32)address | sel;
    vp->start[range] = (s32)word - 2;
    vp->owned++;
    return 0;
}

/* ---- index copies (verify.h idx_area/rewrite/idx_copy) -------------------- */
static int copy_object(struct nouveau_drm *, struct nouveau_bo **, struct nouveau_channel *, u32,
                       struct nouveau_bo **);

static int idx_area(void *ctx, u32 *domain, u64 *address, u32 *bytes)
{
    struct reader_ctx *rc = ctx;
    struct vchan *vc = rc->vp->vc;
    if (!vc->idx && copy_object(rc->vp->drm, NULL, rc->chan, IDX_AREA, &vc->idx))
        return -ENOMEM;
    *domain = vc->idx->bo.resource->mem_type == TTM_PL_VRAM ? NV61_VFY_VRAM : NV61_VFY_GART;
    *address = vc->idx->offset;
    *bytes = IDX_AREA;
    return 0;
}

/* Word `word` of range `range` in the copy, not yet executed: a sync ran
 * only the words before the burst being checked (start <= its header). */
static int rewrite(void *ctx, u32 range, u32 word, u32 value)
{
    struct ciuki_nv61_vpush *vp = ((struct reader_ctx *)ctx)->vp;
    if (range >= vp->nranges || word >= (u32)vp->count[range] || (s32)word < vp->start[range])
        return -EACCES;
    vp->map[vp->base[range] / 4 + word] = value;
    return 0;
}

static int idx_copy(void *ctx, u32 at, const void *data, u32 bytes)
{
    struct vchan *vc = ((struct reader_ctx *)ctx)->vp->vc;
    if (!vc->idx || at > IDX_AREA || bytes > IDX_AREA - at)
        return -ENOSPC;
    memcpy((u8 *)vc->idx->kmap.virtual + at, data, bytes);
    return 0;
}

/* A copy object of `bytes` in the domain of the channel's push buffer,
 * pinned and mapped: the channel's spare when it is idle and big enough
 * (spare NULL: always a new object). */
static int copy_object(struct nouveau_drm *drm, struct nouveau_bo **spare, struct nouveau_channel *chan, u32 bytes,
                       struct nouveau_bo **out)
{
    u32 domain = chan->push.buffer->bo.resource->mem_type == TTM_PL_VRAM ? NOUVEAU_GEM_DOMAIN_VRAM
                                                                           : NOUVEAU_GEM_DOMAIN_GART;
    struct nouveau_bo *nvbo = NULL;
    int ret;

    if (spare && *spare && (*spare)->bo.base.size >= bytes &&
        dma_resv_test_signaled((*spare)->bo.base.resv, DMA_RESV_USAGE_BOOKKEEP)) {
        nvbo = *spare;
        *spare = NULL;
    } else {
        ret = nouveau_bo_new(&drm->client, max_t(u32, bytes, 16384), 0, domain, 0, 0, NULL, NULL, &nvbo);
        if (ret)
            return ret;
    }
    ret = nouveau_bo_pin(nvbo, domain, false);
    if (!ret) {
        ret = nouveau_bo_map(nvbo);
        if (ret)
            nouveau_bo_unpin(nvbo);
    }
    if (ret) {
        nouveau_bo_ref(NULL, &nvbo);
        return ret;
    }
    *out = nvbo;
    return 0;
}

int ciuki_nv61_vpush_verify(struct nouveau_abi16 *abi16, struct nouveau_channel *chan,
                            struct drm_nouveau_gem_pushbuf *req, struct drm_nouveau_gem_pushbuf_push *push,
                            struct drm_nouveau_gem_pushbuf_bo *bo, struct ciuki_nv61_vpush **out)
{
    struct nouveau_drm *drm = chan->drm;
    struct nouveau_abi16_chan *ac = NULL, *t;
    struct ciuki_nv61_vpush *vp;
    struct nv61_vfy_buffer *vb = NULL;
    struct nv61_vfy_range *vr = NULL;
    struct nv61_vfy_fault f = {0};
    struct reader_ctx rc;
    struct nv61_vfy_reader reader;
    u32 total = 0;
    int ret;

    *out = NULL;
    /* Only the NV25+ CALL path exists on the chips this module binds. */
    if (drm->client.device.info.chipset < 0x25 || chan->dma.ib_max)
        return -ENODEV;
    list_for_each_entry(t, &abi16->channels, head)
        if (t->chan == chan)
            ac = t;
    if (!ac)
        return -ENOENT;
    vp = kzalloc(sizeof(*vp), GFP_KERNEL);
    vb = kcalloc(req->nr_buffers ? req->nr_buffers : 1, sizeof(*vb), GFP_KERNEL);
    vr = kcalloc(req->nr_push, sizeof(*vr), GFP_KERNEL);
    if (!vp || !vb || !vr) {
        ret = -ENOMEM;
        goto fail;
    }
    vp->drm = drm;
    vp->nranges = req->nr_push;
    vp->bo_list = bo;
    vp->nbuffers = req->nr_buffers;
    vp->vc = vchan_of(chan, true);
    if (!vp->vc) {
        ret = -ENOMEM;
        goto fail;
    }
    ret = sync_objects(drm, ac, vp->vc->vfy);
    if (ret) {
        /* more objects than the shadow holds, or a notifier named ~0
         * (NV61_VFY_POISON; upstream refuses ~0 for GROBJ and channels) */
        ciuki_nv61_env->stats.refused_pushes++;
        ldrm_record("[nouveau61] pushbuf refused on channel %d: the channel's objects are not admitted by the "
                    "verifier (%d)", chan->chid, ret);
        goto fail;
    }
    vp->vc->vfy->suffix0 = RET_NV25;
    vp->vc->vfy->suffix1 = 0;
    for (u32 i = 0; i < req->nr_buffers; i++) {
        struct nouveau_bo *nvbo = (void *)(unsigned long)bo[i].user_priv;
        if (placement(nvbo, &vb[i].domain, &vb[i].offset)) {
            ret = -EINVAL;
            ldrm_record("[nouveau61] pushbuf refused on channel %d: buffer %u outside VRAM and GART", chan->chid, i);
            ciuki_nv61_env->stats.refused_pushes++;
            goto fail;
        }
        vb[i].size = nvbo->bo.base.size;
    }
    /* Ranges: 4-byte aligned, inside their object, at least the suffix.
     * Layout of the copy object: per range PREAMBLE spare words and the
     * copy; a RET stub. The fragment program area is the channel's (vc->own). */
    for (u32 i = 0; i < req->nr_push; i++) {
        struct nouveau_bo *nvbo = (void *)(unsigned long)bo[push[i].bo_index].user_priv;
        u64 len = push[i].length & 0x7fffffu;
        if ((push[i].offset | len) & 3 || len < 8 || push[i].offset > nvbo->bo.base.size ||
            len > nvbo->bo.base.size - push[i].offset || len > 0x7fffffu - total) {
            ret = -EINVAL;
            goto refused_shape;
        }
        total += PREAMBLE * 4;
        vp->base[i] = total;
        vp->count[i] = (s32)(len / 4);
        total += (u32)len;
    }
    vp->stub = total;
    if (!vp->vc->own && (ret = copy_object(drm, NULL, chan, FP_AREA, &vp->vc->own)))
        goto fail;
    ret = copy_object(drm, &vp->vc->spare, chan, vp->stub + 8, &vp->bo);
    if (ret)
        goto fail;
    vp->map = vp->bo->kmap.virtual;
    for (u32 i = 0; i < req->nr_push; i++) {
        struct drm_nouveau_gem_pushbuf_bo *b = &bo[push[i].bo_index];
        struct nouveau_bo *nvbo = (void *)(unsigned long)b->user_priv;
        bool iomem;
        u8 *src;
        if (!nvbo->kmap.virtual) {
            ret = cpu_reachable(nvbo);       /* round 10 */
            if (!ret)
                ret = ttm_bo_kmap(&nvbo->bo, 0, nvbo->bo.resource->num_pages, &nvbo->kmap);
            if (ret)
                goto fail;
            nvbo->validate_mapped = true;
        }
        src = (u8 *)ttm_kmap_obj_virtual(&nvbo->kmap, &iomem) + push[i].offset;
        if (iomem)
            memcpy_fromio(vp->map + vp->base[i] / 4, (void __iomem *)src, vp->count[i] * 4);
        else
            memcpy(vp->map + vp->base[i] / 4, src, vp->count[i] * 4);
        vr[i] = (struct nv61_vfy_range){vp->map + vp->base[i] / 4, vp->count[i]};
    }
    vp->map[vp->stub / 4] = RET_NV25;
    vp->map[vp->stub / 4 + 1] = 0;
    rc = (struct reader_ctx){vp, chan};
    reader = (struct nv61_vfy_reader){&rc, vreader_read, vsync, own_begin, own_append, own_end, idx_area, rewrite,
                                      idx_copy};
    u64 indices = vp->vc->vfy->stats.owned_indices;
    ret = nv61_vfy_submit(vp->vc->vfy, vb, req->nr_buffers, vr, req->nr_push, &reader, &f);
    vp->owned_indices = (u32)(vp->vc->vfy->stats.owned_indices - indices);
    if (ret == -EAGAIN && !vp->syncs)
        goto fail;                 /* round 10: moved below BAR1, libdrm restarts the submission */
    if (ret) {
        ciuki_nv61_env->stats.refused_pushes++;
        ldrm_record("[nouveau61] pushbuf refused on channel %d: range %u word %u subc %u class %04x method %04x "
                    "data %08x: %s (%d)", chan->chid, f.range, f.word, f.subc, f.oclass, f.mthd, f.data,
                    f.rule ? f.rule : "?", ret);
        goto fail;
    }
    ciuki_nv61_env->stats.verified_pushes += req->nr_push;
    ciuki_nv61_env->stats.owned_programs += vp->owned;
    ciuki_nv61_env->stats.owned_indices += vp->owned_indices;
    kfree(vb);
    kfree(vr);
    *out = vp;
    return 0;

refused_shape:
    ciuki_nv61_env->stats.refused_pushes++;
    ldrm_record("[nouveau61] pushbuf refused on channel %d: a pushed range is not inside its object", chan->chid);
fail:
    kfree(vb);
    kfree(vr);
    if (vp) {
        *out = vp;                 /* released by ciuki_nv61_vpush_end */
        ciuki_nv61_vpush_end(out, NULL);
    }
    return ret;
}

u64 ciuki_nv61_vpush_addr(struct ciuki_nv61_vpush *vp, int range, u64 upstream)
{
    (void)upstream;
    if (!vp || range < 0 || (u32)range >= vp->nranges)
        return 0;     /* unreachable: verify returned 0 for every range */
    if (vp->start[range] >= vp->count[range])
        return vp->bo->offset + vp->stub;
    return vp->bo->offset + vp->base[range] + (s64)vp->start[range] * 4;
}

void ciuki_nv61_vpush_end(struct ciuki_nv61_vpush **pvp, struct nouveau_fence *fence)
{
    struct ciuki_nv61_vpush *vp = *pvp;
    struct nouveau_bo *nvbo;
    if (!vp)
        return;
    *pvp = NULL;
    nvbo = vp->bo;
    if (nvbo) {
        if (fence && !ttm_bo_reserve(&nvbo->bo, false, false, NULL)) {
            if (!dma_resv_reserve_fences(nvbo->bo.base.resv, 1))
                nouveau_bo_fence(nvbo, fence, false);
            ttm_bo_unreserve(&nvbo->bo);
        }
        nouveau_bo_unmap(nvbo);
        nouveau_bo_unpin(nvbo);
        if (vp->vc && !vp->vc->spare)
            vp->vc->spare = nvbo;
        else
            nouveau_bo_ref(NULL, &nvbo);
    }
    kfree(vp);
}
