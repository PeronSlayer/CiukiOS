/* SPDX-License-Identifier: GPL-2.0-only
 * Round 12: the production owner of the upstream KMS console. Included by
 * i915_platform.c; no upstream C file is included. */
#pragma weak w32_render3d_locked
#pragma weak w32_render3d_try_locked
#pragma weak fbdev_get
#pragma weak fbdev_accel_exclusive
#pragma weak fbdev_kms_begin
#pragma weak fbdev_kms_publish
#pragma weak fbdev_kms_withdraw
#pragma weak fbdev_kms_end
#pragma weak display_kms_register
#pragma weak display_kms_unregister
#pragma weak display_kms_changed
#pragma weak intel2d_i915_display_lease
#pragma weak intel2d_i915_firmware_ports
#pragma weak intel2d_i915_port_read
#pragma weak intel2d_i915_port_write
#pragma weak intel2d_i915_revoke
#pragma weak biosvm_video_rom
#pragma weak biosvm_video_prepare
#pragma weak biosvm_video_switch
#pragma weak display_attempt_session
#pragma weak hangdiag_event

static void kms_gpu_event(void *ctx, const char *event)
{
    (void)ctx;
    klog("[3d] i915 gpu_event=%s", event);
    if (!strncmp(event, "ERROR=1", sizeof("ERROR=1")) && hangdiag_event)
        hangdiag_event(HD_EVENT_GPU, "i915", "engine_hang");
}

#define KMS_MODE_COUNT 128u
#define KMS_MODE_FIRST 0x8000u
static struct kms_mode {
    uint16_t width, height, bpp;
    uint32_t rates[16];
    unsigned rate_count;
    bool connected;
} kms_modes[KMS_MODE_COUNT];
static unsigned kms_mode_count;
static struct linuxdrm_kms_mode inventory_modes[128];
static bool kms_inventory;
static struct display_kms_provider kms_ops;
/* fx-intelops round 4: the provider's X server (i915_uxa.inc). */
static bool uxa_master(void);
static struct linuxdrm_file *uxa_file(void);
static bool uxa_in_op(void);
static void uxa_op_leave(int error);
static int uxa_publish(const struct i915_port_console *, bool *drawable);
static void uxa_view_drop(void);
static int uxa_console_op(int (*fn)(void *), void *arg);
static int uxa_away_locked(void);
static int uxa_back_locked(void);
static int uxa_blank_locked(bool blank);
static int uxa_destroy_locked(void);
static bool uxa_fault_result(int);
static int uxa_start_locked(void *arg);
static bool uxa_retain_fault(void);
static int uxa_retire_pending(void);
static int uxa_closed_publish(void);
static void uxa_closed_defer(const char *why,int error);
static void uxa_view_release(void);
static bool uxa_closed_waiting(void);
static int uxa_server_state(void);
static void uxa_cpu_refuse(void);

/* Use the exact X server default modes the Intel DDX adds to panels,
 * including the server's half-size doublescan entries. */
enum { V_PHSYNC=1, V_NHSYNC=2, V_PVSYNC=4, V_NVSYNC=8, V_INTERLACE=16, V_DBLSCAN=32 };
static const struct { const char *name; uint32_t clock, h[4], v[4], flags; } panel_defaults[]={
#include "../xddx/defmodes.inc"
};

