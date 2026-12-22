/* Native storage/lease transaction around the complete original VT paths.
 * Included once by ddx.c. No device register sequence lives here.
 * SPDX-License-Identifier: MIT */
struct session_span {
    int handle;
    gen_t generation;
    uint32_t offset,bytes;
    char owner[32]; /* registry's complete stored owner, independent of slot reuse */
    bool front,retired;
};
struct session_chunk { struct session_chunk *next; void *data; uint32_t bytes; };
static struct {
    struct fb_device frame;
    struct session_span span[ARRAY_SIZE(((struct registry_inventory_copy *)0)->resources)];
    unsigned count;
    uint32_t bytes;
    struct session_chunk *data;
    void *alias;
    const volatile void *aliases[RESOURCES];
    bool copied, preparing, platform_rebound, rebound, entered, return_aborted;
    int return_error;
    bool park_started, left, park_complete, render_parked, access_parked, native_parked;
    bool vt_unwound;   /* fx-chromerec Part 9: EnterVT's registers were restored */
    bool teardown_storage, teardown_access;
    bool teardown_legacy_free; /* fx-chromerec Part 10: legacy leases given back after teardown */
    int teardown_release_logged; /* fx-chromerec Part 11: last logged release result */
    bool access_held[RESOURCES];
    int cpu_claim;
    gen_t cpu_generation;
    bool cpu_owned, cpu_reserved;
} retained;
static uint32_t session_epoch;
extern int uc_via_kernel_session_rebind(struct uc_engine *,gen_t) __attribute__((weak));
extern void uc_via_stats_get(const struct uc_via_device *,struct uc_via_stats *) __attribute__((weak));

