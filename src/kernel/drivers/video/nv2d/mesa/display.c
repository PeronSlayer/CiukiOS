/* SPDX-License-Identifier: GPL-2.0-only
 * Trusted display-file platform seam for the retained v3.3 device.
 * KMS, authentication, GEM, channels and submission run the original units.
 * Native descriptors are opaque and are never v6.1 Linux records.
 */
#include "port.h"
#include "nouveau_drv.h"
#include "nouveau_drm.h"
#include "nouveau_fb.h"

struct nv_mesa_display_file {
    struct list_head link, maps;
    struct nv_mesa *nv;
    struct ciuki_nv_port *port;
    struct drm_file *file;
    bool display;
};
struct nv_mesa_display_map {
    struct list_head link;
    struct nv_mesa_display_file *file;
    struct drm_gem_object *gem;
    void *address;
    uint32_t *frames, *pending;
    uint32_t count;
    bool iomem;
    bool mapped, broken;
};

static int map_bind(struct nv_mesa_display_map *m)
{
    struct ciuki_nv_port *p = m->file->port;
    struct ttm_buffer_object *bo = &nouveau_gem_object(m->gem)->bo;
    bool iomem = bo->mem.mem_type == TTM_PL_VRAM;
    if (bo->num_pages != m->count) return -EIO;
    for (uint32_t i = 0; i < m->count; i++) {
        if (iomem) {
            uint64_t offset = ((uint64_t)bo->mem.start + i) * PAGE_SIZE;
            if (offset < p->cfg.heap_first || offset + PAGE_SIZE > (uint64_t)p->cfg.heap_first + p->cfg.heap_bytes ||
                (uint64_t)p->cfg.bar1 + offset + PAGE_SIZE > 0x100000000ull) return -EACCES;
            m->pending[i] = p->cfg.bar1 + offset;
        } else {
            if (!bo->ttm || !bo->ttm->pages || !bo->ttm->pages[i]) return -EIO;
            m->pending[i] = bo->ttm->pages[i]->bus;
        }
    }
    if (m->mapped && m->iomem == iomem && !memcmp(m->pending, m->frames, m->count * sizeof(*m->frames))) return 0;
    int ret = p->io->cpu_bind(p->io->ctx, m->address, m->pending, m->count, iomem);
    if (!ret) {
        memcpy(m->frames, m->pending, m->count * sizeof(*m->frames));
        m->mapped = true; m->iomem = iomem;
    }
    return ret;
}
void ciuki_nv_display_refresh(struct ciuki_nv_port *p)
{
    if (!p || p->lost || !p->display_files || p->display_paused || p->pm_sleep || p->pm_transition || p->pci_d3) return;
    struct nv_mesa_display_file *f;
    list_for_each_entry(f, &p->display_file_list, link) {
        struct nv_mesa_display_map *m;
        list_for_each_entry(m, &f->maps, link) if (m->address && map_bind(m)) {
            m->broken = true;
            ciuki_nv_fail(p, "display_view_rebind");
            return;
        }
    }
}

/* Linux v3.3 drm_stub.c master reference/magic lifetime, on this private
 * device's single native display owner. No legacy SAREA mappings exist. */