static struct kms_mode *kms_mode_add(unsigned width,unsigned height,unsigned bpp,uint32_t rate)
{
    unsigned i;
    if (!width || !height || width>8192 || height>8192) return NULL;
    for (i=0;i<kms_mode_count;i++) if (kms_modes[i].width==width && kms_modes[i].height==height &&
        kms_modes[i].bpp==bpp) break;
    if (i==kms_mode_count) {
        if (i==KMS_MODE_COUNT) return NULL;
        kms_modes[i]=(struct kms_mode){.width=width,.height=height,.bpp=bpp};
        kms_mode_count++;
    }
    struct kms_mode *m=&kms_modes[i];
    m->connected=true;
    if (rate) {
        unsigned j;
        for (j=0;j<m->rate_count && m->rates[j]!=rate;j++);
        if (j==m->rate_count && j<ARRAY_SIZE(m->rates)) m->rates[m->rate_count++]=rate;
    }
    return m;
}
static void kms_add_size(unsigned width,unsigned height,uint32_t rate)
{
    (void)kms_mode_add(width,height,16,rate);
    (void)kms_mode_add(width,height,32,rate);
}
static int kms_abandon(const char *why)
{
    /* Revoke first: abandon refuses a still-valid hardware lease. An idle
     * proof was not obtained, so neither BIOS nor CPU drawing is permitted.
     * In particular, a VBE mode set is never treated as a GPU idle proof. */
    intel2d_i915_revoke();
    /* Round 10 (review r3 finding 6): the X server's delegate answers for
     * the engine while it is handed; it must refuse CPU drawing too, so
     * fbdev never continues past an abandon with cpu_ready still true. */
    uxa_cpu_refuse();
    /* fx-intelops round 10 (review r3 finding 1): the abandon's layer call
     * (abandon_fn's BUG, the layer quarantine) must run in every context.
     * Inside fbdev's change (a stop) the console hook cannot take fbdev's
     * guard; `abandoning` lets the call proceed without it, so no Linux code
     * of the module runs again (i915/device.c abandon_fn). */
    bool outer=platform.abandoning;
    platform.abandoning=true;
    int e=platform.port ? i915_port_abandon(platform.port) : -ENODEV;
    platform.abandoning=outer;
    lose(why);
    klog("[display] i915 contained reason=%s abandon=%d firmware=%u",why,e,platform.firmware);
    return -EIO;
}
static int kms_contain(const char *why)
{
    return kms_abandon(why);
}
static int kms_retain_uxa(void)
{
    return uxa_retain_fault() ? -EIO : kms_abandon("uxa_fault");
}
/* operation_end cannot change the upstream return value. A successful
 * commit is acknowledged only after its view was published and retired. */
static int kms_result(int error)
{
    if (error) return error;
    if (platform.console_error) return platform.console_error;
    return platform.lost ? -EIO : 0;
}
static int kms_console_enter(void *ctx)
{
    (void)ctx;
    /* A UXA 2D operation, from fbdev's drawing (presenter held): it
     * changes no plane; fbdev's view stays as published. */
    if (uxa_in_op()) return 0;
    platform.console_error=0;
    if (platform.stopping || platform.retiring) return 0;
    int e=fbdev_kms_begin();
    /* An abandon refused the guard (the caller holds fbdev's change, or
     * another publication runs): its quarantine still runs, unguarded. */
    if (e && platform.abandoning) { platform.abandon_unguarded=true; return 0; }
    return e;
}
/* The publication after an operation, with fbdev's guard held by the
 * caller; it always ends that guard. uxa_retire_pending calls it directly,
 * with platform.retiring silencing the hooks of its own nested layer calls. */