static bool session_layout(const struct fb_device *a,const struct fb_device *b)
{
    return a && b && a->phys==b->phys && a->size==b->size && a->width==b->width &&
        a->height==b->height && a->pitch==b->pitch && a->bpp==b->bpp && a->mode_id==b->mode_id &&
        a->red_pos==b->red_pos && a->red_size==b->red_size && a->green_pos==b->green_pos &&
        a->green_size==b->green_size && a->blue_pos==b->blue_pos && a->blue_size==b->blue_size;
}
static bool session_span_valid(const struct session_span *span)
{
    if (span->front) return true; /* the common transaction replaces this lease */
    const struct resource *r=registry_get(span->handle);
    return !span->retired && r && r->generation==span->generation && r->state==RS_ACTIVE && r->type==RES_MMIO &&
        r->start==retained.frame.phys+span->offset && r->end-r->start==span->bytes;
}
static void session_discard(void)
{
    while (retained.data) {
        struct session_chunk *c=retained.data;
        retained.data=c->next;
        kpages_free(c->data,c->bytes);kpages_free(c,sizeof(*c));
    }
    memset(&retained,0,sizeof(retained));
}
static int session_reserve(struct uc_engine *s)
{
    if (retained.data || !s->fb || !fb_alias) return -EBUSY;
    static struct registry_inventory_copy inventory;
    registry_inventory(&inventory);
    if (inventory.truncated) return -EOVERFLOW;
    retained.frame=*s->fb;retained.alias=fb_alias;
    for (unsigned i=0;i<RESOURCES;i++) retained.aliases[i]=access[i].mapped;
    for (unsigned i=0;i<inventory.resource_count;i++) {
        const struct resource *r=&inventory.resources[i];
        if (r->type!=RES_MMIO || r->state==RS_RELEASED || r->end<=s->fb->phys ||
            r->start>=(uint64_t)s->fb->phys+vram) continue;
        bool front=(int)i==s->fb->handle && r->generation==s->generation;
        bool owned=r->owner && !strncmp(r->owner,"unichrome",9) && (!r->owner[9] || r->owner[9]=='-');
        if (!front && !owned) {session_discard();return -EBUSY;}
        if ((r->state!=RS_ACTIVE && !(front && r->state==RS_QUIESCING)) || r->start<s->fb->phys || r->end>(uint64_t)s->fb->phys+vram ||
            r->end<=r->start || retained.bytes>UINT32_MAX-(r->end-r->start)) { session_discard(); return -EACCES; }
        struct session_span *span=&retained.span[retained.count++];
        if (!r->owner || strlen(r->owner)>=sizeof(span->owner)) {session_discard();return -EOVERFLOW;}
        *span=(struct session_span){.handle=(int)i,.generation=r->generation,
            .offset=r->start-s->fb->phys,.bytes=r->end-r->start,.front=front};
        memcpy(span->owner,r->owner,strlen(r->owner)+1);
        retained.bytes+=span->bytes;
    }
    if (!retained.bytes) { session_discard(); return -EACCES; }
    /* kpages runs are bounded, whereas measured UMA can be larger. Chunking
     * is allocation granularity, never a limit on the retained BO extent. */
    struct session_chunk **tail=&retained.data;
    for (uint32_t left=retained.bytes;left;) {
        uint32_t bytes=left>(1u<<20)?1u<<20:left;
        struct session_chunk *c=kpages_alloc(sizeof(*c));
        if (!c) {session_discard();return -ENOMEM;}
        c->bytes=bytes;c->data=kpages_alloc(bytes);c->next=NULL;
        if (!c->data) {kpages_free(c,sizeof(*c));session_discard();return -ENOMEM;}
        *tail=c;tail=&c->next;left-=bytes;
    }
    retained.preparing=true;
    return 0;
}
static void session_copy(bool restore)
{
    struct session_chunk *chunk=retained.data;
    uint32_t used=0;
    for (unsigned i=0;i<retained.count;i++) {
        const struct session_span *span=&retained.span[i];
        for (uint32_t at=0;at<span->bytes;) {
            uint32_t bytes=chunk->bytes-used;
            if (bytes>span->bytes-at) bytes=span->bytes-at;
            void *ram=(uint8_t *)chunk->data+used,*video=fb_alias+span->offset+at;
            if (restore) memcpy(video,ram,bytes);else memcpy(ram,video,bytes);
            used+=bytes;at+=bytes;
            if (used==chunk->bytes) {chunk=chunk->next;used=0;}
        }
    }
    __sync_synchronize();
}
static int session_snapshot(void *ctx)
{
    if (!retained.preparing) return 0; /* an ordinary same-generation VT */
    struct uc_engine *s=ctx;
    if (s!=owner || !lease(s,s->generation) || !session_layout(s->fb,&retained.frame)) return -ESTALE;
    /* Reservation may have slept before client admission closed. No new or
     * replaced owned span may escape this snapshot; retry before LeaveVT. */
    static struct registry_inventory_copy inventory;
    registry_inventory(&inventory);
    if (inventory.truncated) return -EOVERFLOW;
    unsigned matched=0;
    for (unsigned i=0;i<inventory.resource_count;i++) {
        const struct resource *r=&inventory.resources[i];
        if (r->type!=RES_MMIO || r->state==RS_RELEASED || r->end<=s->fb->phys ||
            r->start>=(uint64_t)s->fb->phys+vram) continue;
        bool front=(int)i==s->fb->handle && r->generation==s->generation;
        bool owned=r->owner && !strncmp(r->owner,"unichrome",9) && (!r->owner[9] || r->owner[9]=='-');
        if (!front && !owned) return -EBUSY;
        bool found=false;
        for (unsigned j=0;j<retained.count;j++) {
            const struct session_span *span=&retained.span[j];
            if (span->handle==(int)i && span->generation==r->generation &&
                (r->state==RS_ACTIVE || (front && r->state==RS_QUIESCING)) &&
                r->start==s->fb->phys+span->offset && r->end-r->start==span->bytes) {found=true;break;}
        }
        if (!found) return -EAGAIN;
        matched++;
    }
    if (matched!=retained.count) return -EAGAIN;
    for (unsigned i=0;i<retained.count;i++) {
        const struct session_span *span=&retained.span[i];
        if (!session_span_valid(span)) return -ESTALE;
    }
    session_copy(false);
    retained.copied=true;
    return 0;
}
/* A retained park is retryable. The ordinary xddx_release quarantines a
 * failed retirement, so perform the same native alias/registry handoff
 * without converting contention into a permanent fault. A completed quiesce
 * can retry its release. fx-chromerec Part 9: the legacy VGA slots release
 * on legacy_idle, the register window (BLT) on the engine certificate. */