static void master_destroy(struct kref *ref)
{
    struct drm_master *m = container_of(ref, struct drm_master, refcount);
    struct drm_magic_entry *entry, *next;
    list_for_each_entry_safe(entry, next, &m->magicfree, head) {
        list_del(&entry->head);
        drm_ht_remove_item(&m->magiclist, &entry->hash_item);
        kfree(entry);
    }
    drm_ht_remove(&m->magiclist);
    kfree(m);
}
static void master_put(struct drm_master **m)
{
    if (*m) kref_put(&(*m)->refcount, master_destroy);
    *m = NULL;
}
static int current_master(const struct drm_file *f)
{ return f->is_master && f->master && f->master == f->minor->master; }
static int usable(struct nv_mesa_display_file *f)
{
    if (!f || !f->file || ciuki_nv_display_port(f->nv) != f->port) return -ENODEV;
    if (f->port->lost || f->port->pci_d3) return -EIO;
    if (f->port->pm_sleep || f->port->pm_transition) return -EBUSY;
    if (f->port->display_paused) return -EBUSY;
    return 0;
}
int nv_mesa_display_open(struct nv_mesa *nv, int display, struct nv_mesa_display_file **out)
{
    if (!out) return -EINVAL;
    *out = NULL;
    if (display != 0 && display != 1) return -EINVAL;
    struct ciuki_nv_port *p = ciuki_nv_display_port(nv);
    if (!p) return -ENODEV;
    if (p->lost || p->pci_d3) return -EIO;
    if (p->pm_sleep || p->pm_transition || p->display_paused || p->scanout || !p->cfg.display_only) return -EBUSY;
    if (display && p->display_files) return -EBUSY;
    struct nv_mesa_display_file *f;
    if (!display && !p->primary.master) return -EACCES;
    ciuki_nv_enter(p);
    int ret = -ENOMEM;
    f = kzalloc(sizeof(*f), GFP_KERNEL);
    if (!f) goto done;
    f->nv = nv; f->port = p; f->display = !!display;
    INIT_LIST_HEAD(&f->maps);
    f->file = ciuki_nv_file_open(p->dev, !!display);
    if (!f->file) { kfree(f); goto done; }
    f->file->authenticated = !!display;
    if (display) {
        ret = drm_mode_group_init_legacy_group(p->dev, &p->primary.mode_group);
        if (ret) goto fail;
        struct drm_master *m = kzalloc(sizeof(*m), GFP_KERNEL);
        if (!m) { ret = -ENOMEM; goto fail; }
        kref_init(&m->refcount);
        m->minor = p->dev->primary;
        INIT_LIST_HEAD(&m->magicfree);
        ret = drm_ht_create(&m->magiclist, 4); /* v3.3 DRM_MAGIC_HASH_ORDER */
        if (ret) { kfree(m); goto fail; }
        f->file->master = m;
        kref_get(&m->refcount);
        p->primary.master = m;
    } else {
        f->file->master = p->primary.master;
        kref_get(&f->file->master->refcount);
    }
    list_add_tail(&f->link, &p->display_file_list);
    p->display_files++;
    if (display) p->display_used = true;
    *out = f;
    ret = 0;
    goto done;
fail:
    ciuki_nv_file_close(p->dev, f->file);
    kfree(f);
    if (!p->display_files) {
        kfree(p->primary.mode_group.id_list);
        memset(&p->primary.mode_group, 0, sizeof(p->primary.mode_group));
    }
    if (!ret) ret = -ENOMEM;
done:
    ciuki_nv_leave();
    return ret;
}

static int drop_master(struct nv_mesa_display_file *f)
{
    if (!f->display || !current_master(f->file)) return -EINVAL;
    struct nv_mesa_display_file *client;
    list_for_each_entry(client, &f->port->display_file_list, link)
        if (client != f && client->file->master == f->file->master) {
            client->file->authenticated = 0;
            if (client->file->magic) {
                (void)drm_remove_magic(client->file->master, client->file->magic);
                client->file->magic = 0;
            }
        }
    master_put(&f->file->minor->master);
    f->file->is_master = 0;
    return 0;
}
int nv_mesa_display_close(struct nv_mesa_display_file *f)
{
    int ret = usable(f);
    if (ret) return ret;
    if (f->display && f->port->drawable_borrowed) return -EBUSY;
    if (!list_empty(&f->maps)) return -EBUSY;
    struct ciuki_nv_port *p = f->port;
    ciuki_nv_enter(p);
    ret = ciuki_nv_scanout_drain(p);
    if (!ret) {
        if (f->file->magic) (void)drm_remove_magic(f->file->master, f->file->magic);
        if (current_master(f->file)) (void)drop_master(f);
        struct drm_master *m = f->file->master;
        ciuki_nv_file_close(p->dev, f->file);
        master_put(&m);
        list_del(&f->link);
        p->display_files--;
        if (!p->display_files) {
            kfree(p->primary.mode_group.id_list);
            memset(&p->primary.mode_group, 0, sizeof(p->primary.mode_group));
        }
        kfree(f);
    }
    ciuki_nv_leave();
    return p->lost ? -EIO : ret;
}

/* Same KMS command/permission table as v3.3 drm_drv.c:147-181. The
 * handlers and all nested record layouts belong to the v3.3 CRTC core. */
