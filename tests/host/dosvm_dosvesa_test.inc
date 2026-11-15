/* Build/DOS4GW and Quake-style VBE sequences on the production VM.
 * All cards, palettes and image bytes here are synthetic. */
static struct v86_frame vesa_call(struct dosvm *v,unsigned ax,unsigned bx,unsigned cx,unsigned dx)
{
    struct v86_frame f=vf(ax,bx,cx,dx); f.es=0x2000;
    CHECK(!dosvm_vga_bios(v,&f));
    CHECK((uint16_t)f.tf.eax==0x004F);
    return f;
}
static void test_dosvesa(void)
{
    struct ciuki_boot_info saved=g_boot;
    CHECK(!edid_inventory);
    memset(&g_boot.display,0,sizeof(g_boot.display));
    g_boot.display.tag=CBI_DISPLAY_TAG; g_boot.display.mode_count=4;
    const struct ciuki_boot_display_mode modes[]={
        {0x105,1024,768,8,1024,1,0},{0x116,1024,768,15,2048,1,0},
        {0x117,1024,768,16,2048,1,0},{0x118,1024,768,32,4096,1,0}
    };
    memcpy(g_boot.display.modes,modes,sizeof(modes));
    g_boot.panel_width=1024; g_boot.panel_height=768; g_boot.vbe_mode=0x118;
    edid_inventory=true;
    window_fixtures(); fs_vbe_available=true; fs_direct_available=false;
    struct dosvm *v; CHECK(!dosvm_create(0,&v));
    struct dosvm_key key=dosvm_key(v); v->owner_pid=10; fs_expected_owner=v;
    CHECK(dosvm_input_focus(key,true)); v->fullscreen_parked=true;
    CHECK(!dosvm_write(v,0x20000,"VBE2",4));
    (void)vesa_call(v,0x4F00,0,0,0);
    uint8_t info[512]; CHECK(!dosvm_read(v,0x20000,info,sizeof(info)));
    CHECK(vm_u32(info+10)&1); /* switchable eight-bit DAC */
    unsigned total=vm_u16(info+18)*65536u;
    uint32_t list=vm_far(vm_u32(info+14));
    unsigned indexed=0,count=0;
    /* Like Build: inspect every advertised mode, not a hardcoded list. */
    for (;count<256;count++) {
        uint16_t id; CHECK(!dosvm_read(v,list+2*count,&id,2));
        if (id==0xFFFF) break;
        (void)vesa_call(v,0x4F01,0,id,0);
        CHECK(!dosvm_read(v,0x20000,info,256));
        if (id<0x100) continue;
        unsigned pitch=vm_u16(info+16),height=vm_u16(info+20);
        CHECK(vm_u16(info+50)==pitch && info[52]==info[29] && info[53]==info[29]);
        CHECK((unsigned)info[29]+1==total/((pitch*height+65535u)&~65535u));
        CHECK(!memcmp(info+31,info+54,8));
        if (info[25]==8 && (id==0x101 || id==0x103 || id==0x140)) indexed++;
    }
    CHECK(count<256 && indexed==3);
    const unsigned ids[]={0x101,0x103,0x140,0x141,0x142,0x143};
    for (unsigned n=0;n<ARRAY_SIZE(ids);n++) {
        const struct dos_video_mode *m=dos_video_mode(ids[n]);
        (void)vesa_call(v,0x4F02,0x4000|ids[n],0,0);
        /* DOS/4GW physical mapping, including a subregion and repeated maps. */
        v->dpmi.clients=1;
        struct v86_frame f=vf(0x0800,DOS_VBE_PHYS>>16,0,0);
        f.tf.esi=total>>16; CHECK(!dosvm_vbe_map(v,&f,0x0800));
        CHECK(((f.tf.ebx<<16)|(uint16_t)f.tf.ecx)==v->vbe_buffer.base);
        f=vf(0x0800,DOS_VBE_PHYS>>16,123,0); f.tf.edi=4096;
        CHECK(!dosvm_vbe_map(v,&f,0x0800));
        uint32_t sub=(f.tf.ebx<<16)|(uint16_t)f.tf.ecx; CHECK(sub==v->vbe_buffer.base+123);
        f=vf(0x0800,DOS_VBE_PHYS>>16,123,0); f.tf.edi=4096; CHECK(!dosvm_vbe_map(v,&f,0x0800));
        for (unsigned i=0;i<2;i++) {
            f=vf(0x0801,sub>>16,sub&65535,0); CHECK(!dosvm_vbe_map(v,&f,0x0801));
        }
        CHECK(dosvm_vbe_map(v,&f,0x0801)==1);
        f=vf(0x0800,0xFFFF,0xFFFF,0); f.tf.edi=4096; CHECK(dosvm_vbe_map(v,&f,0x0800)==1);
        f=vf(0x0801,v->vbe_buffer.base>>16,v->vbe_buffer.base&65535,0); CHECK(!dosvm_vbe_map(v,&f,0x0801));
        v->dpmi.clients=0;
        if (m->bpp==8) {
            (void)vesa_call(v,0x4F08,0x0800,0,0);
            uint8_t pal[]={0x19,0x83,0xE7,0}; CHECK(!dosvm_write(v,0x20000,pal,4));
            uint64_t before=g_ticks;
            (void)vesa_call(v,0x4F09,0x80,1,1); CHECK(g_ticks>before && g_ticks-before<=18);
            (void)vesa_call(v,0x4F09,1,1,1);
            CHECK(!dosvm_read(v,0x20000,info,4) && !memcmp(info,pal,4));
            /* Ports must have the same precision as the BIOS palette calls. */
            uint32_t value=2; CHECK(!dosvm_vga_port(v,0x3C8,1,true,&value,0));
            for (unsigned k=0;k<3;k++) { value=pal[2-k]; CHECK(!dosvm_vga_port(v,0x3C9,1,true,&value,0)); }
            CHECK(v->vga.dac[2][0]==0xE7 && v->vga.dac[2][1]==0x83 && v->vga.dac[2][2]==0x19);
        }
        struct v86_frame f6=vesa_call(v,0x4F06,1,0,0);
        CHECK((uint16_t)f6.tf.ebx==m->pitch && (uint16_t)f6.tf.edx==total/m->pitch);
        unsigned pixel=(m->bpp+7)/8, pitch=m->pitch+16;
        if (pitch>total/m->height) pitch=m->pitch;
        f6=vesa_call(v,0x4F06,2,pitch,0); CHECK((uint16_t)f6.tf.ebx==pitch);
        f6=vesa_call(v,0x4F06,3,0,0); CHECK((uint16_t)f6.tf.ebx>=pitch);
        f=vf(0x4F06,2,65535,0); CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x024F && v->vbe_pitch==pitch);
        unsigned page=pitch*m->height;
        if (2u*page+pixel<=total) {
            uint32_t red=m->bpp==8 ? 1 : m->bpp==15 ? 0x7C00 : m->bpp==16 ? 0xF800 : 0x00FF0000;
            for (unsigned y=0;y<2;y++) for (unsigned x=0;x<2;x++)
                vbe_test_store(v,page+pixel+y*pitch+x*pixel,&red,pixel);
            (void)vesa_call(v,0x4F07,0x80,1,m->height);
            struct v86_frame pos=vesa_call(v,0x4F07,1,0,0);
            CHECK((uint16_t)pos.tf.ecx==1 && (uint16_t)pos.tf.edx==m->height);
            struct ciuki_rect damage;
            CHECK(dosvm_vbe_capture(v,capture_row,frame_buffer,g_ticks,&damage)==1);
            CHECK(vm_u32(frame_buffer)==(m->bpp==8 ? 0xE78319 : 0xFF0000));
            unsigned previous=v->vbe_start;
            f=vf(0x4F07,0,0,65535); CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x014F && v->vbe_start==previous);
            /* An asynchronous flip remains pending until the next refresh. */
            (void)vesa_call(v,0x4F07,2,0,0); CHECK(v->vbe_flip_pending && v->vbe_start==previous);
            pos=vesa_call(v,0x4F07,4,0,0); CHECK(!(uint16_t)pos.tf.ecx);
            g_ticks+=(dos_video_frame_us(m)+999)/1000;
            pos=vesa_call(v,0x4F07,4,0,0); CHECK((uint16_t)pos.tf.ecx && !v->vbe_start);
            /* Banked and linear games see the same retained page. */
            (void)vesa_call(v,0x4F02,0x8000|ids[n],0,0);
            (void)vesa_call(v,0x4F05,0,0,(page+pixel)/65536);
            unsigned address; CHECK(dosvm_vbe_window(v,0xA0000+(page+pixel)%65536,&address));
            CHECK(!dosvm_read(v,address,info,pixel) && !memcmp(info,&red,pixel));
        }
    }
    /* A clear affects only the reported image pages, including their
     * 64 KiB padding. The unreported tail remains intact (VBE 02h). */
    (void)vesa_call(v,0x4F02,0x4101,0,0);
    uint8_t tail=0xA7,tail_read=0;
    vbe_test_store(v,v->vbe_bytes-1,&tail,1);
    (void)vesa_call(v,0x4F02,0x4101,0,0);
    CHECK(!dosvm_read(v,v->vbe_buffer.base+v->vbe_bytes-1,&tail_read,1) && tail_read==tail);
    /* VBE 3.0 CRTC and pixel clock; a rejected block must leave the mode
     * and all retained video bytes unchanged. */
    uint8_t timing[59]={0};
    vm_w16(timing,800);vm_w16(timing+2,656);vm_w16(timing+4,752);
    vm_w16(timing+6,525);vm_w16(timing+8,490);vm_w16(timing+10,492);
    timing[12]=12;vm_w32(timing+13,25175000);vm_w16(timing+17,5994);
    CHECK(!dosvm_write(v,0x20000,timing,59));
    (void)vesa_call(v,0x4F02,0x4901,0,0);
    CHECK(v->vbe_custom_crtc && v->vbe_frame_us==16683);
    struct v86_frame clock=vesa_call(v,0x4F0B,0,25175,0x101);
    CHECK(clock.tf.ecx==25175);
    timing[19]=1;CHECK(!dosvm_write(v,0x20000,timing,59));
    struct v86_frame bad=vf(0x4F02,0x4903,0,0);bad.es=0x2000;
    CHECK(!dosvm_vga_bios(v,&bad) && (uint16_t)bad.tf.eax==0x014F && v->vbe_mode==0x101);
    /* Opaque state uses ES:BX and 64-byte units; no framebuffer byte is
     * part of Function 04h. Restore the mode/pitch/start and DAC separately. */
    struct v86_frame state=vesa_call(v,0x4F04,0,15,0);
    CHECK((uint16_t)state.tf.ebx*64u>=sizeof(struct vbe_saved_state));
    (void)vesa_call(v,0x4F04,0x1000,15,1);
    (void)vesa_call(v,0x4F02,0x4103,0,0);
    (void)vesa_call(v,0x4F04,0x1000,15,2);
    CHECK(v->vbe_mode==0x101 && v->vbe_custom_crtc && v->vbe_frame_us==16683);
    /* Duke-style VGA startup logo, then VBE enumeration on the same lease. */
    (void)vesa_call(v,0x4F02,3,0,0);
    fs_native=true;CHECK(!dosvm_fullscreen_enter(key));
    fs_vbe_passthrough=true;
    unsigned native_begins=fs_begins,native_ends=fs_ends,probes=fs_bios_prepares;
    (void)vesa_call(v,0x4F00,0,0,0);
    (void)vesa_call(v,0x4F01,0,0x101,0);
    CHECK(v->fullscreen && !display_fullscreen_native() && fs_bios_prepares==probes+1 &&
        fs_begins==native_begins && fs_ends==native_ends);
    CHECK(!dosvm_fullscreen_leave(key,false));
    /* Quake-like indexed LFB: map, set pitch, draw two pages, flip while
     * fullscreen, Alt+Enter both ways, then restore text without losing C:. */
    (void)vesa_call(v,0x4F02,0x4101,0,0);
    fs_vbe_passthrough=true;fs_bios_pitch=fs_bios_start=fs_bios_pending=0;
    fs_direct_available=true; fs_direct_phys=0x300000; fs_direct_cache=0;
    CHECK(!dosvm_fullscreen_enter(key) && v->vbe_direct.pages && v->vbe_hardware);
    g_boot.display.vbe_version=0x300;
    memset(fs_bios_calls,0,sizeof(fs_bios_calls));
    (void)vesa_call(v,0x4F08,0x0800,0,0);
    CHECK(v->vga.dac_bits==8 && fs_dac_bits==8);
    fs_palette_writes=0;g_current=v->task;
    port_out(v,0x3C8,1,4);port_out(v,0x3C9,1,0xE7);port_out(v,0x3C9,1,0x83);port_out(v,0x3C9,1,0x19);
    g_current=&caller;
    CHECK(fs_palette_writes==3 && fs_palette_bytes[0]==0xE7 && fs_palette_bytes[1]==0x83 && fs_palette_bytes[2]==0x19);
    uint8_t physical_palette[]={0xC1,0x82,0x43,0};
    CHECK(!dosvm_write(v,0x20000,physical_palette,4));
    uint64_t retrace=g_ticks;(void)vesa_call(v,0x4F09,0x80,1,4);
    CHECK(g_ticks==retrace+17 && fs_bios_calls[9] && !fullscreen_busy && !v->fullscreen_hold);
    clock=vesa_call(v,0x4F0B,0,25175,0x101);CHECK(clock.tf.ecx==25175 && fs_bios_calls[11]);
    (void)vesa_call(v,0x4F01,0,0x101,0);CHECK(!dosvm_read(v,0x20000,info,256));
    CHECK((vm_u16(info)&0x400) && !(vm_u16(info)&0x1800));
    fs_bios_page_limit=1;
    (void)vesa_call(v,0x4F01,0,0x101,0);CHECK(!dosvm_read(v,0x20000,info,256));
    CHECK(!info[29] && !info[52] && !info[53] && !(vm_u16(info)&0x1C00));
    fs_bios_page_limit=0;
    unsigned available_bytes=v->vbe_hw_bytes;
    v->vbe_hw_bytes=1024*1024; /* a conflicting offscreen resource claim */
    bad=vf(0x4F01,0,0x143,0);bad.es=0x2000;
    CHECK(!dosvm_vga_bios(v,&bad) && (uint16_t)bad.tf.eax==0x014F);
    bad=vf(0x4F02,0x4143,0,0);
    CHECK(!dosvm_vga_bios(v,&bad) && (uint16_t)bad.tf.eax==0x014F && v->vbe_mode==0x101);
    v->vbe_hw_bytes=available_bytes;
    bad=vf(0x4F07,5,0,0);CHECK(!dosvm_vga_bios(v,&bad) && (uint16_t)bad.tf.eax==0x014F);
    fs_bios_fail=0x4F07;bad=vf(0x4F07,0x80,0,0);
    CHECK(!dosvm_vga_bios(v,&bad) && (uint16_t)bad.tf.eax==0x014F && !v->vbe_start);
    fs_bios_fail=0;
    /* Physical CRTC is admitted only with VBE 3.0 and is replayed verbatim.
     * Stereo flags/requests are inherited from the BIOS, never fabricated. */
    timing[19]=0;CHECK(!dosvm_write(v,0x20000,timing,59));
    g_boot.display.vbe_version=0x200;
    bad=vf(0x4F02,0x4901,0,0);bad.es=0x2000;
    CHECK(!dosvm_vga_bios(v,&bad) && (uint16_t)bad.tf.eax==0x014F);
    g_boot.display.vbe_version=0x300;
    unsigned crtc_sets=fs_bios_crtc_sets;
    fs_bios_mode_flags|=0x1800;
    (void)vesa_call(v,0x4F02,0x4901,0,0);
    CHECK(v->fullscreen && fs_bios_crtc_sets==crtc_sets+1 && !memcmp(fs_bios_crtc,timing,59));
    (void)vesa_call(v,0x4F01,0,0x101,0);CHECK(!dosvm_read(v,0x20000,info,256));
    CHECK((vm_u16(info)&0x1C00)==0x1C00);
    (void)vesa_call(v,0x4F07,3,307200,614400);CHECK(v->vbe_flip_pending && v->vbe_right_start==614400);
    (void)vesa_call(v,0x4F07,5,0,0);CHECK(v->vbe_stereo);
    (void)vesa_call(v,0x4F07,6,0,0);CHECK(!v->vbe_stereo);
    (void)vesa_call(v,0x4F07,0,0,0);CHECK(!v->vbe_start);
    fs_bios_mode_flags=0x049B;
    (void)vesa_call(v,0x4F02,0x4101,0,0);
    uint8_t byte=7; CHECK(!dosvm_write(v,v->vbe_buffer.base,&byte,1));
    fs_mode_error=-EOPNOTSUPP;
    bad=vf(0x4F02,0x4103,0,0);
    CHECK(!dosvm_vga_bios(v,&bad) && (uint16_t)bad.tf.eax==0x014F && v->vbe_mode==0x101);
    CHECK(!dosvm_read(v,v->vbe_buffer.base,&byte,1) && byte==7);
    fs_mode_error=0;dosvm_fullscreen_poll();
    CHECK(!v->fullscreen && !fs_display);
    CHECK(!dosvm_fullscreen_enter(key) && v->vbe_mode==0x101);
    unsigned sets=fs_mode_sets,ends=fs_ends;
    (void)vesa_call(v,0x4F06,0,656,0);
    CHECK(v->fullscreen && !v->fullscreen_hold && v->vbe_direct.pages && fs_mode_sets==sets && fs_ends==ends);
    CHECK(!dosvm_read(v,v->vbe_buffer.base,&byte,1) && byte==7);
    unsigned page=656*480;
    byte=11; vbe_test_store(v,page,&byte,1);
    (void)vesa_call(v,0x4F07,0x80,0,480);
    CHECK(v->fullscreen && fs_mode_sets==sets && fs_ends==ends && fs_linear[page]==11 && fs_bios_start==page);
    CHECK(!dosvm_fullscreen_leave(key,false) && !v->fullscreen && !fs_display);
    struct v86_frame pos=vesa_call(v,0x4F07,1,0,0); CHECK((uint16_t)pos.tf.edx==480);
    CHECK(!dosvm_fullscreen_enter(key) && v->vbe_direct.pages && fs_linear[page]==11 && fs_bios_start==page);
    (void)vesa_call(v,0x4F02,0x4103,0,0); CHECK(v->fullscreen && v->vbe_pitch==800 && !v->vbe_start && v->vga.dac_bits==6);
    (void)vesa_call(v,0x4F02,3,0,0); CHECK(v->fullscreen && !v->vbe_mode && !v->vbe_flip_pending);
    CHECK(!dosvm_fullscreen_leave(key,false));
    (void)vesa_call(v,0x4F02,0x4101,0,0);
    fs_bios_fail=0x4F09;
    CHECK(dosvm_fullscreen_enter(key)==DISPLAY_FULLSCREEN_WINDOWED && v->fullscreen_refusal==-EOPNOTSUPP && !v->fullscreen && !fs_display && !v->vbe_direct.pages);
    fs_bios_fail=0;
    destroy(v,true); empty(); fs_expected_owner=0; fs_direct_available=false; fs_vbe_available=false;
    fs_vbe_passthrough=false;edid_inventory=false; g_boot=saved;
    puts("PASS fx-dosvesa Build/Quake: complete mode walk, six formats/sizes, DPMI maps, banks, DAC8/ports, pitch bounds, sync/async flips, RGB capture, fullscreen lease and restoration");
}