static int session_release_slot(unsigned i)
{
    struct xddx_resource *a=&access[i];
    if (a->mapped) {vmm_revoke_mmio((void *)a->mapped,a->bytes);a->mapped=NULL;}
    if (a->handle<0) return 0;
    const struct resource *r=registry_get(a->handle);
    if (!r || r->generation!=a->generation) return -ESTALE;
    if (r->state==RS_RELEASED) {a->handle=-1;return 0;}
    int e=r->state==RS_ACTIVE ? registry_quiesce(a->handle,a->generation,i==BLT ? idle_proof : legacy_idle) :
        r->state==RS_QUIESCING ? 0 : -EACCES;
    if (!e) e=registry_release(a->handle,a->generation);
    if (e) return e;
    a->handle=-1;
    return 0;
}
static int session_access(bool resume)
{
    for (unsigned i=BLT;i<RESOURCES;i++) {
        if (!resume) {
            if (access[i].handle>=0) retained.access_held[i]=true;
            int e=session_release_slot(i);
            if (e) return e;
        } else if (retained.access_held[i]) {
            if (!xddx_resource_valid(&access[i])) {
                int e=acquire(i,(i==BLT || i==VGA)?RES_MMIO:RES_PORT,access[i].physical,access[i].bytes);
                if (e) return e;
            }
            if (i==VGA && !access[i].mapped) {
                int e=xddx_map(&access[i],false);
                if (e) return e;
                if (access[i].mapped!=retained.aliases[i]) return -ESTALE;
            }
        }
    }
    return 0;
}
static bool session_storage_idle(int handle,gen_t generation)
{
    if (!owner || !owner->session_away || !owner->cpu_safe || (owner->quarantined && !owner->recovering)) return false;
    if (retained.cpu_owned && handle==retained.cpu_claim && generation==retained.cpu_generation) return true;
    for (unsigned i=0;i<retained.count;i++) {
        const struct session_span *span=&retained.span[i];
        if (!span->front && !span->retired && span->handle==handle && span->generation==generation) return true;
    }
    return false;
}
static int session_storage_park(void)
{
    /* All original DMA/decoder/client waits have completed, all native
     * aliases are withdrawn. Only physical storage authority changes here. */
    for (unsigned i=0;i<retained.count;i++) {
        struct session_span *span=&retained.span[i];
        if (span->front || span->retired) continue;
        const struct resource *r=registry_get(span->handle);
        if (!r || r->generation!=span->generation) return -ESTALE;
        if (r->state==RS_RELEASED) {span->retired=true;continue;}
        int e=r->state==RS_ACTIVE ? registry_quiesce(span->handle,span->generation,session_storage_idle) :
            r->state==RS_QUIESCING ? 0 : -EACCES;
        if (!e) e=registry_release(span->handle,span->generation);
        if (e) return e;
        span->retired=true;
    }
    uint32_t first=retained.frame.phys+retained.frame.size;
    if (retained.frame.size>=vram) return 0;
    if (retained.cpu_owned) return 0;
    if (!retained.cpu_reserved) {
        retained.cpu_claim=registry_claim(RES_MMIO,first,retained.frame.phys+vram,"unichrome-dos-session",false);
        if (retained.cpu_claim<0) return retained.cpu_claim;
        retained.cpu_reserved=true;
    }
    const struct resource *r=registry_get(retained.cpu_claim);
    if (!r) return -EIO;
    retained.cpu_generation=r->generation;
    int e=registry_activate(retained.cpu_claim,retained.cpu_generation);
    if (!e) retained.cpu_owned=true;
    return e;
}
static int session_aperture(void *ctx,uint32_t start,uint32_t bytes)
{
    struct uc_engine *s=ctx;
    if (s!=owner || !s->session_away || !s->cpu_safe || s->quarantined || !retained.cpu_owned || !bytes) return -EACCES;
    const struct resource *r=registry_get(retained.cpu_claim);
    if (!r || r->generation!=retained.cpu_generation || r->state!=RS_ACTIVE || r->type!=RES_MMIO ||
        start<r->start || start>=r->end) return -EACCES;
    uint32_t available=r->end-start;
    if (available>bytes) available=bytes;
    return available<=INT32_MAX ? (int)available : -EOVERFLOW;
}
int uc_ddx_session_lookup(struct uc_engine *s,const char *name,uint32_t offset,uint32_t bytes,int *handle,gen_t *generation)
{
    if (s!=owner || !s->session_away || !session_reopening || !name || !handle || !generation) return -EACCES;
    for (unsigned i=0;i<retained.count;i++) {
        const struct session_span *span=&retained.span[i];
        if (!span->front && span->offset==offset && span->bytes==bytes &&
            !strncmp(span->owner,name,strlen(name)+1) && session_span_valid(span)) {
            *handle=span->handle;*generation=span->generation;return 0;
        }
    }
    return -ESTALE;
}
static int session_storage_resume(void)
{
    if (retained.cpu_reserved) {
        const struct resource *r=registry_get(retained.cpu_claim);
        if (!r || r->generation!=retained.cpu_generation) return -ESTALE;
        int e=r->state==RS_ACTIVE ? registry_quiesce(retained.cpu_claim,retained.cpu_generation,session_storage_idle) :
            r->state==RS_CLAIMED || r->state==RS_QUIESCING ? 0 : -EACCES;
        if (!e) e=registry_release(retained.cpu_claim,retained.cpu_generation);
        if (e) return e;
        retained.cpu_owned=retained.cpu_reserved=false;
    }
    for (unsigned i=0;i<retained.count;i++) {
        struct session_span *span=&retained.span[i];
        if (span->front) continue;
        if (!span->retired) {if (!session_span_valid(span)) return -ESTALE;continue;}
        int h=registry_claim(RES_MMIO,retained.frame.phys+span->offset,
            retained.frame.phys+span->offset+span->bytes,span->owner,false);
        if (h<0) return h;
        const struct resource *r=registry_get(h);
        if (!r) return -EIO;
        gen_t generation=r->generation;
        int e=registry_activate(h,generation);
        if (e) {registry_release(h,generation);return e;}
        span->handle=h;span->generation=generation;span->retired=false;
    }
    for (unsigned i=0;i<ARRAY_SIZE(bos);i++) {
        struct bo_lease *b=&bos[i];
        if (!b->used || b->borrowed) continue;
        int e=uc_ddx_session_lookup(owner,"unichrome-ddx-bo",b->offset,b->bytes,&b->handle,&b->generation);
        if (e) return e;
    }
    return 0;
}
static int session_adopt_storage(void)
{
    struct registry_inventory_copy inventory;
    registry_inventory(&inventory);
    if (inventory.truncated) return -EACCES;
    for (unsigned i=0;i<retained.count;i++) {
        struct session_span *span=&retained.span[i];
        if (span->front) continue;
        unsigned matches=0;
        for (unsigned j=0;j<inventory.resource_count;j++) {
            const struct resource *r=&inventory.resources[j];
            if (r->state!=RS_ACTIVE || r->type!=RES_MMIO || !r->owner ||
                strncmp(r->owner,span->owner,sizeof(span->owner)) || r->start!=retained.frame.phys+span->offset ||
                r->end-r->start!=span->bytes) continue;
            span->handle=(int)j;span->generation=r->generation;span->retired=false;matches++;
        }
        if (matches!=1) return -ESTALE;
    }
    return 0;
}
static int session_teardown_storage(struct uc_engine *s)
{
    if (!retained.data || retained.teardown_storage) return 0;
    if (!s->retiring || !s->quarantined || !s->cpu_safe || !s->session_away) return -EACCES;
    int e=session_storage_resume();
    /* Return the original heap authority too before its owner retires it.
     * The retirement callback adopts metadata only, without mapping or
     * changing qualification. VGA/register authority stays parked. */
    if (!e && s->render_session) e=s->render_session(s,true);
    if (!e) retained.teardown_storage=true;
    return e;
}
static int session_teardown_access(struct uc_engine *s)
{
    if (!retained.data || (retained.teardown_access && !retained.teardown_legacy_free)) return 0;
    if (!s->retiring || !s->quarantined || !s->cpu_safe || !s->session_away) return -EACCES;
    /* fx-chromerec Part 10: a failed teardown gave the legacy leases back
     * (session_teardown_release); the next one takes them again. */
    if (retained.teardown_access) {
        int e=session_access(true);
        if (!e) retained.teardown_legacy_free=false;
        return e;
    }
    /* Permanent loss never re-enters VT or admits clients. Reacquire only
     * the original storage/aliases so its resource destructors can run.
     * Once a destructor returns a BO, do not attempt to adopt it again. */
    int e=session_teardown_storage(s);
    if (!e && s->access_session) e=s->access_session(s,true);
    if (!e) e=session_access(true);
    if (!e && !access[BLT].mapped) e=xddx_map(&access[BLT],false);
    if (!e && !fb_alias) {
        fb_alias=vmm_replace_framebuffer(fb_window,fb_capacity,retained.frame.phys,vram);
        if (!fb_alias) e=-ENOMEM;
    }
    if (!e) retained.teardown_access=true;
    return e;
}
/* fx-chromerec Part 9 (review r6 finding 3): a failed return before
 * EnterVT completed leaves the device as the park left it (the contract in
 * video/display_session.h). If EnterVT's saves are owed (Part 10: whatever
 * attempt took them), its registers are restored first with VIALeaveVT's
 * register-only tail
 * (chrome_port_vt_unwind: no DRI lock, no engine wait); then the window's
 * alias is revoked and COLOUR, MONO and the window are released in reverse
 * acquisition order, on legacy_idle, as X.Org's AbortDDX runs LeaveVT and
 * then xf86AccessLeave (xf86Init.c, 1.7.7) and as Linux vga_arb_release
 * returns every legacy lock its user holds (vgaarb.c, v6.1). The register
 * window (BLT), the native register claim, storage, heap, BOs and client
 * authority stay retained; the next return re-acquires the leases. A tail
 * that fails keeps the leases: the device is not parked, and the common
 * layer keeps the session away from firmware (fbdev_session_resume). */