static void kms_console_publish(int error)
{
    bool drawable=false;
    if (uxa_waiting() && error != -EIO && error != -EFAULT && uxa_retain_fault()) {
        platform.console_error=error;
        fbdev_kms_end(false,false);
        return;
    }
    if (uxa_fault_result(error) || !platform.port) {
        /* Probe can finish an operation before create publishes its port.
         * There is no console view to publish until that output exists. */
        platform.console_error=error ? error : platform.lost ? -EIO : 0;
        if (platform.port && !platform.lost) (void)kms_contain("operation_failed");
        fbdev_kms_end(false,false);
        return;
    }
    /* A resource refusal leaves the committed front valid. Republish that
     * view and preserve the error for the caller's retry. */
    platform.console_error=error;
    struct i915_port_console c;
    struct i915_port_mode_result result;
    i915_port_console_mode_result(platform.port,&result);
    if (result.rollback_error) {
        platform.console_error=result.rollback_error;
        (void)kms_contain("rollback_failed");
        fbdev_kms_end(false,false);
        return;
    }
    int e=i915_port_console(platform.port,&c);
    bool held=!e && linuxdrm_device_held(i915_port_device(platform.port));
    /* The X server is the master: its front is what the planes show. */
    if (!e && !c.suspended && c.master && !held && uxa_master()) e=uxa_publish(&c,&drawable);
    else if (!e && !c.suspended && !c.master && !held) {
        struct kms_mode *m=kms_mode_add(c.width,c.height,c.bpp,c.refresh);
        if (m) platform.mode_id=(uint16_t)(KMS_MODE_FIRST+(unsigned)(m-kms_modes));
        struct fb_device next={.width=c.width,.height=c.height,.pitch=c.pitch,.size=c.bytes,.phys=c.physical,
            .mapped=c.pixels,.bpp=(uint8_t)c.bpp,.red_size=c.red_length,.red_pos=c.red_offset,
            .green_size=c.green_length,.green_pos=c.green_offset,.blue_size=c.blue_length,.blue_pos=c.blue_offset,
            .mode_id=platform.mode_id,.present=true};
        gen_t before=fbdev_get()->generation;
        e=fbdev_kms_publish(&next);
        if (!e) {
            platform.view.fb=*fbdev_get();
            platform.generation=platform.qualified_generation=platform.view.fb.generation;
            platform.refresh=c.refresh;
            drawable=true;
            if (before!=platform.generation && display_kms_changed) display_kms_changed();
            e=i915_port_console_retire(platform.port);
            uxa_view_drop();     /* the server's front is no longer published */
        }
    }
    bool firmware=i915_port_display_firmware_owned(platform.port)!=0;
    if (!e && firmware) e=fbdev_kms_withdraw();
    if (e) {
        platform.console_error=e;
        (void)kms_contain("console_publication"); drawable=firmware=false;
    }
    fbdev_kms_end(drawable,firmware);
}
static void kms_console_leave(void *ctx,int error)
{
    (void)ctx;
    if (uxa_in_op()) { uxa_op_leave(error); return; }
    if (platform.retiring) return; /* caller owns the console guard/change */
    if (platform.abandon_unguarded) { platform.abandon_unguarded=false; return; } /* no guard to end */
    if (platform.stopping) { fbdev_kms_end(false,false); return; }
    kms_console_publish(error);
}
static uint8_t kms_port_read(void *ctx,uint16_t port)
{ (void)ctx; return intel2d_i915_port_read(port); }
static void kms_port_write(void *ctx,uint16_t port,uint8_t value)
{ (void)ctx; intel2d_i915_port_write(port,value); }
static const void *kms_rom(void *ctx,uint32_t *bytes)
{ (void)ctx; *bytes=platform.rom_bytes; return platform.rom; }

