/* Complete production quarantine -> idle -> client -> DDX -> transport
 * teardown, over real fbdev recovery. No predicate copied from production.
 * SPDX-License-Identifier: MIT */
#include "src/kernel/drivers/video/unichrome/via_platform.h"
void uc_replay_platform_init(void);
void uc_replay_platform_memory(void *,size_t,uint32_t);
void uc_replay_platform_finish(void);
/* fx-chromefin part 14 (review r6 finding 1): kernel services of the
 * production unichrome/driver.c (openchrome_recovery_driver.c). Its
 * native_io reaches the device model through the UC_HOST_TEST register
 * hooks, as unichrome_test.c does; its clock is the model's clock, whose
 * every read advances the replayed engine, as io.now did before. */
/* fx-recland: driver.c input_status reads Input Status 1 through the VGA
 * mirror at MMIO 0x8000 (OpenChrome via_ums.c:267 vgaHWSetMmioFuncs(hwp,
 * MapBase,0x8000); xorg-server vgaHW.c mmioReadST01: IOBase + 0x0A), so it
 * sees the same retrace model as the DDX's port 0x3DA reads. */
uint32_t uc_test_read(unsigned r)
{ return r==0x83da && resident_retrace ? uc_test_port_in(0x3da) : io_read(NULL,r); }
void uc_test_write(unsigned r,uint32_t v) { engine_write(NULL,r,v); }
uint8_t uc_test_indexed(bool sr,uint8_t i) { return indexed(NULL,sr,i); }
void uc_test_indexed_write(bool sr,uint8_t i,uint8_t v) { indexed_write(NULL,sr,i,v); }
bool g_cpu_tsc=true;
uint64_t g_tsc_per_ms=1000;
uint64_t ktime_cycles(void) { return now(NULL); }
/* fbdev.c fbdev_accel_probe runs the probe with the presenter held and
 * drawing claimed; this composition sets up the fbdev state after the
 * activation, so the bracket is the caller's here. */
int fbdev_accel_probe(const struct fb_device *d,int (*probe)(void *),void *ctx)
{ assert(d==wgl_frame && ctx==bound_engine);return probe(ctx); }
static unsigned production_stops;
static int (*driver_stop)(void *);
/* fbdev's accelerator stop calls the adapter's ops.stop: driver.c
 * stop_adapter (sync, uc3d_owner_stop, uc_ddx_stop with the resident
 * release, release_resources). This wrapper only logs a refusal. */
static int production_stop(void *ctx)
{
    assert(ctx==bound_engine && fbdev_stop_task());
    int e=driver_stop(ctx);
    if(e)fprintf(stderr,"production stop error=%d safe=%d reason=%s fault=%s\n",e,
        bound_engine->cpu_safe,bound_engine->reason?bound_engine->reason:"none",
        xddx_current && xddx_current->fault?xddx_current->fault:"none");
    if(!e)production_stops++;
    return e;
}
static unsigned resident_claims(void)
{
    unsigned n=0;
    for(unsigned i=0;i<claim_count;i++)n+=claims[i].state!=RS_RELEASED && claims[i].owner &&
        !strcmp(claims[i].owner,"unichrome-resident");
    return n;
}
static uint32_t scanout_origin(void)
{ return crtc[0x0d]|(uint32_t)crtc[0x0c]<<8|(uint32_t)crtc[0x34]<<16|(uint32_t)(crtc[0x48]&31)<<24; }
/* The next mode's frame claim, as fbdev_change_commit makes it
 * (fbdev.c: the outgoing claim released, then the new frame claimed
 * exclusively as "fbdev"). The fbdev unit has its own registry model, so
 * the claim is made here against the registry that holds the adapter's
 * claims. The current frame is claimed again for the next case. */
static void larger_modes(struct fb_device *fb,unsigned cpp)
{
    static const unsigned modes[][2]={{800,600},{1024,768},{1280,1024}};
    claims[fb->handle].state=RS_QUIESCING;assert(!registry_release(fb->handle,fb->generation));
    for(unsigned i=0;i<ARRAY_SIZE(modes);i++) {
        uint32_t bytes=modes[i][0]*modes[i][1]*cpp;
        int h=registry_claim(RES_MMIO,fb->phys,fb->phys+bytes,"fbdev",false);
        if(h<0)fprintf(stderr,"next mode %ux%u claim=%d resident=%u\n",modes[i][0],modes[i][1],h,resident_claims());
        assert(h>=0 && !registry_activate(h,claims[h].generation));
        claims[h].state=RS_QUIESCING;assert(!registry_release(h,claims[h].generation));
    }
    fb->handle=registry_claim(RES_MMIO,fb->phys,fb->phys+fb->size,"fbdev",false);
    assert(fb->handle>=0);fb->generation=claims[fb->handle].generation;
    assert(!registry_activate(fb->handle,fb->generation));
}
static void production_quarantine(const char *reason) { uc_engine_quarantine(bound_engine,reason); }
static int refused_close(void *ctx) { return render3d_close(ctx); }
/* Review r6 finding 1 seams (ddx.c stop_home): on the quarantined engine a
 * foreign task and the stop task without its own idle proof are refused
 * the home-only flip(0), uc_ddx_resident_rows(0,0) and wait_vblank; the
 * idle-proven stop task is still refused any non-zero row. */