/* fx-chromerec Part 10 (review r7 finding 4): the legacy half of the
 * unwind alone: the window's alias is revoked and COLOUR, MONO and the
 * window are released in reverse acquisition order on legacy_idle (CPU-only
 * leases, X.Org xf86AccessLeave, Linux vga_arb_release). Also used by an
 * away lifetime's ordinary stop that failed after session_teardown_access
 * re-acquired them (stopped_lifetime), so a contained session never keeps a
 * lease the video BIOS's claim_video would meet. */
static int session_release_legacy(void)
{
    if (access[VGA].mapped) {
        vmm_revoke_mmio((void *)access[VGA].mapped,access[VGA].bytes);access[VGA].mapped=NULL;
    }
    const unsigned legacy[]={COLOUR,MONO,VGA};
    for (unsigned i=0;i<ARRAY_SIZE(legacy);i++) {
        int e=session_release_slot(legacy[i]);
        if (e) return e;
    }
    return 0;
}
/* fx-chromerec Part 10 (review r7 finding 5): the register unwind is keyed
 * by the durable state (chrome_port_vt_unwind: a server still AWAY whose
 * EnterVT saves are owed, native_vt_saved), not by a per-attempt flag, and
 * runs on every pre-entry failure: an earlier attempt whose tail faulted
 * left the registers dirty, and a later attempt that refuses before EnterVT
 * (a dri1 fault in xddx_enter, a failed retry recovery) still owes them. */