static int kms_inventory_refresh(void)
{
    if (!platform.port || platform.lost || platform.firmware) return -ENODEV;
    if (kms_inventory) return -EBUSY;
    kms_inventory=true;
    for (unsigned i=0;i<kms_mode_count;i++) { kms_modes[i].connected=false; kms_modes[i].rate_count=0; }
    /* GETCONNECTOR may queue hotplug; operation_end republishes each view
     * before releasing its old mapping, even when this was only a query. */
    int err=0;
    for (unsigned index=0;index<8;index++) {
        struct linuxdrm_kms_output output;
        struct linuxdrm_kms_mode *modes=inventory_modes;
        int e=kms_result(i915_port_output(platform.port,index,&output,modes,ARRAY_SIZE(inventory_modes)));
        if (e==-ENOENT) break;
        if (e) { err=e; break; }
        if (output.modes>ARRAY_SIZE(inventory_modes)) { err=-ENOSPC; break; }
        if (output.status!=1) continue; /* DRM_MODE_CONNECTED */
        unsigned w=0,h=0;
        uint32_t max_rate=60000;
        for (unsigned j=0;j<output.modes && j<ARRAY_SIZE(inventory_modes);j++) {
            uint64_t n=(uint64_t)modes[j].clock*1000000u, d=(uint64_t)modes[j].htotal*modes[j].vtotal;
            if (!d) continue;
            if (modes[j].flags&16u) n*=2;
            if (modes[j].flags&32u) d*=2;
            kms_add_size(modes[j].hdisplay,modes[j].vdisplay,(uint32_t)((n+d/2)/d));
            if (modes[j].hdisplay>w) w=modes[j].hdisplay;
            if (modes[j].vdisplay>h) h=modes[j].vdisplay;
            if (modes[j].vrefresh*1000u>max_rate) max_rate=modes[j].vrefresh*1000u;
        }
        if (output.connector_type==7) { /* DRM_MODE_CONNECTOR_LVDS */
            for (unsigned j=0;j<ARRAY_SIZE(panel_defaults);j++) {
                const __typeof__(panel_defaults[0]) *m=&panel_defaults[j];
                uint64_t rate=(uint64_t)m->clock*1000000u/(m->h[3]*m->v[3]);
                if (m->flags&V_INTERLACE) rate*=2;
                if (m->flags&V_DBLSCAN) rate/=2;
                if (m->h[0]<=w && m->v[0]<=h && rate<=max_rate*1005u/1000u)
                    kms_add_size(m->h[0],m->v[0],(uint32_t)rate);
            }
        }
    }
    kms_inventory=false;
    return err;
}
static int kms_query_locked(void *arg)
{
    struct ciuki_display_info *out=arg;
    int e=kms_result(kms_inventory_refresh());
    if (e) return e;
    const struct fb_device *fb=fbdev_get();
    out->width=(uint16_t)fb->width; out->height=(uint16_t)fb->height;
    out->bpp=fb->bpp; out->pitch=(uint16_t)fb->pitch;
    out->pci_vendor=0x8086; out->pci_device=platform.view.device; out->pci_class=3;
    out->vram_bytes=platform.view.aperture_bytes;
    memcpy(out->vendor,"Intel",6);
    out->mode_count=0;
    for (unsigned i=0;i<kms_mode_count && out->mode_count<CIUKI_DISPLAY_MAX_MODES;i++) {
        const struct kms_mode *m=&kms_modes[i];
        bool current=platform.mode_id==KMS_MODE_FIRST+i;
        if (!m->connected && !current) continue;
        out->modes[out->mode_count++]=(struct ciuki_display_mode){.id=(uint16_t)(KMS_MODE_FIRST+i),
            .width=m->width,.height=m->height,.bpp=m->bpp,
            .pitch=current ? (uint16_t)fb->pitch : (uint16_t)((m->width*(m->bpp/8u)+63u)&~63u),
            .linear=CIUKI_DISPLAY_MODE_LINEAR,.current=current};
    }
    return 0;
}
static int kms_refresh_locked(void *arg)
{
    struct ciuki_display_refresh *out=arg;
    uint32_t id=out->mode_id;
    int e=kms_result(kms_inventory_refresh());
    if (e) return e;
    if (id<KMS_MODE_FIRST || id-KMS_MODE_FIRST>=kms_mode_count) return -EINVAL;
    const struct kms_mode *m=&kms_modes[id-KMS_MODE_FIRST];
    if (!m->connected) return -EINVAL;
    memset(out,0,sizeof(*out));
    out->version=CIUKI_MONITOR_VERSION; out->size=sizeof(*out); out->mode_id=id;
    out->width=m->width; out->height=m->height;
    out->current_millihz=id==platform.mode_id ? platform.refresh : 0;
    out->supported_count=m->rate_count;
    memcpy(out->rates_millihz,m->rates,m->rate_count*sizeof(m->rates[0]));
    return 0;
}
struct kms_set_args { uint16_t id; uint32_t rate; };
static int kms_set_locked(void *arg)
{
    const struct kms_set_args *a=arg;
    uint16_t id=a->id; uint32_t rate=a->rate;
    int e=kms_result(kms_inventory_refresh());
    if (e) return e;
    if (id<KMS_MODE_FIRST || id-KMS_MODE_FIRST>=kms_mode_count) return -EINVAL;
    struct kms_mode m=kms_modes[id-KMS_MODE_FIRST];
    if (!m.connected) return -EINVAL;
    if (rate) {
        unsigned i;
        for (i=0;i<m.rate_count && m.rates[i]!=rate;i++);
        if (i==m.rate_count) return -EINVAL;
    }
    return kms_result(i915_port_console_mode_timing(platform.port,m.width,m.height,rate,m.bpp));
}
static int kms_blank_locked(void *arg)
{
    if (uxa_waiting()) return -EBUSY;
    if (platform.firmware) return -EBUSY;
    /* The master blanks its own outputs (xf86DPMSSet). */
    if (uxa_master()) return uxa_blank_locked(*(bool *)arg);
    return kms_result(i915_port_console_blank(platform.port,*(bool *)arg));
}
static int kms_firmware_begin_locked(void *arg)
{
    (void)arg;
    if (!platform.port || platform.lost || platform.firmware) return -EBUSY;
    if (uxa_waiting()) return -EBUSY;
    /* xf86VTSwitch: the X server leaves its VT before the console's
     * owner gives the display to the firmware. */
    int e=uxa_away_locked();
    if (e) return e;
    e=kms_result(i915_port_display_suspend(platform.port));
    if (e) { (void)uxa_back_locked(); return e; } /* master refusal already released the device hold */
    e=intel2d_i915_firmware_ports(true);
    if (e) {
        if (intel2d_i915_firmware_ports(false) || i915_port_display_resume(platform.port))
            return kms_contain("firmware_claim_abort");
        (void)uxa_back_locked();
        return e;
    }
    platform.firmware=true;
    return 0;
}
static int kms_firmware_end_locked(void *arg)
{
    bool broker_released=*(bool *)arg;
    if (!platform.firmware) return -EINVAL;
    if (!broker_released || intel2d_i915_firmware_ports(false)) return kms_contain("broker_claim_return");
    int e=kms_result(i915_port_display_resume(platform.port));
    if (platform.lost) return e; /* publication failed after upstream resumed: no firmware retry */
    if (e && i915_port_display_firmware_owned(platform.port)) {
        /* The only retryable phase: no module modeset/interrupts/GEM ran.
         * Lend ports to the broker again before its one VBE retry. */
        uint8_t info[256];
        klog("[display] i915 resume phase=firmware-ggtt retry=1");
        if (intel2d_i915_firmware_ports(true) || biosvm_video_switch(platform.firmware_mode,info) ||
            intel2d_i915_firmware_ports(false)) return kms_contain("firmware_retry");
        e=kms_result(i915_port_display_resume(platform.port));
        if (platform.lost) return e;
    }
    if (e) {
        klog("[display] i915 resume phase=%s retry=0",i915_port_display_firmware_owned(platform.port) ?
             "firmware-ggtt" : "module-restore");
        return kms_contain("resume_failed");
    }
    platform.firmware=false;
    /* EnterVT: the X server takes the display back from the console. */
    return uxa_back_locked();
}
static int kms_poll_locked(void *arg)
{
    (void)arg;
    if (platform.firmware || platform.lost || !platform.port) return 0;
    /* fx-intelops round 10 (review r3 finding 4): a stop refused for a
     * transient reason after CloseScreen left the module's console to
     * publish; it is published here, under its own guard, before any other
     * module operation. No X server is restarted: the module stays without
     * one until the next stop finishes its destroy. */
    int closed = uxa_closed_publish();
    uxa_view_release();
    int e = i915_port_poll(platform.port);
    int retirement = uxa_retire_pending();
    return retirement ? retirement : closed ? closed : e;
}
/* The persistent owner already has the device; do not load or unload it
 * for admission. Share the DRM reservation with DOS, DDX and mode changes. */