#define KMS(cmd, func) {cmd, DRM_MASTER | DRM_CONTROL_ALLOW | DRM_UNLOCKED, func, cmd}
static const struct drm_ioctl_desc kms_ioctls[] = {
    KMS(DRM_IOCTL_MODE_GETRESOURCES, drm_mode_getresources),
    KMS(DRM_IOCTL_MODE_GETPLANERESOURCES, drm_mode_getplane_res),
    KMS(DRM_IOCTL_MODE_GETCRTC, drm_mode_getcrtc),
    KMS(DRM_IOCTL_MODE_SETCRTC, drm_mode_setcrtc),
    KMS(DRM_IOCTL_MODE_GETPLANE, drm_mode_getplane),
    KMS(DRM_IOCTL_MODE_SETPLANE, drm_mode_setplane),
    KMS(DRM_IOCTL_MODE_CURSOR, drm_mode_cursor_ioctl),
    KMS(DRM_IOCTL_MODE_GETGAMMA, drm_mode_gamma_get_ioctl),
    KMS(DRM_IOCTL_MODE_SETGAMMA, drm_mode_gamma_set_ioctl),
    KMS(DRM_IOCTL_MODE_GETENCODER, drm_mode_getencoder),
    KMS(DRM_IOCTL_MODE_GETCONNECTOR, drm_mode_getconnector),
    KMS(DRM_IOCTL_MODE_ATTACHMODE, drm_mode_attachmode_ioctl),
    KMS(DRM_IOCTL_MODE_DETACHMODE, drm_mode_detachmode_ioctl),
    KMS(DRM_IOCTL_MODE_GETPROPERTY, drm_mode_getproperty_ioctl),
    KMS(DRM_IOCTL_MODE_SETPROPERTY, drm_mode_connector_property_set_ioctl),
    KMS(DRM_IOCTL_MODE_GETPROPBLOB, drm_mode_getblob_ioctl),
    KMS(DRM_IOCTL_MODE_GETFB, drm_mode_getfb),
    KMS(DRM_IOCTL_MODE_ADDFB, drm_mode_addfb),
    KMS(DRM_IOCTL_MODE_ADDFB2, drm_mode_addfb2),
    KMS(DRM_IOCTL_MODE_RMFB, drm_mode_rmfb),
    KMS(DRM_IOCTL_MODE_PAGE_FLIP, drm_mode_page_flip_ioctl),
    KMS(DRM_IOCTL_MODE_DIRTYFB, drm_mode_dirtyfb_ioctl),
    KMS(DRM_IOCTL_MODE_CREATE_DUMB, drm_mode_create_dumb_ioctl),
    KMS(DRM_IOCTL_MODE_MAP_DUMB, drm_mode_mmap_dumb_ioctl),
    KMS(DRM_IOCTL_MODE_DESTROY_DUMB, drm_mode_destroy_dumb_ioctl),
};
#undef KMS
static int copy_field(char *buffer, size_t *bytes, const char *value)
{
    size_t n = min(*bytes, strlen(value));
    *bytes = strlen(value);
    return n && buffer && copy_to_user(buffer, value, n) ? -EFAULT : 0;
}
int nv_mesa_display_ioctl(struct nv_mesa_display_file *f, uint32_t cmd, void *arg, uint32_t bytes)
{
    int ret = usable(f);
    if (ret) return ret;
    if (((cmd >> 8) & 0xff) != DRM_IOCTL_BASE || bytes != _IOC_SIZE(cmd) || (bytes && !arg)) return -EINVAL;
    struct ciuki_nv_port *p = f->port;
    struct drm_file *file = f->file;
    /* A drawable holds the exact DDX front and master across many calls.
     * The owner closes it before changing mode/VT; serialization of one
     * ioctl alone cannot authorize replacing or withdrawing that front. */
    if (p->drawable_borrowed && current_master(file)) switch (cmd) {
    case DRM_IOCTL_MODE_SETCRTC:
    case DRM_IOCTL_MODE_SETPLANE:
    case DRM_IOCTL_MODE_RMFB:
    case DRM_IOCTL_MODE_PAGE_FLIP:
    case DRM_IOCTL_DROP_MASTER:
        return -EBUSY;
    }
    ciuki_nv_enter(p);
    p->display_copy = true;
    ret = -EINVAL;
    if (_IOC_NR(cmd) >= DRM_COMMAND_BASE && _IOC_NR(cmd) < DRM_COMMAND_END) {
        ret = file->authenticated ? ciuki_nv_display_ioctl(f->nv, file, _IOC_NR(cmd), arg, bytes) : -EACCES;
        goto done;
    }
    for (unsigned i = 0; i < ARRAY_SIZE(kms_ioctls); i++) {
        if (cmd != kms_ioctls[i].cmd) continue;
        ret = current_master(file) ? kms_ioctls[i].func(p->dev, arg, file) : -EACCES;
        goto done;
    }
    switch (cmd) {
    case DRM_IOCTL_VERSION: {
        struct drm_version *v = arg;
        struct drm_driver *d = p->dev->driver;
        v->version_major = d->major; v->version_minor = d->minor; v->version_patchlevel = d->patchlevel;
        ret = copy_field(v->name, &v->name_len, d->name);
        if (!ret) ret = copy_field(v->date, &v->date_len, d->date);
        if (!ret) ret = copy_field(v->desc, &v->desc_len, d->desc);
        break;
    }
    case DRM_IOCTL_GET_CAP: {
        struct drm_get_cap *c = arg;
        c->value = 0;
        if (c->capability == DRM_CAP_DUMB_BUFFER) { c->value = !!p->dev->driver->dumb_create; ret = 0; }
        else if (c->capability == DRM_CAP_VBLANK_HIGH_CRTC) { c->value = 1; ret = 0; }
        break;
    }
    case DRM_IOCTL_SET_MASTER:
        if (!f->display) ret = -EACCES;
        else if (file->minor->master && file->minor->master != file->master) ret = -EINVAL;
        else {
            if (!file->minor->master) { kref_get(&file->master->refcount); file->minor->master = file->master; }
            file->is_master = 1;
            ret = 0;
        }
        break;
    case DRM_IOCTL_DROP_MASTER: ret = drop_master(f); break;
    case DRM_IOCTL_GET_MAGIC: ret = drm_getmagic(p->dev, arg, file); break;
    case DRM_IOCTL_AUTH_MAGIC: ret = current_master(file) ? drm_authmagic(p->dev, arg, file) : -EACCES; break;
    case DRM_IOCTL_GEM_CLOSE: ret = drm_gem_close_ioctl(p->dev, arg, file); break;
    case DRM_IOCTL_GEM_FLINK:
        ret = f->display && current_master(file) ? drm_gem_flink_ioctl(p->dev, arg, file) : -EACCES;
        break;
    case DRM_IOCTL_GEM_OPEN:
        ret = file->authenticated && file->master == file->minor->master ? drm_gem_open_ioctl(p->dev, arg, file) : -EACCES;
        break;
    /* fx-gpunv A9: Linux v3.3 drm_drv.c 128-130: WAIT_VBLANK is
     * DRM_UNLOCKED and MODESET_CTL 0, neither needs authentication. The
     * DDX's waits are queries (RELATIVE 0) and DRM_VBLANK_EVENT requests
     * (nouveau_dri2.c nouveau_wait_vblank), which never sleep; an event is
     * read by its wakeup handler (drm_read, nv_mesa_display_read). */
    case DRM_IOCTL_WAIT_VBLANK: ret = drm_wait_vblank(p->dev, arg, file); break;
    case DRM_IOCTL_MODESET_CTL: ret = drm_modeset_ctl(p->dev, arg, file); break;
    }
done:
    p->stats.ioctls++;
    if (ret) p->stats.refused++;
    ciuki_nv_wait_step();
    ciuki_nv_leave();
    return p->lost ? -EIO : ret;
}