/* fx-chromerec Part 10 (review r7 finding 4): an away lifetime's teardown
 * that fails after session_teardown_access re-acquired the legacy leases
 * (chrome_port_destroy, the DRM unbind, a held BO, release_access, an XvMC
 * retirement) gives COLOUR, MONO and the window back before it returns, so
 * the contained session the common layer keeps never holds a lease the
 * video BIOS's claim_video would meet. The next teardown takes them again
 * (session_teardown_access). */
static int session_teardown_release(void)
{
    if (!retained.data) return 0;
    int e=session_release_legacy();
    /* Also after a refused release: the leases it did give back are taken
     * again by the next teardown (session_access is idempotent). */
    if (retained.teardown_access) retained.teardown_legacy_free=true;
    /* fx-chromerec Part 11 (review r8 finding 4): the watchdog retries the
     * contained stop every 0.8-1.6 s; log a refused release only when its
     * result changes. */
    if (e && e!=retained.teardown_release_logged)
        klog("[display] driver=unichrome teardown_legacy_release error=%d",e);
    retained.teardown_release_logged=e;
    return e;
}
static int session_return_unwind(void)
{
    int e=chrome_port_vt_unwind(port);
    if (e<0) return e;
    if (e>0) retained.vt_unwound=true;
    if ((e=session_release_legacy())) return e;
    retained.access_parked=true;
    return 0;
}
/* A successful begin opens (or keeps) the deferred server-lock return
 * transaction; a later definitive stop must abort that transaction. */