static int kms_probe_locked(void *arg)
{
    (void)arg;
    if (!platform.port || platform.lost) return -ENODEV;
    if (platform.firmware) return -EBUSY;
    struct i915_port_console c;
    int e = kms_result(i915_port_console(platform.port, &c));
    if (e) return e;
    /* A foreign master owns the display; the provider's own X server
     * (i915_uxa.inc) is this owner's, and the self-test draws nothing. */
    if (c.suspended || (c.master && !uxa_master())) return -EBUSY;
    return kms_result(i915_port_selftest(platform.port, 0, 0x00c0ffeeu));
}
/* The master probes and sets its outputs itself: the console's inventory
 * and mode set run while the X server is away (i915_uxa.inc). */
static int kms_query_any(void *arg) { return uxa_console_op(kms_query_locked,arg); }
static int kms_refresh_any(void *arg) { return uxa_console_op(kms_refresh_locked,arg); }
static int kms_set_any(void *arg) { return uxa_console_op(kms_set_locked,arg); }
static int kms_query(struct ciuki_display_info *out) { return w32_render3d_locked(kms_query_any,out); }
static int kms_refresh(struct ciuki_display_refresh *out) { return w32_render3d_locked(kms_refresh_any,out); }
static int kms_set(uint16_t id,uint32_t rate)
{ struct kms_set_args a={id,rate}; return w32_render3d_locked(kms_set_any,&a); }
static int kms_blank(bool blank) { return w32_render3d_locked(kms_blank_locked,&blank); }
static int kms_firmware_begin(void) { return w32_render3d_locked(kms_firmware_begin_locked,NULL); }
static int kms_firmware_end(bool released) { return w32_render3d_locked(kms_firmware_end_locked,&released); }
static void kms_poll(void) { (void)w32_render3d_locked(kms_poll_locked,NULL); }


