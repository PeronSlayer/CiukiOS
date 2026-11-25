/* SPDX-License-Identifier: GPL-2.0-only
 * fx-nv30 round 4: Linux-side helpers of the host test of the whole nouveau
 * module (tests/host/nv30_port_test.c), compiled with the module's flags
 * and service header and linked into the test's copy of the module object
 * (tests/host/test_nv30_port.py), exporting nv30t_*.
 *
 * nv30t_map_op is the host test's stand-in for the kernel side of client
 * mappings, which the shared layer has not published yet
 * (docs/design/gpu-platform-complete.md 12.7 and 12.9, open): it runs the
 * upstream mmap path of a GEM object exactly as Linux's mmap(2) on a DRM
 * file does after drm_gem_mmap's offset lookup (drm_gem_mmap_obj: the
 * object's vm_ops, nouveau_gem.c:69-73, and its mmap, drm_gem_ttm_mmap ->
 * ttm_bo_mmap_obj), then calls the VMA's fault handler for every page
 * (nouveau_ttm_fault -> ttm_bo_vm_fault_reserved), whose
 * vmf_insert_pfn_prot reports each page frame and caching to the layer's
 * collector (ldrm_set_fault_sink). The host side maps those frames into
 * the test process. Nothing here changes the module. */
#include "nouveau_drv.h"
#include "nouveau_bo.h"
#include "nouveau_gem.h"
#include "nouveau_chan.h"
#include "../../linuxdrm/port.h"    /* the layer's struct linuxdrm_file and fault collector */
#include "nv30_port_linux.h"

struct sink {
    struct ldrm_fault_sink base;
    struct nv30t_map *req;
    unsigned long start;
};

static int sink_insert(struct ldrm_fault_sink *s, unsigned long addr, unsigned long pfn, int caching)
{
    struct sink *k = container_of(s, struct sink, base);
    unsigned long i = (addr - k->start) >> PAGE_SHIFT;
    if (addr < k->start || i >= k->req->pages)
        return -EFAULT;
    k->req->pfn[i] = pfn;
    k->req->caching[i] = caching;
    k->req->seen[i] = 1;
    return 0;
}

int nv30t_map_op(void *arg)
{
    struct nv30t_map *req = arg;
    struct drm_file *df = req->file->file.private_data;
    struct drm_gem_object *obj;
    struct vm_area_struct vma = {0};
    struct sink sink = {.base.insert = sink_insert, .req = req, .start = 0x40000000UL};
    int ret = 0;

    if (!df || !req->pages || req->pages > NV30T_MAP_PAGES)
        return -EINVAL;
    obj = drm_gem_object_lookup(df, req->handle);
    if (!obj)
        return -ENOENT;
    if (req->pages << PAGE_SHIFT > obj->size) {
        drm_gem_object_put(obj);
        return -EINVAL;
    }
    req->offset = drm_vma_node_offset_addr(&obj->vma_node);
    vma.vm_start = sink.start;
    vma.vm_end = sink.start + (req->pages << PAGE_SHIFT);
    vma.vm_flags = VM_READ | VM_WRITE | VM_SHARED | VM_MAYWRITE | VM_MAYSHARE;
    vma.vm_pgoff = (unsigned long)drm_vma_node_start(&obj->vma_node);
    vma.vm_page_prot = vm_get_page_prot(vma.vm_flags);
    ret = drm_gem_mmap_obj(obj, obj->size, &vma);
    if (!ret) {
        for (unsigned i = 0; i < req->pages; i++)
            req->seen[i] = 0;
        ldrm_set_fault_sink(&sink.base);
        for (unsigned i = 0; i < req->pages && !ret; i++) {
            struct vm_fault vmf = {.vma = &vma, .address = sink.start + ((unsigned long)i << PAGE_SHIFT)};
            if (req->seen[i])
                continue;                   /* prefaulted by an earlier fault */
            if (vma.vm_ops->fault(&vmf) != VM_FAULT_NOPAGE)
                ret = -EFAULT;
        }
        ldrm_set_fault_sink(NULL);
        if (vma.vm_ops->close)
            vma.vm_ops->close(&vma);
    }
    drm_gem_object_put(obj);
    return ret;
}

/* Round 5: mmap(2) of the DRM file at a GEM object's mmap offset, as Linux
 * runs it for libdrm_nouveau's nouveau_bo_map (nouveau.c:879 drm_mmap of
 * nvbo->map_handle on the device descriptor): the file's f_op->mmap
 * (nouveau_driver_fops .mmap = drm_gem_mmap, nouveau_drm.c:1233: the exact
 * offset lookup, drm_vma_node_is_allowed for this file, drm_gem_mmap_obj),
 * then the fault of every page as nv30t_map_op does. req->offset is the
 * input here. */
int nv30t_mmap_op(void *arg)
{
    struct nv30t_map *req = arg;
    struct file *filp = &req->file->file;
    struct vm_area_struct vma = {0};
    struct sink sink = {.base.insert = sink_insert, .req = req, .start = 0x40000000UL};
    int ret;

    if (!filp->private_data || !filp->f_op || !filp->f_op->mmap || !req->pages || req->pages > NV30T_MAP_PAGES ||
        (req->offset & ~PAGE_MASK))
        return -EINVAL;
    vma.vm_start = sink.start;
    vma.vm_end = sink.start + (req->pages << PAGE_SHIFT);
    vma.vm_flags = VM_READ | VM_WRITE | VM_SHARED | VM_MAYWRITE | VM_MAYSHARE;
    vma.vm_pgoff = (unsigned long)(req->offset >> PAGE_SHIFT);
    vma.vm_page_prot = vm_get_page_prot(vma.vm_flags);
    vma.vm_file = filp;
    ret = filp->f_op->mmap(filp, &vma);
    if (ret)
        return ret;
    for (unsigned i = 0; i < req->pages; i++)
        req->seen[i] = 0;
    ldrm_set_fault_sink(&sink.base);
    for (unsigned i = 0; i < req->pages && !ret; i++) {
        struct vm_fault vmf = {.vma = &vma, .address = sink.start + ((unsigned long)i << PAGE_SHIFT)};
        if (req->seen[i])
            continue;
        if (vma.vm_ops->fault(&vmf) != VM_FAULT_NOPAGE)
            ret = -EFAULT;
    }
    ldrm_set_fault_sink(NULL);
    if (vma.vm_ops && vma.vm_ops->close)
        vma.vm_ops->close(&vma);
    return ret;
}

/* The kernel's view the test checks against the model (read-only). */
int nv30t_info_op(void *arg)
{
    struct nv30t_info *info = arg;
    struct drm_device *dev = linuxdrm_drm_device(info->device);
    struct nouveau_drm *drm = dev ? nouveau_drm(dev) : NULL;
    if (!drm)
        return -ENODEV;
    info->ram_user = drm->client.device.info.ram_user;
    info->vram_available = drm->gem.vram_available;
    info->gart_available = drm->gem.gart_available;
    info->kernel_chid = drm->channel ? drm->channel->chid : -1;
    info->kernel_push_addr = drm->channel ? drm->channel->push.addr : 0;
    info->kernel_push_vram = drm->channel && drm->channel->push.buffer->bo.resource->mem_type == TTM_PL_VRAM;
    info->fence_class = drm->fence ? 1 : 0;
    return 0;
}