static void refused_home(struct uc_engine *e)
{
    assert(e->ops.flip(e,0,true)==-EOPNOTSUPP && e->ops.flip(e,0,false)==-EOPNOTSUPP);
    assert(uc_ddx_resident_rows(e,0,0)==-EOPNOTSUPP && e->ops.wait_vblank(e)==-EOPNOTSUPP);
}
static int refused_home_probe(void *ctx)
{ struct uc_engine *e=ctx;assert(fbdev_stop_task() && !e->cpu_safe);refused_home(e);return -1; }
static int refused_row_probe(void *ctx)
{
    struct uc_engine *e=ctx;const struct fb_device *fb=e->fb;
    assert(fbdev_stop_task() && e->cpu_safe && fb);
    assert(e->ops.flip(e,fb->height,false)==-EOPNOTSUPP && e->ops.flip(e,fb->height,true)==-EOPNOTSUPP);
    assert(uc_ddx_resident_rows(e,fb->height,fb->height*2+1)==-EOPNOTSUPP);
    return -1;
}
/* The presenter's offscreen request claims the resident band (driver.c
 * resident_rows -> resident_heap_rows -> uc_ddx_resident_rows): the largest
 * free VRAM interval below the DDX's EXA row limit (resident_max_rows, 2047
 * from the upstream EXA maxY). The XvMC cases then scan out from it. At 16
 * bpp that limit (2047 * 1280 = 0x27fb00) lies inside the DDX's 2 MiB BO at
 * 0xde070..0x2de070 that follows the front buffer and its first BOs, so the
 * production heap finds no interval and refuses (measured; no claim, no
 * mapping), which the 16 bpp run asserts. */