static int kms_bind_step(void *arg)
{
    (void)arg;
    struct i915_port_config cfg;
    int e=begin(&cfg);
    if (e) return e;
    e=intel2d_i915_display_lease(true);
    if (e) return e;
    cfg.display=true;
    cfg.irq=platform.view.irq;
    cfg.gtt_first=0; cfg.gtt_count=cfg.aperture_bytes/PAGE_SIZE;
    platform.handed.window_first=0; platform.handed.window_pages=cfg.gtt_count;
    struct i915_port_io io=platform.view.gen3 ? io_gen3 : io_gen2;
    io.pci_write=pci_write;
    io.port_read=kms_port_read; io.port_write=kms_port_write; io.rom=kms_rom;
    io.console_enter=kms_console_enter; io.console_leave=kms_console_leave;
    io.gpu_event=kms_gpu_event;
    e=kms_result(i915_port_create(&io,&cfg,&platform.port));
    if (e) return e;
    struct i915_port_console c;
    e=kms_result(i915_port_console(platform.port,&c)); /* publish through the outer operation hook */
    if (!e) e=kms_result(i915_port_selftest(platform.port,0,0x00c0ffeeu));
    return e;
}
static int kms_bind_exclusive(void *arg)
{ (void)arg; return kms_result(fbdev_accel_exclusive(fbdev_get(),kms_bind_step,NULL)); }
int intel_i915_bind(struct vfs *vfs,const struct pci_func *pci)
{
    if (platform.persistent && platform.port) return platform.lost ? -EIO : 0;
    if (!fbdev_get || !fbdev_accel_exclusive || !fbdev_kms_begin || !fbdev_kms_publish || !fbdev_kms_withdraw ||
        !fbdev_kms_end || !w32_render3d_locked || !w32_render3d_try_locked || !display_kms_register ||
        !display_kms_unregister || !biosvm_video_prepare || !biosvm_video_rom || !biosvm_video_switch)
        return -ENOSYS;
    if (platform.bind_attempted || platform.port || !vfs || !pci || !fbdev_kms_begin || !display_attempt_session)
        return -ENODEV;
    platform.bind_attempted=true;
    bool previous=false;
    int e=display_attempt_session(vfs,"kms-i915",pci,false,&previous);
    klog("[display] i915 attempt history=%u storage=%d", previous, e);
    /* Attempt history and its storage are diagnostic (fx-gpugates). */
    if (e == -EINTR) return e;
    e=biosvm_video_prepare();
    if (e) return e;
    platform.pci=pci;
    platform.firmware_mode=fbdev_get()->mode_id;
    platform.rom=biosvm_video_rom(&platform.rom_bytes);
    platform.generation=fbdev_get()->generation;
    platform.persistent=true;
    e=linuxdrm_kernel_init();
    if (!e) e=w32_render3d_locked(kms_bind_exclusive,NULL);
    if (e) {
        if (platform.port) {
            (void)kms_contain("bind_failed");
            return e;
        }
        (void)intel2d_i915_display_lease(false);
        platform.persistent=false;
        if (platform.loaded && end(0)) lose("bind_takeback");
        return e;
    }
    platform.probed=platform.qualified=true;
    platform.qualified_generation=platform.generation;
    kms_ops=(struct display_kms_provider){.query=kms_query,.refresh=kms_refresh,.set=kms_set,.blank=kms_blank,
        .firmware_begin=kms_firmware_begin,.firmware_end=kms_firmware_end,.poll=kms_poll,
        .id="i915-kms",.firmware_mode=platform.firmware_mode,.firmware_base=platform.view.aperture_bus};
    e=display_kms_register(&kms_ops);
    if (e) return kms_contain("provider_registration");
    (void)display_attempt_session(vfs,"kms-i915",pci,true,NULL);
    if (display_kms_changed) display_kms_changed();
    platform.loads++;
    /* fx-intelops round 4: the X server on the bound module (Xorg's
     * InitOutput); without it the console stays the desktop's view. */
    e=w32_render3d_locked(uxa_start_locked,NULL);
    if (e) klog("[display] i915 uxa not started error=%d",e);
    return 0;
}
/* The module's busy answers (an idle wait, a held device, a deferred file
 * close): the stop is refused and retried. */