static int map_release(struct nv_mesa_display_map *m)
{
    struct ciuki_nv_port *p = m->file->port;
    if (m->broken || p->lost) return -EIO;
    int ret = ciuki_nv_scanout_drain(p);
    if (ret) return ret;
    if (m->address) {
        p->io->cpu_release(p->io->ctx, m->address, m->count * PAGE_SIZE);
        m->address = NULL; m->mapped = false;
    }
    drm_gem_object_unreference_unlocked(m->gem);
    list_del(&m->link);
    p->display_maps--;
    kfree(m->frames);
    kfree(m);
    return 0;
}
int nv_mesa_display_map(struct nv_mesa_display_file *f, uint64_t offset, size_t bytes,
                        void **address, struct nv_mesa_display_map **out)
{
    if (!out || !address) return -EINVAL;
    *out = NULL; *address = NULL;
    int ret = usable(f);
    if (ret) return ret;
    if (!bytes || bytes > UINT32_MAX) return -EINVAL;
    struct ciuki_nv_port *p = f->port;
    if (!p->io->cpu_reserve || !p->io->cpu_bind || !p->io->cpu_release) return -EOPNOTSUPP;
    ciuki_nv_enter(p);
    struct drm_gem_object *gem = NULL;
    for (int i = 0; i < f->file->object_idr.size; i++) {
        struct drm_gem_object *candidate = f->file->object_idr.slot[i];
        if (candidate && nouveau_gem_object(candidate)->bo.addr_space_offset == offset) { gem = candidate; break; }
    }
    ret = -EINVAL;
    if (!gem || bytes > gem->size) goto done;
    struct nv_mesa_display_map *m = kzalloc(sizeof(*m), GFP_KERNEL);
    ret = -ENOMEM;
    if (!m) goto done;
    m->file = f; m->gem = gem;
    drm_gem_object_reference(gem);
    list_add_tail(&m->link, &f->maps);
    p->display_maps++;
    struct nouveau_bo *bo = nouveau_gem_object(gem);
    m->count = bo->bo.num_pages;
    if (!m->count || m->count > UINT32_MAX / PAGE_SIZE || m->count > SIZE_MAX / (2 * sizeof(*m->frames))) ret = -EOVERFLOW;
    else {
        m->frames = kzalloc((size_t)m->count * 2 * sizeof(*m->frames), GFP_KERNEL);
        m->pending = m->frames ? m->frames + m->count : NULL;
        ret = m->frames ? 0 : -ENOMEM;
    }
    /* A native mmap holds a GEM reference, not a scanout pin. Upstream
     * mmap likewise allows TTM placement/eviction and resolves new backing.
     * Only the original KMS/channel owner may pin its own objects. */
    /* Populate through the original TTM service. This temporary kmap leaves
     * before the stable native mmap view is published. */
    if (!ret) {
        struct ttm_bo_kmap_obj temporary;
        ret = ttm_bo_reserve(&bo->bo, false, false, false, 0);
        if (!ret) {
            ret = ttm_bo_kmap(&bo->bo, 0, bo->bo.num_pages, &temporary);
            if (!ret) ttm_bo_kunmap(&temporary);
            ttm_bo_unreserve(&bo->bo);
        }
    }
    if (!ret) {
        m->address = p->io->cpu_reserve(p->io->ctx, m->count * PAGE_SIZE);
        ret = m->address ? map_bind(m) : -ENOMEM;
        if (!ret) *address = m->address;
    }
    if (ret) {
        int released = map_release(m);
        if (released) {
            /* The caller never received this lease. Failed cleanup must
             * remain visible and keep all backing rooted under the file. */
            ciuki_nv_fail(p, "display_map_cleanup");
            ret = -EIO;
        }
        *address = NULL;
    } else *out = m;
done:
    ciuki_nv_leave();
    return p->lost ? -EIO : ret;
}
int nv_mesa_display_unmap(struct nv_mesa_display_map *m)
{
    if (!m) return -EINVAL;
    int ret = usable(m->file);
    if (ret) return ret;
    struct ciuki_nv_port *p = m->file->port;
    ciuki_nv_enter(p);
    ret = map_release(m);
    ciuki_nv_leave();
    return p->lost ? -EIO : ret;
}
long nv_mesa_display_read(struct nv_mesa_display_file *f, void *buffer, size_t bytes)
{
    int ret = usable(f);
    if (ret) return ret;
    if ((!buffer && bytes) || bytes > 65536) return -EINVAL;
    struct ciuki_nv_port *p = f->port;
    ciuki_nv_enter(p);
    p->display_copy = true;
    /* fx-gpunv A9: one wait point first, so a CRTC interrupt the line has
     * not delivered yet (or a polled owner) completes its vblank events
     * before the nonblocking read, as the interrupt would have. */
    ciuki_nv_wait_step();
    long result = p->lost ? -EIO : drm_read(f->file->filp, buffer, bytes, NULL);
    ciuki_nv_leave();
    return result;
}