static void claim_band(const struct accel_ops *ops,struct uc_engine *e,const struct fb_device *fb,bool scanout)
{
    uint32_t first=0,end=ops->offscreen(ops->ctx,&first);
    if(fb->bpp==16) {
        assert(e->resident_max_rows==2047 && (uint64_t)e->resident_max_rows*fb->pitch<0x2de070u);
        assert(!end && !resident_claims() && !chrome_driver_resident_live());
        return;
    }
    assert(end>first+fb->height && first>=fb->height && resident_claims()==1 && chrome_driver_resident_live());
    if(scanout)assert(!ops->flip(ops->ctx,first,true) && scanout_origin());
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    unsigned bpp=argc==2 && !strcmp(argv[1],"desktop16")?16:32,cpp=bpp/8;
    unsigned baseline=active_claims();
    g_boot.display.vram_bytes=8u<<20;
    struct fb_device fb={.present=true,.mode_id=bpp==16?0x111:0x112,.phys=0xe0000000,
        .mapped=uc_replay_native_vram(),.size=640*480*cpp,.pitch=640*cpp,.width=640,.height=480,.bpp=bpp,
        .red_pos=16,.red_size=8,.green_pos=8,.green_size=8,.blue_size=8};
    if(bpp==16){fb.red_pos=11;fb.red_size=5;fb.green_pos=5;fb.green_size=6;fb.blue_size=5;}
    fb.handle=registry_claim(RES_MMIO,fb.phys,fb.phys+fb.size,"fbdev",false);
    fb.generation=claims[fb.handle].generation;assert(!registry_activate(fb.handle,fb.generation));
    user_arena_map();wgl_frame=&fb;pixels=fb.mapped;
    /* A fresh DDX for each client and stop entry, with all lifetime
     * baselines checked after teardown. No post-fault engine reset. */
    for(unsigned entry=0;entry<4;entry++)for(unsigned media=0;media<2;media++) {
        uc_replay_platform_init();
        uc_replay_platform_memory(recovery_pool,sizeof(recovery_pool),RECOVERY_POOL_BASE);
        /* The production adapter: register BAR claim and map, the DDX
         * start, the pixel probe and the resident heap (driver.c activate). */
        bound_engine=chrome_driver_engine();
        struct uc_engine *e=chrome_driver_activate(&fb,&functions[3],8u<<20);
        assert(e==bound_engine && e->active && e->ops.stop && e->ops.offscreen && e->ops.resident_release);
        e->drm_map_create=sarea_create;e->drm_map_control=sarea_control;e->drm_map_close=sarea_close;
        /* The input status register alternates outside/inside vertical
         * retrace, so the DDX flip's wait (chrome_port_wait_vblank) of the
         * band scanout and of the resident release's flip(0) completes. */
        resident_retrace=true;retrace_reads=0;
        driver_stop=e->ops.stop;
        struct accel_ops ops=e->ops;ops.stop=production_stop;
        chrome_recovery_init(&fb,&ops,production_quarantine);
        /* The presenter's offscreen request (claim_band): the Mesa cases
         * before the 3D heap, the XvMC cases after their surface BOs (a
         * video already playing). */
        if(!media)claim_band(&ops,e,&fb,false);
        unsigned end=fb.size;
        for(unsigned i=0;i<claim_count;i++)if(claims[i].state==RS_ACTIVE && claims[i].type==RES_MMIO &&
            claims[i].start>=fb.phys && claims[i].end<=fb.phys+(8u<<20) && end<claims[i].end-fb.phys)
            end=claims[i].end-fb.phys;
        end=(end+4095u)&~4095u;
        struct uc3d_device d={.engine=e,.generation=e->generation,.mode_width=640,.mode_height=480,
            .heap={end,(8u<<20)-end},.mesa_chipset=0x3108,
            .qualified=true,.fullsize_qualified=true,.perspective_qualified=true,
            .memory={e,mem_read,mem_write,mem_enter,mem_leave,mem_valid}};
        assert(!chrome_wgl_baseline(&d));
        if(!media) {
            int heap=registry_claim(RES_MMIO,fb.phys+end,fb.phys+(8u<<20),"unichrome-3d",false);
            assert(heap>=0 && !registry_activate(heap,claims[heap].generation));
            live_aliases++; /* kernel mapping service lends the existing VRAM */
            chrome_owner_device(&d,pixels+end,heap,claims[heap].generation);
        } else chrome_owner_device(&d,NULL,-1,0); /* media uses DDX BOs */
        struct render3d_backend backend=*uc3d_backend();backend.qualified=model_qualified;
        wgl_service=calloc(1,sizeof(*wgl_service));assert(wgl_service);
        wgl_service->backend=&backend;wgl_service->device=&d;wgl_service->admission=true;
        wgl_service->generation=e->generation;wgl_service->heap_first=end;wgl_service->heap_end=8u<<20;
        wgl_service->host=(struct render3d_host){.alloc=host_allocate,.free=host_free};d.consumer=wgl_service;
        struct media_exchange m;
        if(media) {
            media_open(&m,false);xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
            uint32_t surface;media_context(&m,&surface);
            claim_band(&ops,e,&fb,true);
        } else {
            /* The WGL loader's DRM OPEN of the lease (sdk/mesa/device.c):
             * a live kernel Mesa client (mesa_owner.c, its VIA DRM file).
             * Its user library stays out of process. fx-chromefin part 14:
             * after this retirement the library's next request is refused
             * (EACCES), its device is lost and reopened on the lease
             * (cm_device_follow, UniChrome rebound); that side is
             * mesa_unichrome_wgl_test.c lost_device, and its SAREA view's
             * revocation drm_shared_map_test.c. */
            struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,
                .token=11,.generation=fb.generation,.width=128,.height=128,
                .format=bpp,.levels=bpp==16?16:24,.bytes=sizeof(struct ciuki_drm_info)};
            struct ciuki_drm_info info;
            assert(!drm_model_dispatch(wgl_service,10,&a,&info,&fb,true));
        }
        assert(wgl_service->drm && d.consumer==wgl_service);
        /* Original CloseScreen -> LeaveVT creates and retires its own
         * pinned snapshot through production dma_alloc/dma_free. */
        assert(!VIAPTR(xddx_current->current->scrn)->driOffScreenSave);
        if(entry==0)chrome_recovery_begin(); /* actual batch_recovery quarantines */
        else uc_engine_quarantine(e,"batch completion failure");
        assert(e->quarantined && !e->active);
        /* Idle proof alone never grants a foreign task the stop exception. */
        assert(!uc_engine_quiesce(e) && e->cpu_safe);
        chrome_recovery_foreign(true);
        assert(render3d_close(wgl_service)<0 && wgl_service->drm && d.consumer==wgl_service);
        refused_home(e); /* review r6 finding 1 seam: a foreign task */
        chrome_recovery_foreign(false);
        e->cpu_safe=false;chrome_recovery_stop_probe(refused_close,wgl_service);
        chrome_recovery_stop_probe(refused_home_probe,e); /* the stop task without cpu_safe */
        e->cpu_safe=true;chrome_recovery_stop_probe(refused_row_probe,e); /* idle-proven: row 0 only */
        assert(e->cpu_safe && e->quarantined && !e->active);
        assert(wgl_service->drm && d.consumer==wgl_service && !d.lost);
        if(entry==0)chrome_recovery_finish();
        else if(entry==1) {
            /* fx-recland: on the integration fbdev_accel_recover first runs
             * fx-chromerec's certified live recovery (recover_live) of the
             * production VIA owner. This quarantine has no hardware fault, so
             * the certificate passes: the client, its device and the 3D
             * service are kept and the engine is active again. The lifetime
             * then ends through the quarantined stop of entry 2. */
            chrome_recovery_quarantine();
            assert(wgl_service->drm && d.consumer==wgl_service && !d.lost);
            assert(e->drm && e->active && !e->quarantined && e->cpu_safe);
            uc_engine_quarantine(e,"batch completion failure");
            assert(!uc_engine_quiesce(e) && e->cpu_safe);
            chrome_recovery_mode();
            printf("production %s: certified VIA recovery keeps the live client, quarantined stop afterwards PASS\n",
                media?"XvMC":"Mesa");
        }
        else if(entry==3) {
            /* fx-recland: the same live recovery with a failed certificate
             * (no recovery copy: fault openchrome_recovery_pixels latched,
             * fx-chromerec Part 4). fbdev contains the CPU-safe owner and
             * runs the ordinary stop (fx-chromerec: a failed certificate
             * never bypasses it). The stop task's sync answers the recorded
             * idle proof and its home-only resident release takes the
             * register-only path (ddx.c stop_failed_home): the faulted
             * server refuses AdjustFrame, and a refused sync used to clear
             * cpu_safe, failing the stop and leaving the CPU desktop unable
             * to draw. */
            recovery_skip_copy=true;
            chrome_recovery_quarantine();
            recovery_skip_copy=false;
            chrome_recovery_cpu_present();
            printf("production %s: failed VIA certificate, contained CPU owner, ordinary stop completes, CPU presents PASS\n",
                media?"XvMC":"Mesa");
        }
        else chrome_recovery_mode();
        assert(!wgl_service->drm && !d.consumer && !d.lost && !host_blocks);
        assert(!wgl_entered && !wgl_mapped && !fb_held && fb_enters==fb_leaves);
        assert(!e->drm && !e->active && e->cpu_safe && e->quarantined);
        /* Review r6 finding 1: the idle-proven stop task ran the home-only
         * resident release; CloseScreen's restore and the release left
         * scanout at row 0. */
        assert(!resident_claims() && !chrome_driver_resident_live() && !scanout_origin() && retrace_reads>=2);
        resident_retrace=false;
        assert(!recovery_live_pages && !recovery_pins && !dix_clients());
        free(wgl_service);wgl_service=NULL;chrome_owner_device(NULL,NULL,-1,0);xvmc_storage_model=false;
        chrome_driver_exit();
        assert(active_claims()==baseline+1 && !live_aliases && !reserved_windows);
        /* Every larger mode's frame claim is admitted after the stop. */
        larger_modes(&fb,cpp);
        assert(active_claims()==baseline+1);
        uc_replay_platform_finish();
        printf("production %s %s: foreign/unsafe close refused; full client/DDX/transport and resident stop; larger modes admitted; lifetime baseline PASS\n",
            entry==0?"batch recovery":entry==1?"quarantine recovery":entry==3?"failed certificate":
            "quarantined mode change",media?"XvMC":"Mesa");
    }
    assert(production_stops==8);
    assert(!registry_quiesce(fb.handle,fb.generation,retired_idle));
    assert(!registry_release(fb.handle,fb.generation) && active_claims()==baseline);
    assert(!munmap(user_arena,USER_ARENA));user_arena=NULL;
    printf("production platform teardown %u bpp: real fbdev, VIA authority/master/transport, XvMC/Mesa, owner and DDX stop PASS\n",bpp);
    return 0;
}