static bool kms_transient(int e) { return e==-EBUSY || e==-EAGAIN || e==-ETIMEDOUT; }
/* fx-intelops round 10 (review r3 finding 4): a refusal after CloseScreen,
 * with the X server gone and the module still bound, inside fbdev's change.
 * A transient one keeps a refusing delegate and the X front's view mapped
 * (fbdev still shows it), answers -EBUSY, and the next poll publishes the
 * module's console (uxa_closed_publish); the next stop finishes the
 * destroy. Any other refusal abandons the device (kms_abandon runs the
 * layer quarantine inside the change, finding 1). */
static int kms_closed_refusal(int e,const char *why)
{
    if (kms_transient(e)) {
        uxa_closed_defer(why,e);
        platform.retiring=false;
        return -EBUSY;
    }
    int r=kms_abandon(why);
    platform.retiring=false;
    return r;
}
static int kms_shutdown_locked(void *arg)
{
    (void)arg;
    if (!platform.persistent || !platform.port) return 0;
    if (platform.lost || platform.firmware) return -EBUSY;
    /* Round 10 (review r3 finding 6, its class): a lease lost or an engine
     * quarantined before the stop is contained here as well. Refused as
     * busy (the server's file is no longer visible, below), fbdev would
     * keep a CPU-drawable accelerator on a revoked device. */
    if (!valid(NULL)) return kms_abandon("shutdown_lease");
    int pending = uxa_retire_pending();
    if (pending) return pending == -EAGAIN ? -EBUSY : pending;
    /* Round 10 (finding 4): the console of an earlier refused stop is
     * published by the poll first; the stop is retried after it. */
    if (uxa_closed_waiting()) return -EBUSY;
    uxa_view_release();
    /* A stop holding the presenter cannot wait for clients. Refuse with
     * the server and its scanned-out front intact, before CloseScreen.
     * No opener can interleave under the display reservation. */
    struct linuxdrm_file *server = uxa_file();
    if (platform.ddx.executions || (platform.ddx.files && !server)) return -EBUSY;
    platform.retiring=true; /* fbdev's stop already holds changing */
    int ready = i915_port_stop_ready(platform.port, server);
    if (ready) {
        /* Round 10 (review r3 finding 6): only a busy module refuses with
         * everything kept. A lost lease, an unwound preflight or a
         * quarantined device (-ENODEV, -EIO) is contained here, inside
         * fbdev's change, before the accelerator is reported stopped. */
        if (!kms_transient(ready)) ready=kms_abandon("shutdown_preflight");
        platform.retiring=false;
        return ready;
    }
    int x=uxa_destroy_locked();
    if (x) {
        /* The server is still there: refused before CloseScreen (its front
         * intact), or a failed CloseScreen retained for retirement. */
        int server=uxa_server_state();
        if (server>0) { platform.retiring=false; return x; }
        if (server<0) { x=kms_abandon("shutdown_console"); platform.retiring=false; return x; }
        return kms_closed_refusal(x,"shutdown_console");
    }
    if (platform.ddx.files || platform.ddx.executions) return kms_closed_refusal(-EBUSY,"shutdown_files");
    platform.stopping=true;
    int e=i915_port_destroy(platform.port);
    platform.stopping=false;
    if (e) return kms_closed_refusal(e,"shutdown_destroy");
    platform.retiring=false;
    /* A refusal (including an unrelated render file) keeps the native
     * service usable for VT re-entry. No file can appear under this lock. */
    (void)linuxdrm_native_fini(&platform.ddx);
    platform.port=NULL;
    e=display_kms_unregister(&kms_ops);
    if (e) return e;
    e=intel2d_i915_display_lease(false);
    if (e) return e;
    platform.view.engine->handed=false; /* module remove proved idle, ring and GTT restored */
    /* Round 10 (finding 7): the refusing delegate of the stop goes with the
     * hand-back; the X front's view stays mapped until fbdev's change has
     * replaced it (uxa_view_release). */
    __atomic_store_n(&platform.view.engine->delegate, NULL, __ATOMIC_RELEASE);
    platform.persistent=platform.loaded=false;
    platform.qualified=false;
    return 0;
}