/* The DDX has already committed the mode through the original KMS ioctl.
 * Keep that graph authoritative; never create a second framebuffer/CRTC.
 * Multiple lit heads must scan the same root BO at origin for this native
 * single-frame publication contract. Other layouts need an explicit view. */
int ciuki_nv_display_target(struct ciuki_nv_port *p, struct drm_file *file,
                            uint32_t *handle, struct nv_mesa_scanout *out)
{
    if (!p || !out || !p->display_files || p->lost || p->pci_d3 || p->pm_sleep) return -ENODEV;
    struct drm_crtc *crtc, *front = NULL;
    list_for_each_entry(crtc, &p->dev->mode_config.crtc_list, head) if (crtc->enabled && crtc->fb) {
        if (crtc->x || crtc->y || (front && crtc->fb != front->fb)) return -EOPNOTSUPP;
        front = crtc;
    }
    if (!front) return -ENOENT;
    struct nouveau_framebuffer *fb = nouveau_framebuffer(front->fb);
    struct nouveau_bo *bo = fb->nvbo;
    bool owned = false;
    struct nv_mesa_display_file *f;
    list_for_each_entry(f, &p->display_file_list, link) if (f->display && current_master(f->file)) {
        for (int i = 0; i < f->file->object_idr.size; i++)
            if (f->file->object_idr.slot[i] == bo->gem) owned = true;
    }
    u64 bytes = (u64)front->fb->pitches[0] * front->fb->height;
    if (!owned || !bo->pin_refcnt || bo->bo.mem.mem_type != TTM_PL_VRAM ||
        bo->bo.offset < p->cfg.heap_first || !bytes || bytes > bo->gem->size ||
        bo->bo.offset + bo->gem->size > (u64)p->cfg.heap_first + p->cfg.heap_bytes) return -EACCES;
    list_for_each_entry(crtc, &p->dev->mode_config.crtc_list, head) if (crtc->enabled && crtc->fb) {
        int checked = ciuki_nv_scanout_check(p, crtc, bo->bo.offset);
        if (checked) return checked;
    }
    struct nv_mesa_scanout result = {.width = front->fb->width, .height = front->fb->height,
        .pitch = front->fb->pitches[0], .cpp = front->fb->bits_per_pixel / 8,
        .bytes = bytes, .crtc_id = front->base.id, .hotplug_generation = p->dev->hotplug_generation};
    result.offset[0] = bo->bo.offset;
    struct drm_connector *connector;
    list_for_each_entry(connector, &p->dev->mode_config.connector_list, head)
        if (connector->encoder && connector->encoder->crtc == front) { result.connector_id = connector->base.id; break; }
    if (!result.connector_id) return -ENOENT;
    int ret = file && handle ? drm_gem_handle_create(file, bo->gem, handle) : 0;
    if (!ret) *out = result;
    return ret;
}
int nv_mesa_display_scanout(struct nv_mesa *nv, struct nv_mesa_scanout *out)
{
    struct ciuki_nv_port *p = ciuki_nv_display_port(nv);
    if (!p || !out) return -EINVAL;
    if (p->lost || p->pci_d3) return -EIO;
    if (p->pm_sleep || p->pm_transition) return -EBUSY;
    ciuki_nv_enter(p);
    int ret = ciuki_nv_display_target(p, NULL, NULL, out);
    ciuki_nv_leave();
    return ret;
}
int nv_mesa_display_cpu(struct nv_mesa *nv, int acquire)
{
    struct ciuki_nv_port *p = ciuki_nv_display_port(nv);
    if (!p || (acquire != 0 && acquire != 1)) return -EINVAL;
    if (p->lost || p->pci_d3) return -EIO;
    if (!p->display_files || p->pm_sleep || p->pm_transition || p->display_paused == !acquire) return -EBUSY;
    if (p->drawable_borrowed) return -EBUSY;
    struct nv_mesa_display_file *client;
    list_for_each_entry(client, &p->display_file_list, link) if (!client->display) return -EBUSY;
    ciuki_nv_enter(p);
    int ret = ciuki_nv_scanout_drain(p);
    if (!ret) {
        /* Block entries before the first detach and until every remap is
         * verified. No partial success can expose stale retained pointers. */
        p->display_paused = true;
        struct nv_mesa_display_file *f;
        list_for_each_entry(f, &p->display_file_list, link) {
            struct nv_mesa_display_map *m;
            list_for_each_entry(m, &f->maps, link) {
                if (!acquire) {
                    if (m->mapped) {
                        ret = p->io->cpu_bind(p->io->ctx, m->address, NULL, m->count, m->iomem);
                        if (!ret) m->mapped = false;
                    }
                } else {
                    ret = map_bind(m);
                }
                if (ret) break;
            }
            if (ret) break;
        }
        if (!ret && acquire) p->display_paused = false;
        if (ret) { ciuki_nv_fail(p, "display_cpu_reclaim"); ret = -EIO; }
    }
    ciuki_nv_leave();
    return p->lost ? -EIO : ret;
}
