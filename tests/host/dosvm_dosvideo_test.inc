/* Physical Savage-like inventory and the original Quake/Warcraft II call
 * order, through the production DOS VBE/VDD code. No title payload.
 * SPDX-License-Identifier: GPL-2.0-only */
static struct v86_frame dosvideo_call(struct dosvm *v,unsigned ax,unsigned bx,unsigned cx,unsigned dx)
{
    struct v86_frame f=vf(ax,bx,cx,dx);f.es=0x2000;
    CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x004F);
    return f;
}
static void test_dosvideo(void)
{
    struct ciuki_boot_info saved=g_boot;
    window_fixtures();edid_inventory=true;fs_vbe_available=true;
    fs_vbe_passthrough=true;fs_direct_available=true;fs_direct_phys=0xE8000000;fs_direct_cache=0;
    fs_direct_mmio=calloc(1,DOS_VBE_BYTES);CHECK(fs_direct_mmio);
    memset(&g_boot.display,0,sizeof(g_boot.display));
    g_boot.flags|=CBI_F_VBE_CTRL_VALID;
    g_boot.display.tag=CBI_DISPLAY_TAG;g_boot.display.vbe_version=0x200;
    g_boot.display.vram_bytes=DOS_VBE_BYTES;
    g_boot.panel_width=1024;g_boot.panel_height=768;g_boot.vbe_mode=0x118;
    const struct ciuki_boot_display_mode modes[]={
        {0x101,640,480,8,640,1,0},{0x111,640,480,16,1280,1,0},{0x112,640,480,32,2560,1,0},
        {0x103,800,600,8,800,1,0},{0x114,800,600,16,1600,1,0},{0x115,800,600,32,3200,1,0},
        {0x105,1024,768,8,1024,1,0},{0x117,1024,768,16,2048,1,0},{0x118,1024,768,32,4096,1,0},
        /* A duplicate tuple with a distinct OEM ID in the old synthetic
         * range must keep its identity. A padded pitch must survive too. */
        {0x160,1024,768,8,1024,1,0},{0x120,640,480,8,672,1,0},
        {0x130,640,480,8,640,0,0},
        {0x11B,1280,1024,32,5120,1,0}
    };
    memcpy(g_boot.display.modes,modes,sizeof(modes));g_boot.display.mode_count=ARRAY_SIZE(modes);
    struct dosvm *v;CHECK(!dosvm_create(0,&v));struct dosvm_key key=dosvm_key(v);
    CHECK(v->vbe_bytes==4u*1024*1024); /* off-panel modes reserve no VM RAM */
    v->owner_pid=10;fs_expected_owner=v;
    CHECK(dosvm_input_focus(key,false));
    uint8_t info[512];CHECK(!dosvm_write(v,0x20000,"VBE2",4));
    (void)dosvideo_call(v,0x4F00,0,0,0);
    CHECK(!v->fullscreen && !dosvm_read(v,0x20000,info,512));
    uint32_t list=vm_far(vm_u32(info+14));unsigned n=0;
    for (;n<256;n++) {
        uint16_t id;CHECK(!dosvm_read(v,list+2*n,&id,2));
        if (id==0xFFFF) break;
        CHECK(id<=0x13);
    }
    CHECK(n==10);
    struct v86_frame f=vf(0x4F02,0x4101,0,0);
    CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x014F && !v->vbe_mode);
    /* fx-accfail: VBE discovery from a focused window never takes the screen.
     * Shadow Warrior asks at two points of its start and stays in text mode
     * for its whole load (GAME.C InitGame: the second is getvalidvesamodes
     * before Set_GameMode); the entry at discovery put that text screen
     * full screen. The window is answered with the inventory of the full screen
     * that the first VESA mode set enters: Quake enumerates once, before it
     * ever issues 4F02h (vid_ext.c VID_InitExtra). */
    CHECK(!dosvm_fullscreen_admissible(key));
    CHECK(dosvm_input_focus(key,true));v->fullscreen_parked=true;
    CHECK(dosvm_fullscreen_admissible(key));
    unsigned begins=fs_begins,firmware=0;
    for (unsigned k=0;k<ARRAY_SIZE(fs_bios_calls);k++) firmware+=fs_bios_calls[k];
    f=vf(0x4F00,0,0,0);f.es=0xF000;
    CHECK(dosvm_vbe_bios(v,&f)==-EFAULT && !v->fullscreen && fs_begins==begins);
    CHECK(!dosvm_write(v,0x20000,"VBE2",4));
    (void)dosvideo_call(v,0x4F00,0,0,0);
    CHECK(!v->fullscreen && !fullscreen_owner && fs_begins==begins && !dosvm_read(v,0x20000,info,512));
    CHECK(vm_u16(info+4)==0x200 && vm_u32(info+14)!=vm_u32(g_boot.vbe_ctrl+14));
    list=vm_far(vm_u32(info+14));
    static uint8_t ahead[16][256];CHECK(ARRAY_SIZE(modes)<=ARRAY_SIZE(ahead));
    for (n=0;n<ARRAY_SIZE(modes)-1;n++) {
        uint16_t id;CHECK(!dosvm_read(v,list+2*n,&id,2) && id==modes[n].id);
        (void)dosvideo_call(v,0x4F01,0,id,0);
        CHECK(!v->fullscreen && !dosvm_read(v,0x20000,info,256));memcpy(ahead[n],info,256);
        CHECK(vm_u16(info+18)==modes[n].width && vm_u16(info+20)==modes[n].height &&
              vm_u16(info+16)==modes[n].pitch && info[25]==modes[n].bpp &&
              vm_u32(info+40)==(modes[n].linear ? DOS_VBE_PHYS : 0));
        CHECK((vm_u16(info)&0x1F9B)==(modes[n].linear ? 0x009B : 0x001B)); /* no VBE 3.0 bit promised ahead */
        /* Original Quake maps four MiB once per indexed mode, before a
         * mode set. All references share one stable VM address. */
        if (info[25]==8 && modes[n].linear) {
            v->dpmi.clients=1;
            f=vf(0x0800,DOS_VBE_PHYS>>16,0,0);f.tf.esi=64;
            CHECK(!dosvm_vbe_map(v,&f,0x0800));
            CHECK((((uint32_t)(uint16_t)f.tf.ebx<<16)|(uint16_t)f.tf.ecx)==v->vbe_buffer.base);
        }
    }
    uint16_t end;CHECK(!dosvm_read(v,list+2*n,&end,2) && end==0xFFFF);
    /* The off-panel mode is in no list and has no answer ahead either. */
    f=vf(0x4F01,0,modes[ARRAY_SIZE(modes)-1].id,0);f.es=0x2000;
    CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x014F);
    /* The protected-mode table is ROM data: answered as while discovery held the screen. */
    f=dosvideo_call(v,0x4F0A,0,0,0);
    CHECK(f.es==0xF000 && (uint16_t)f.tf.edi==DOSVM_VBE_PM_TABLE && (uint16_t)f.tf.ecx==sizeof(vbe_pm_table));
    /* A function with VM display state still needs the adapter. */
    f=vf(0x4F05,0x0100,0,0);CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x014F);
    /* Shadow Warrior: the second enumeration, then BIOS mode 13h for the
     * logo. No VBE call transferred the display or reached the firmware. */
    CHECK(!dosvm_write(v,0x20000,"VBE2",4));
    (void)dosvideo_call(v,0x4F00,0,0,0);(void)dosvideo_call(v,0x4F01,0,modes[0].id,0);
    f=vf(0x13,0,0,0);CHECK(!dosvm_vga_bios(v,&f) && !v->vbe_mode);
    f=vf(0x03,0,0,0);CHECK(!dosvm_vga_bios(v,&f));
    unsigned asked=0;for (unsigned k=0;k<ARRAY_SIZE(fs_bios_calls);k++) asked+=fs_bios_calls[k];
    CHECK(!v->fullscreen && !fullscreen_owner && fs_begins==begins && asked==firmware && !v->fullscreen_refusals);
    uint32_t address=v->vbe_buffer.base;
    for (n=0;n<ARRAY_SIZE(modes)-1;n++) {
        (void)dosvideo_call(v,0x4F02,(modes[n].linear ? 0x4000 : 0)|modes[n].id,0,0);
        /* The first VESA mode set is the request for the adapter. */
        CHECK(v->fullscreen && fullscreen_owner==v && fs_begins==begins+1);
        CHECK(v->vbe_mode==modes[n].id && v->vbe_pitch==modes[n].pitch &&
              v->vbe_buffer.base==address && v->vbe_hardware);
        if (!modes[n].linear) {
            CHECK(!v->vbe_direct.pages);
            f=vf(0x4F02,0x4000|modes[n].id,0,0);
            CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x014F);
        }
    }
    /* What the window was told ahead is what the firmware confirms in full
     * screen: layout, memory model, image pages, linear buffer, pitches. The
     * VBE 3.0 attribute bits and the pixel clock limit come only from the
     * firmware call (D8-D12 and offset 62). */
    for (n=0;n<ARRAY_SIZE(modes)-1;n++) {
        (void)dosvideo_call(v,0x4F01,0,modes[n].id,0);
        CHECK(!dosvm_read(v,0x20000,info,256));
        CHECK((vm_u16(info)&0x00DF)==(vm_u16(ahead[n])&0x00DF) && !memcmp(info+2,ahead[n]+2,60));
    }
    /* Warcraft II: 101h linear -> 13h -> 101h banked -> 13h -> 101h
     * linear. Verify precision, stride, bank addressing, offscreen page
     * flip, and that old borrowed VRAM never becomes a bank's RAM frame. */
    const unsigned sequence[]={0x4101,0x13,0x101,0x13,0x4101};
    for (unsigned i=0;i<ARRAY_SIZE(sequence);i++) {
        if (sequence[i]==0x13) {
            f=vf(0x13,0,0,0);CHECK(!dosvm_vga_bios(v,&f));
            CHECK(!v->vbe_mode && !v->vbe_direct.pages && !v->vbe_hardware);
            continue;
        }
        (void)dosvideo_call(v,0x4F02,sequence[i],0,0);
        CHECK(v->vbe_pitch==640 && !v->vbe_start && v->vga.dac_bits==6 && fs_dac_bits==6);
        if (!(sequence[i]&0x4000)) {
            int pin=dosvm_fullscreen_vbe_begin(v);CHECK(pin==1);
            f=vf(0x4F05,0,0,1);CHECK(!vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x004F);
            CHECK(v->vbe_bank==1 && v->vbe_bank_mapped==0); /* old-code control */
            dosvm_fullscreen_vbe_end(v,pin);
            (void)dosvideo_call(v,0x4F05,0,0,0);
            unsigned mode_calls=fs_mode_sets,bios_calls=0;
            for (unsigned k=0;k<ARRAY_SIZE(fs_bios_calls);k++) bios_calls+=fs_bios_calls[k];
            for (unsigned frame=0;frame<12;frame++) {
                for (unsigned bank=0;bank<5;bank++) {
                    (void)dosvideo_call(v,0x4F05,0,0,bank);
                    vbe_window_maps(v,bank); /* inspect actual native PTEs */
                    unsigned bytes=bank==4 ? 640*480-4*65536 : 65536;
                    for (unsigned off=0;off<bytes;off+=PAGE_SIZE) {
                        vbe_window_store(v,off,(uint8_t)(frame*5+bank+1));
                        unsigned n=bytes-off;if (n>PAGE_SIZE) n=PAGE_SIZE;
                        memset(P2V(as_lookup(&v->as,0xA0000+off,0)),frame*5+bank+1,n);
                    }
                }
                CHECK(dosvm_vbe_flush(v,false)>=0);
                for (unsigned bank=0;bank<5;bank++) {
                    unsigned bytes=bank==4 ? 640*480-4*65536 : 65536;
                    for (unsigned off=0;off<bytes;off++)
                        CHECK(fs_direct_mmio[bank*65536+off]==(uint8_t)(frame*5+bank+1));
                }
            }
            unsigned after=0;for (unsigned k=0;k<ARRAY_SIZE(fs_bios_calls);k++) after+=fs_bios_calls[k];
            CHECK(fs_mode_sets==mode_calls && after==bios_calls);
            puts("PASS fx-dosvideo FMV: 12 complete 640x480 frames, five native PTE banks per frame, every pixel checked; 60 virtual bank changes, zero firmware calls/mode sets");
            /* No mode set, firmware call or physical bank I/O per FMV bank;
             * one virtual 4F05h per bank, native stores for every pixel. */
        }
        unsigned offset=640*480+640*17+37;uint8_t pixel=93;
        if (!(sequence[i]&0x4000)) {
            (void)dosvideo_call(v,0x4F05,0,0,offset/65536);
            CHECK(!dosvm_write(v,0xA0000+offset%65536,&pixel,1));
        } else {
            CHECK(!dosvm_write(v,address+offset,&pixel,1));
            *vbe_pte(v,offset/PAGE_SIZE)|=PTE_D;
        }
        (void)dosvideo_call(v,0x4F07,0,0,480);
        CHECK(v->vbe_start==640*480 && fs_direct_mmio[offset]==pixel);
        (void)dosvideo_call(v,0x4F08,0x0800,0,0);
        CHECK(v->vga.dac_bits==8 && fs_dac_bits==8);
        uint8_t palette[]={0x29,0x83,0xE7,0};CHECK(!dosvm_write(v,0x20000,palette,4));
        (void)dosvideo_call(v,0x4F09,0,1,pixel);
        CHECK(fs_card.dac[pixel][0]==0xE7 && fs_card.dac[pixel][1]==0x83 && fs_card.dac[pixel][2]==0x29);
    }
    CHECK(!dosvm_fullscreen_leave(key,false));
    v->dpmi.clients=0;destroy(v,true);empty();
    free(fs_direct_mmio);fs_direct_mmio=NULL;fs_direct_available=fs_vbe_passthrough=false;
    fs_expected_owner=NULL;edid_inventory=false;g_boot=saved;
    puts("PASS fx-dosvideo: physical IDs/duplicate tuples/padded stride, panel admission, VGA-only unfocused window, windowed discovery answered ahead with the full-screen inventory and no display transfer (fx-accfail), full screen at the first VESA mode set, Quake pre-mode 4-MiB maps, every mode set, Warcraft II 101h/13h bank/LFB/page/palette sequence");
}