int intel_i915_shutdown(void) { return w32_render3d_try_locked(kms_shutdown_locked,NULL); }

static int ddx_access(void *ctx,struct linuxdrm_device *dev,uint32_t generation)
{
    (void)ctx;
    return platform.persistent && !platform.stopping && !platform.firmware && valid(NULL) &&
        platform.port && i915_port_device(platform.port)==dev && platform.ddx_generation==generation ? 0 : -ENODEV;
}
struct ddx_setup { struct xddx_services *services; const struct linuxdrm_file_mapper *mapper; };
static int ddx_result(void *ctx,int error) { (void)ctx; return kms_result(error); }
static int ddx_setup_locked(void *arg)
{
    struct ddx_setup *q=arg;
    if (!q->services) return -EINVAL;
    if (q->services->drm || q->services->drm_ctx || platform.ddx.device) return -EBUSY;
    if (!platform.persistent || platform.stopping || platform.firmware || !platform.port || !valid(NULL)) return -ENODEV;
    const struct linuxdrm_platform *kernel=linuxdrm_kernel_platform();
    if (!kernel || !kernel->alloc || !kernel->free || !platform.pci) return -ENODEV;
    static const char hex[]="0123456789abcdef";
    memcpy(platform.ddx_busid,"pci:0000:00:00.0",17);
    platform.ddx_busid[9]=hex[platform.pci->bus>>4];
    platform.ddx_busid[10]=hex[platform.pci->bus&15];
    platform.ddx_busid[12]=hex[platform.pci->dev>>4];
    platform.ddx_busid[13]=hex[platform.pci->dev&15];
    platform.ddx_busid[15]=hex[platform.pci->fn&7];
    /* This is the binding generation, not a CRTC/scanout generation: a
     * mode commit or DropMaster must not invalidate the borrowed file. */
    struct linuxdrm_file_mapper mapper={0};
    if (q->mapper) mapper=*q->mapper;
    else {
        int e=linuxdrm_native_kernel_mapper(&platform.ddx,&mapper);
        if (e) return e;
    }
    struct linuxdrm_native owner={.device=i915_port_device(platform.port),.driver="i915",
        .busid=platform.ddx_busid,.generation=platform.generation,.ctx=kernel->ctx,
        .access=ddx_access,.result=ddx_result,.alloc=kernel->alloc,.free=kernel->free,.mapper=mapper};
    if (!mapper.map || !mapper.revoke || !mapper.release) return -EINVAL;
    platform.ddx_generation=owner.generation;
    int e=linuxdrm_native_init(&platform.ddx,&owner);
    if (e) { platform.ddx_generation=0; return e; }
    q->services->drm=linuxdrm_native_ops(); q->services->drm_ctx=linuxdrm_native_context(&platform.ddx);
    return 0;
}
int intel_i915_ddx_services(struct xddx_services *services,const struct linuxdrm_file_mapper *mapper)
{
    struct ddx_setup q={services,mapper};
    return w32_render3d_try_locked(ddx_setup_locked,&q);
}
int intel_i915_ddx_call(int (*fn)(void *),void *arg)
{
    return linuxdrm_native_kernel_call(&platform.ddx,fn,arg);
}
