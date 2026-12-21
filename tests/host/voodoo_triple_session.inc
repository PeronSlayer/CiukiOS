/* SPDX-License-Identifier: GPL-2.0-only
 * Complete original Glide 2/3 open, clear, swap, region/raw-read and close.
 * Compiled in the sandbox; i386 execution is a lead gate. */
static void scenario_triple(void)
{
#ifdef CIUKI_GLIDE2
    vm_init(&m,CHIP_CVG,DAC_ICS,4,2,4,4);
    struct voodoo_io io={&m,vm_cfg_read,vm_cfg_write,vm_read,vm_write,vm_write16, vm_now, vm_delay, vm_lfb};
    const struct voodoo_display display={0,desk_acquire,desk_release};
    CHECK(!voodoo_owner_claim(&owner,&io,CHIP_CVG ? 2 : 1,2,&display));
    user_trap_host_voodoo(&owner,PID);
#else
    setup(4,2,4,4);
#endif
    unsigned char *w=window_map(); CHECK(w); if (!w) return;
    struct cm_voodoo_glide_io client={transport,w,CM_VOODOO_OPEN_FULLSCREEN,NULL};
    cm_voodoo_glide_bind(&client);
    grGlideInit(); grSstSelect(0);
    for (unsigned auxiliary=0;auxiliary<=(CHIP_CVG ? 1u : 0u);auxiliary++) {
        unsigned context=grSstWinOpen(0,GR_RESOLUTION_640x480,GR_REFRESH_60Hz,GR_COLORFORMAT_ARGB,
                                      GR_ORIGIN_UPPER_LEFT,3,auxiliary);
        CHECK(context); if (!context) break;
        CHECK(owner.board.ncol==3 && owner.board.naux==auxiliary);
        grDitherMode(GR_DITHER_DISABLE);
        grColorMask(FXTRUE,FXFALSE);
        grDepthBufferMode(GR_DEPTHBUFFER_DISABLE);
        grRenderBuffer(GR_BUFFER_BACKBUFFER);
        for (unsigned frame=0;frame<6;frame++) {
            uint32_t color=0x203040u+frame*0x101010u;
            uint16_t expected=(uint16_t)(((color>>8)&0xf800u)|((color>>5)&0x7e0u)|((color>>3)&31u));
            grBufferClear(color,0,0xffff); grBufferSwap(1);
#ifdef CIUKI_GLIDE2
            grSstIdle();
#else
            grFinish();
#endif
            uint16_t row[66]={0};
            CHECK(grLfbReadRegion(GR_BUFFER_FRONTBUFFER,31,10,66,1,sizeof(row),row));
            for (unsigned x=0;x<66;x++) CHECK(row[x]==expected);
            /* Glide3 cvg glfb.c:262-288 fails an application's raw read
             * lock of the third colour buffer (the tile-swap erratum that
             * grLfbReadRegion corrects); Glide2 cvg and SST-1 grant it, and
             * the reads below go to the board through the kernel's trap. */
#ifdef CIUKI_GLIDE2
            const bool raw=true;
#else
            const bool raw=!(CHIP_CVG && m.displayed==2u);
#endif
            GrLfbInfo_t info={0}; info.size=sizeof(info);
            CHECK(grLfbLock(GR_LFB_READ_ONLY,GR_BUFFER_FRONTBUFFER,GR_LFBWRITEMODE_565,
                            GR_ORIGIN_UPPER_LEFT,FXFALSE,&info)==(raw ? FXTRUE : FXFALSE));
            if (raw && info.lfbPtr) {
                const uint16_t *pixels=(const void *)((const char *)info.lfbPtr+10u*info.strideInBytes);
                for (unsigned x=31;x<97;x++) CHECK(pixels[x]==expected);
                CHECK(grLfbUnlock(GR_LFB_READ_ONLY,GR_BUFFER_FRONTBUFFER));
            }
        }
        safety("triple");
#ifdef CIUKI_GLIDE2
        grSstWinClose();
#else
        grSstWinClose(context);
#endif
        CHECK(owner.state==VOODOO_IDLE);
    }
    grGlideShutdown(); cm_voodoo_glide_bind(NULL);
    munmap(w,CM_VOODOO_GLIDE_WINDOW_BYTES); vm_free(&m);
}
