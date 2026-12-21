/* Complete production quarantine -> idle -> client -> DDX -> transport
 * teardown, over real fbdev recovery. No predicate copied from production.
 * SPDX-License-Identifier: MIT */
#include "src/kernel/drivers/video/unichrome/via_platform.h"
void uc_replay_platform_init(void);
void uc_replay_platform_memory(void *,size_t,uint32_t);
void uc_replay_platform_finish(void);
static unsigned production_stops;
static int production_stop(void *ctx)
{
    assert(ctx==bound_engine && fbdev_stop_task());
    int e=bound_engine->ops.sync(ctx);
    const char *stage="sync";
    if(!e){stage="owner";e=uc3d_owner_stop(bound_engine);}
    if(!e){stage="ddx";e=bound_engine->ops.stop(ctx);} /* includes unbind */
    if(e)fprintf(stderr,"production stop stage=%s error=%d safe=%d reason=%s fault=%s\n",stage,e,
        bound_engine->cpu_safe,bound_engine->reason?bound_engine->reason:"none",
        xddx_current && xddx_current->fault?xddx_current->fault:"none");
    if(!e)production_stops++;
    return e;
}
static void production_quarantine(const char *reason) { uc_engine_quarantine(bound_engine,reason); }
static int refused_close(void *ctx) { return render3d_close(ctx); }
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
    struct uc_io io={NULL,io_read,engine_write,indexed,now,drain,valid,indexed_write};
    user_arena_map();wgl_frame=&fb;pixels=fb.mapped;
    /* A fresh DDX for each client and stop entry, with all lifetime
     * baselines checked after teardown. No post-fault engine reset. */
    for(unsigned entry=0;entry<3;entry++)for(unsigned media=0;media<2;media++) {
        uc_replay_platform_init();
        uc_replay_platform_memory(recovery_pool,sizeof(recovery_pool),RECOVERY_POOL_BASE);
        struct uc_engine e={0};bound_engine=&e;
        assert(!uc_ddx_start(&e,&functions[3],&fb,&io,(uint8_t *)registers,8u<<20));
        assert(!uc_ddx_probe(&e));
        e.drm_map_create=sarea_create;e.drm_map_control=sarea_control;e.drm_map_close=sarea_close;
        struct accel_ops ops=e.ops;ops.stop=production_stop;
        chrome_recovery_init(&fb,&ops,production_quarantine);
        unsigned end=fb.size;
        for(unsigned i=0;i<claim_count;i++)if(claims[i].state==RS_ACTIVE && claims[i].type==RES_MMIO &&
            claims[i].start>=fb.phys && claims[i].end<=fb.phys+(8u<<20) && end<claims[i].end-fb.phys)
            end=claims[i].end-fb.phys;
        end=(end+4095u)&~4095u;
        struct uc3d_device d={.engine=&e,.generation=e.generation,.mode_width=640,.mode_height=480,
            .heap={end,(8u<<20)-end},.mesa_chipset=0x3108,
            .qualified=true,.fullsize_qualified=true,.perspective_qualified=true,
            .memory={&e,mem_read,mem_write,mem_enter,mem_leave,mem_valid}};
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
        wgl_service->generation=e.generation;wgl_service->heap_first=end;wgl_service->heap_end=8u<<20;
        wgl_service->host=(struct render3d_host){.alloc=host_allocate,.free=host_free};d.consumer=wgl_service;
        struct media_exchange m;
        if(media) {
            media_open(&m,false);xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
            uint32_t surface;media_context(&m,&surface);
        } else {
            /* The WGL loader's DRM OPEN of the lease (sdk/mesa/device.c):
             * a live kernel Mesa client (mesa_owner.c, its VIA DRM file).
             * Its user library stays out of process: upstream UniChrome
             * Mesa has no lost-device path, so after this retirement the
             * application's next flush ends it (via_ioctl.c fire_buffer). */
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
        else uc_engine_quarantine(&e,"batch completion failure");
        assert(e.quarantined && !e.active);
        /* Idle proof alone never grants a foreign task the stop exception. */
        assert(!uc_engine_quiesce(&e) && e.cpu_safe);
        chrome_recovery_foreign(true);
        assert(render3d_close(wgl_service)<0 && wgl_service->drm && d.consumer==wgl_service);
        chrome_recovery_foreign(false);
        e.cpu_safe=false;chrome_recovery_stop_probe(refused_close,wgl_service);
        assert(wgl_service->drm && d.consumer==wgl_service && !d.lost);
        if(entry==0)chrome_recovery_finish();
        else if(entry==1)chrome_recovery_quarantine();
        else chrome_recovery_mode();
        assert(!wgl_service->drm && !d.consumer && !d.lost && !host_blocks);
        assert(!wgl_entered && !wgl_mapped && !fb_held && fb_enters==fb_leaves);
        assert(!e.drm && !e.active && e.cpu_safe && e.quarantined);
        assert(!recovery_live_pages && !recovery_pins && !dix_clients());
        free(wgl_service);wgl_service=NULL;chrome_owner_device(NULL,NULL,-1,0);xvmc_storage_model=false;
        uc_ddx_module_release();
        assert(active_claims()==baseline+1 && !live_aliases && !reserved_windows);
        uc_replay_platform_finish();
        printf("production %s %s: foreign/unsafe close refused; full client/DDX/transport stop; lifetime baseline PASS\n",
            entry==0?"batch recovery":entry==1?"quarantine recovery":"quarantined mode change",media?"XvMC":"Mesa");
    }
    assert(production_stops==6);
    assert(!registry_quiesce(fb.handle,fb.generation,retired_idle));
    assert(!registry_release(fb.handle,fb.generation) && active_claims()==baseline);
    assert(!munmap(user_arena,USER_ARENA));user_arena=NULL;
    printf("production platform teardown %u bpp: real fbdev, VIA authority/master/transport, XvMC/Mesa, owner and DDX stop PASS\n",bpp);
    return 0;
}