static int session_return_begin(void)
{
    int e=chrome_port_return_begin(port);
    if (!e) retained.return_aborted=false;
    return e;
}
static int session_park(struct uc_engine *s);
static int session_return(struct uc_engine *s,const struct fb_device *next);
static int session_owned(void *ctx,const struct fb_device *next)
{
    struct uc_engine *s=ctx;
    if (s!=owner || !port || !s->drm || !uc_via_kernel_session_rebind || !uc_via_stats_get) return -EOPNOTSUPP;
    if (!next) {
        /* fx-chromerec Part 10 (review r7 finding 1): fbdev completes a
         * partial park through session(ctx,NULL) before it asks for the
         * return; a re-entered park therefore opens the reopening window
         * itself, as the in-return completion below always did. */
        bool reentered=retained.park_started;
        bool reopening=session_reopening;
        if (reentered) session_reopening=true;
        int e=session_park(s);
        if (reentered) session_reopening=reopening;
        return e;
    }
    /* Defensive: fbdev calls session(ctx,next) only after a complete park
     * (display_session.h), so park_complete is already true here. */
    if (retained.park_started && !retained.park_complete) {
        session_reopening=true;
        int parked=session_park(s);
        session_reopening=false;
        if (parked) return parked;
    }
    return session_return(s,next);
}
static int session_park(struct uc_engine *s)
{
    if ((!retained.park_started && s->session_away) || s->quarantined ||
        (!s->session_away && !lease(s,s->generation))) return -EBUSY;
    struct uc3d_device *d=s->render;
    if (!retained.park_started && d && (d->lost || d->locked || d->probing || d->mesa_transaction ||
        (d->consumer && (d->consumer->busy || d->consumer->queued || d->consumer->quarantined ||
                        d->consumer->drm_users || d->consumer->drm_exclusive)))) return -EBUSY;
    int e=retained.data ? 0 : session_reserve(s);
    if (e) return e;
    e=retained.left ? 0 : chrome_port_leave(port);
    retained.preparing=false;
    if (e) {
        struct chrome_info info;
        bool away=!chrome_port_info(port,&info) && info.state==XDDX_AWAY;
        if (retained.park_started || away || retained.copied) {
            retained.park_started=true;
            s->session_generation=s->generation;s->fb=&retained.frame;
            __atomic_store_n(&s->session_away,true,__ATOMIC_RELEASE);
            return -EINPROGRESS;
        }
        if (!chrome_port_fault(port)) session_discard();
        return e;
    }
    retained.left=true;
    retained.park_started=true;
    struct uc_via_stats stats;uc_via_stats_get(s->drm,&stats);
    if (!retained.copied || !stats.parked || !stats.clients_paused || stats.lost || stats.ring_up ||
        stats.irq_installed || stats.pinned_pages || stats.staging_buffers) return -EINPROGRESS;
    s->cpu_safe=true;s->session_generation=s->generation;
    __atomic_store_n(&s->session_away,true,__ATOMIC_RELEASE);
    /* fbdev withdraws its mutable record next; retain our own old tuple. */
    s->fb=&retained.frame;
    if (!retained.render_parked) {
        if (s->render_session && (e=s->render_session(s,false))) return -EINPROGRESS;
        retained.render_parked=true;
    }
    if (!retained.access_parked) {
        if ((e=session_access(false))) return -EINPROGRESS;
        retained.access_parked=true;
    }
    if (fb_alias) {vmm_revoke_mmio(fb_alias,fb_capacity);fb_alias=NULL;}
    if (access[BLT].mapped) {
        vmm_revoke_mmio((void *)access[BLT].mapped,access[BLT].bytes);access[BLT].mapped=NULL;
    }
    if (!retained.native_parked) {
        if (s->access_session && (e=s->access_session(s,false))) return -EINPROGRESS;
        retained.native_parked=true;
    }
    if ((e=session_storage_park())) return -EINPROGRESS;
    retained.park_complete=true;
    return 0;
}
static int session_return(struct uc_engine *s,const struct fb_device *next)
{
    if (!s->session_away || !retained.data || !retained.copied ||
        (s->quarantined && !(retained.platform_rebound && retained.rebound && chrome_port_fault(port))) ||
        !session_layout(next,&retained.frame) || !next->present || !registry_valid(next->handle,next->generation)) return -ESTALE;
    const struct resource *front=registry_get(next->handle);
    if (!front || front->state!=RS_ACTIVE || front->type!=RES_MMIO || front->start!=next->phys || front->end-front->start!=next->size ||
        !front->owner || strncmp(front->owner,"fbdev",sizeof("fbdev"))) return -EACCES;
    gen_t old=retained.frame.generation;
    s->fb=next;s->generation=next->generation;
    session_reopening=true;
    bool retry_recovery=retained.platform_rebound && retained.rebound && chrome_port_fault(port);
    int e=retry_recovery ? session_return_begin() : 0;
    /* fx-chromerec Part 9: the previous failed attempt gave the legacy
     * leases back (session_return_unwind); the recovery's original
     * callbacks may program VGA registers, so take them first. */
    if (!e && retry_recovery) e=session_access(true);
    if (!e) e=retry_recovery ? recover_owned(s,true) : session_storage_resume();
    if (retry_recovery && !e) retained.entered=true;
    /* fx-chromerec Part 9: the recovery publishes the screen without
     * EnterVT; after an unwound attempt the mode is programmed again
     * (chrome_port_vt_reenter). Its failure is an entered device's. */
    if (!e && retained.entered && retained.vt_unwound) {
        e=chrome_port_vt_reenter(port);
        if (!e) retained.vt_unwound=false;
    }
    if (!e && s->access_session) e=s->access_session(s,true);
    if (!e) e=session_access(true);
    /* fx-chromerec Part 9: the flag describes the hardware again. */
    if (!e) retained.access_parked=false;
    if (!e && !access[BLT].mapped) e=xddx_map(&access[BLT],false);
    if (!e && access[BLT].mapped!=retained.aliases[BLT]) e=-ESTALE;
    if (!e && !fb_alias) {
        fb_alias=vmm_replace_framebuffer(fb_window,fb_capacity,next->phys,vram);
        if (!fb_alias || fb_alias!=retained.alias) e=-ENOMEM;
    }
    if (!e && !retained.platform_rebound) {
        e=uc_via_kernel_session_rebind(s,old);
        if (!e) {
            platform.generation=s->generation;
            retained.platform_rebound=true;
        }
    }
    if (!e && !retained.rebound) {
        e=chrome_port_rebind(port,old,s->generation);
        if (!e) retained.rebound=true;
    }
    if (!e && s->render_session) e=s->render_session(s,true);
    if (!e && !retained.entered) e=session_return_begin();
    if (!e && !retained.entered) {
        session_copy(true);
        s->io.drain(s->io.ctx);
        struct xddx_layout layout={next->bpp,next->bpp==32?24:next->green_size==5?15:16,next->pitch/(next->bpp/8)};
        struct xddx_mode mode={next->width,next->height,0};
        e=chrome_port_enter(port,&layout,&mode);
        bool enter_completed=!e;
        if (e && chrome_port_fault(port)) e=recover_owned(s,true);
        /* fx-chromerec Part 11 (review r8 finding 1): EnterVT ran (vtSema,
         * ACTIVE) and a later xddx_enter step failed: its DRI1 ENTER_VERIFY
         * (a hang that outlived the DOS session: lost, ring down, pinned
         * pages, staging buffers) or the colormap step. A failed recovery
         * restores that ACTIVE state (xddx_recover's previous_state). The
         * device is entered, not refused before EnterVT: X.Org 1.7.7 marks
         * the screen vtSema before EnterVT (xf86Events.c:546-549) and its
         * abort path then runs the full LeaveVT (xf86Init.c:1238-1251),
         * whose DRI block waits on the engine (viaAccelSync, upstream
         * via_driver.c:362-377). So the leases stay, display_session
         * reports -EALREADY and the latch draws the frame notice on the
         * display mode EnterVT programmed; no register-only unwind, no
         * firmware beside native registers and an unproven engine. */
        struct chrome_info vt;
        if (e && !chrome_port_info(port,&vt) && vt.state==XDDX_ACTIVE) retained.entered=true;
        if (!e) retained.entered=true;
        /* fx-chromerec Part 10 (review r7 finding 6): a refused EnterVT may
         * have stopped while saving or inside xf86SetDesiredModes, so the
         * CRTCs can still hold the state it found. The recovery publishes
         * the screen without EnterVT (xddx_recover); the mode is programmed
         * again with EnterVT's register head and the colormap/screen-saver
         * step xddx_enter runs after EnterVT (chrome_port_vt_reenter), as
         * after an unwound attempt. Its failure is an entered device's. */
        if (!e && !enter_completed) e=chrome_port_vt_reenter(port);
        if (!e) retained.vt_unwound=false;   /* the mode is programmed */
    }
    if (!e && s->resident_end) e=chrome_port_resident_rows(port,s->resident_end);
    if (!e) e=quiesce(s);
    if (!e) e=chrome_port_sync(port);
    if (!e) e=chrome_port_return_commit(port);
    if (!e) {
        if (s->render) s->render->generation=s->generation;
        if (s->session_admission_held && s->render && s->render->consumer) {
            s->render->consumer->drm_paused=false;
            s->render->consumer->admission=s->session_admission;
        }
        s->session_admission_held=false;
        s->cpu_safe=true;
        __atomic_store_n(&s->session_away,false,__ATOMIC_RELEASE);
        session_discard();
    }
    /* fx-chromerec Part 9 (review r6 finding 3): a return refused before
     * EnterVT completed is parked again; the original error is returned.
     * After a completed EnterVT (retained.entered) the device is entered:
     * the forward retry and the abandon keep it, and display_session
     * reports it to the common layer as -EALREADY (Part 10). */
    if (e && !retained.entered) (void)session_return_unwind();
    session_reopening=false;
    return e;
}
static int display_session(void *ctx,const struct fb_device *next)
{
    if (!transition_begin()) return -EBUSY;
    int e=session_owned(ctx,next);
    if (next && retained.data) retained.return_error=e;
    /* fx-chromerec Part 10 (review r7 finding 2): a return that failed after
     * EnterVT completed leaves an entered device (legacy leases held, frame
     * committed): the common layer gets -EALREADY (display_session.h), so it
     * logs no session_contract defect and draws the recovery notice into the
     * frame when the engine cannot be proven idle. The original error stays
     * in return_error (uc_ddx_stop's transient test) and in this record. */
    if (next && e && retained.data && retained.entered) {
        klog("[display] driver=unichrome session_return entered=1 error=%d",e);
        e=-EALREADY;
    }
    transition_end();return e;
}
