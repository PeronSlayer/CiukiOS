/* Build/DOS4GW and Quake-style VBE sequences on the production VM.
 * All cards, palettes and image bytes here are synthetic. */
static struct v86_frame vesa_call(struct dosvm *v,unsigned ax,unsigned bx,unsigned cx,unsigned dx)
{
    struct v86_frame f=vf(ax,bx,cx,dx); f.es=0x2000;
    CHECK(!dosvm_vga_bios(v,&f));
    CHECK((uint16_t)f.tf.eax==0x004F);
    return f;
}
static void vesa_rfix_state(struct dosvm *v)
{
    (void)vesa_call(v,0x4F02,3,0,0);
    (void)vesa_call(v,0x4F04,0x1000,15,1);
    struct vbe_saved_state original,malformed;
    CHECK(!dosvm_read(v,0x21000,&original,sizeof(original)) && !original.mode);
    cvga_state before=v->vga;
    /* Every hardware/register restore mask used by the vulnerable divide. */
    const unsigned masks[]={1,8,9,15};
    for (unsigned n=0;n<ARRAY_SIZE(masks);n++) {
        malformed=original;malformed.custom=1;memset(malformed.crtc,0,59);
        CHECK(!dosvm_write(v,0x21000,&malformed,sizeof(malformed)));
        struct v86_frame f=vf(0x4F04,0x1000,masks[n],2);f.es=0x2000;
        CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x014F);
        CHECK(!memcmp(&before,&v->vga,sizeof(before)) && !v->vbe_mode && !v->vbe_custom_crtc);
    }
    for (unsigned n=0;n<3;n++) {
        malformed=original;
        if (!n) malformed.linear=1;
        else if (n==1) malformed.stereo=1;
        else { malformed.mode=0x101;malformed.custom=1;malformed.pitch=640;memset(malformed.crtc,0,59); }
        CHECK(!dosvm_write(v,0x21000,&malformed,sizeof(malformed)));
        struct v86_frame f=vf(0x4F04,0x1000,15,2);f.es=0x2000;
        CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x014F && !memcmp(&before,&v->vga,sizeof(before)));
    }
    CHECK(!dosvm_write(v,0x21000,&original,sizeof(original)));
    (void)vesa_call(v,0x4F04,0x1000,15,2);
    puts("PASS fx-rfix-vesa 1: malformed VGA/VBE state rejected before mutation or division");
}
static void vesa_rfix_timing(struct dosvm *v,struct dosvm_key key)
{
    struct ciuki_boot_info saved=g_boot;
    fs_vbe_passthrough=true;fs_direct_available=true;fs_direct_phys=0x300000;fs_direct_cache=0;
    for (unsigned scenario=0;scenario<7;scenario++) {
        uint8_t timing[59]={0};
        vm_w16(timing,800);vm_w16(timing+2,656);vm_w16(timing+4,752);
        vm_w16(timing+6,525);vm_w16(timing+8,490);vm_w16(timing+10,492);
        timing[12]=12;vm_w32(timing+13,25175000);vm_w16(timing+17,5994);
        g_boot.flags&=~CBI_F_EDID_VALID;g_boot.display.vbe_version=0x300;
        fs_bios_max_clock=135000000;fs_bios_mode_flags=0x049B;
        if (scenario==0) {
            memset(g_boot.edid,0,128);
            const uint8_t header[]={0,255,255,255,255,255,255,0};
            memcpy(g_boot.edid,header,8);g_boot.edid[8]=4;g_boot.edid[9]=0x43;
            g_boot.edid[18]=1;g_boot.edid[19]=3;
            uint8_t *range=g_boot.edid+54;range[3]=0xFD;
            range[5]=70;range[6]=80;range[7]=30;range[8]=40;range[9]=14;
            unsigned sum=0;for (unsigned i=0;i<127;i++) sum+=g_boot.edid[i];
            g_boot.edid[127]=(uint8_t)-sum;CHECK(ciuki_edid_valid(g_boot.edid));
            g_boot.flags|=CBI_F_EDID_VALID; /* virtual 59.94 Hz, physical minimum 70 */
        } else if (scenario==1) g_boot.display.vbe_version=0x200;
        else if (scenario==2) timing[12]|=2; /* unsupported interlace */
        else if (scenario==3) {
            timing[12]|=1;vm_w16(timing+6,1050);vm_w16(timing+8,980);vm_w16(timing+10,984);
        } else if (scenario==4) fs_bios_max_clock=25000000;
        else if (scenario==5) fs_bios_mode_flags&=~1u;
        CHECK(!dosvm_write(v,0x20000,timing,59));
        (void)vesa_call(v,0x4F02,0x4901,0,0);
        (void)vesa_call(v,0x4F04,0x1000,15,1);
        unsigned sets=fs_bios_crtc_sets;
        int e=dosvm_fullscreen_enter(key);
        if (scenario<6) {
            CHECK(e==DISPLAY_FULLSCREEN_WINDOWED && !v->fullscreen && !fs_display && !v->vbe_direct.pages);
            CHECK(fs_bios_crtc_sets==sets && v->vbe_custom_crtc && !memcmp(v->vbe_crtc,timing,59));
        } else {
            CHECK(!e && v->fullscreen && fs_bios_crtc_sets==sets+1 && !memcmp(fs_bios_crtc,timing,59));
            CHECK(!dosvm_fullscreen_leave(key,false));
        }
        /* The same retained record must also be admitted before a
         * fullscreen Function 04h restore changes the current VM state. */
        (void)vesa_call(v,0x4F02,0x4101,0,0);
        CHECK(!dosvm_fullscreen_enter(key));
        sets=fs_bios_crtc_sets;
        struct v86_frame f=vf(0x4F04,0x1000,15,2);f.es=0x2000;
        CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==(scenario<6 ? 0x014F : 0x004F));
        CHECK(v->fullscreen && v->vbe_custom_crtc==(scenario==6));
        CHECK(fs_bios_crtc_sets==sets+(scenario==6));
        CHECK(!dosvm_fullscreen_leave(key,false));
    }
    fs_direct_available=false;fs_vbe_passthrough=false;fs_bios_max_clock=135000000;fs_bios_mode_flags=0x049B;
    g_boot=saved;
    puts("PASS fx-rfix-vesa 2: retained CRTC admission covers EDID, BIOS version, flags, clock and supported mode before BIOS replay");
}
static void vesa_rfix_pitch(struct dosvm *v,struct dosvm_key key)
{
    fs_vbe_passthrough=true;fs_direct_available=true;fs_direct_phys=0x300000;fs_direct_cache=0;
    for (unsigned fault=1;fault<=3;fault++) {
        fs_bios_pitch=0;fs_bios_pitch_fault=0;
        (void)vesa_call(v,0x4F02,0x4101,0,0);
        for (unsigned i=0;i<32;i++) CHECK(as_lookup(&v->as,0xA0000+i*4096,&fs_expected_ptes[i]));
        CHECK(!dosvm_fullscreen_enter(key) && v->vbe_direct.pages);
        uint8_t pixel=37;vbe_test_store(v,0,&pixel,1);
        unsigned pitch=v->vbe_pitch,ends=fs_ends;
        fs_bios_pitch_fault=fault;
        struct v86_frame f=vf(0x4F06,2,65528,0);
        CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x024F && v->vbe_pitch==pitch);
        if (fault==1) {
            CHECK(!v->fullscreen_error && !v->fullscreen_hold && fs_bios_pitch==pitch && v->fullscreen);
            CHECK(!dosvm_fullscreen_leave(key,false));
        } else {
            CHECK(v->fullscreen_error && v->fullscreen_hold && fullscreen_return && !fullscreen_busy);
            CHECK(fs_bios_pitch!=pitch && fs_ends==ends);
            fs_return_order=true;fs_exit_stage=0;
            dosvm_fullscreen_poll();
            CHECK(fs_exit_stage==3 && fs_ends==ends+1 && !v->fullscreen && !fs_display && !v->vbe_direct.pages && !v->fullscreen_hold);
            CHECK(v->fullscreen_cause==DOSVM_FS_PRESENT_ERROR && v->vbe_pitch==pitch);
            fs_return_order=false;
        }
        CHECK(!dosvm_read(v,v->vbe_buffer.base,&pixel,1) && pixel==37);
    }
    fs_bios_pitch_fault=0;fs_bios_pitch=0;fs_direct_available=false;fs_vbe_passthrough=false;
    puts("PASS fx-rfix-vesa 3: exact rollback retains fullscreen; failed/rounded rollback holds guest for ordered recovery, preserving pixels");
}
static void vesa_rfix_mask(struct dosvm *v,struct dosvm_key key)
{
    fs_vbe_passthrough=true;fs_direct_available=true;fs_direct_phys=0x300000;fs_direct_cache=0;
    for (unsigned nonvga=0;nonvga<2;nonvga++) {
        fs_bios_mode_flags=0x049B|(nonvga ? 0x20 : 0);
        (void)vesa_call(v,0x4F02,0x4101,0,0);
        uint32_t mask=0x0F;CHECK(!dosvm_vga_port(v,0x3C6,1,true,&mask,0));
        v->vga.dac[1][0]=63;v->vga.dac[17][0]=7;v->vga.display_changes++;
        unsigned writes=fs_mask_writes;
        CHECK(!dosvm_fullscreen_enter(key));
        if (!nonvga) CHECK(fs_card.dac_mask==0x0F && fs_mask_writes>writes);
        else CHECK(fs_mask_writes==writes && fs_card.dac[17][0]==fs_card.dac[1][0]);
        (void)vesa_call(v,0x4F02,0x4103,0,0);
        CHECK(v->vga.dac_mask==0x0F && (nonvga ? fs_mask_writes==writes : fs_card.dac_mask==0x0F));
        CHECK(!dosvm_fullscreen_leave(key,false));
        CHECK(!dosvm_fullscreen_enter(key));
        CHECK(v->vga.dac_mask==0x0F && (nonvga ? fs_mask_writes==writes : fs_card.dac_mask==0x0F));
        CHECK(!dosvm_fullscreen_leave(key,false));
    }
    fs_bios_mode_flags=0x049B;fs_direct_available=false;fs_vbe_passthrough=false;
    puts("PASS fx-rfix-vesa 4: DAC mask survives mode set and Alt+Enter; NonVGA palette mapping avoids VGA mask ports");
}
static void vesa_rfix_cursor(struct dosvm *v,struct dosvm_key key)
{
    fs_vbe_passthrough=true;fs_direct_available=true;fs_direct_phys=0x300000;fs_direct_cache=0;
    (void)vesa_call(v,0x4F02,0x4101,0,0);CHECK(!dosvm_fullscreen_enter(key));
    (void)vesa_call(v,0x4F08,0x0800,0,0);
    /* RM BIOS, relocatable PM gateway, worker replay, and failed BIOS call. */
    for (unsigned service=0;service<4;service++) {
        g_current=v->task;
        port_out(v,0x3C8,1,4);port_out(v,0x3C9,1,0xE7);
        g_current=&caller;
        uint8_t palette[]={0x19,0x83,0x43,0};CHECK(!dosvm_write(v,0x20000,palette,4));
        if (service==1) {
            v->dpmi.clients=1;v->dpmi.active=true;
            int index=dpmi_alloc_ldt(v,1,DPMI_CLIENT,0);CHECK(index>=0);
            dpmi_desc_set(v->dpmi.ldt[index],0x20000,3,0xF2,0);
            struct v86_frame f=vf(0,0,1,9);f.tf.es=DPMI_SEL(index);
            CHECK(!dosvm_vbe_pm_palette(v,&f));
            dpmi_free_ldt(v,(unsigned)index);v->dpmi.clients=0;v->dpmi.active=false;
        } else if (service==2) {
            v->vga.dac[9][0]^=1;v->vga.display_changes++;
            CHECK(linear_palette(v,false));
        } else {
            fs_bios_palette_fail=service==3;
            struct v86_frame f=vf(0x4F09,0,1,9);f.es=0x2000;
            CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==(service==3 ? 0x014F : 0x004F));
            fs_bios_palette_fail=false;
        }
        CHECK(fs_card.dac_index!=4 || fs_card.dac_component!=1);
        g_current=v->task;port_out(v,0x3C9,1,0x83);port_out(v,0x3C9,1,0x19);g_current=&caller;
        CHECK(fs_card.dac[4][0]==0xE7 && fs_card.dac[4][1]==0x83 && fs_card.dac[4][2]==0x19);
        CHECK(!memcmp(fs_card.dac[4],v->vga.dac[4],3) && v->vga.dac_index==5 && !v->vga.dac_component);
    }
    CHECK(!dosvm_fullscreen_leave(key,false));fs_direct_available=false;fs_vbe_passthrough=false;
    puts("PASS fx-rfix-vesa 5: firmware RM/PM, worker and failed palette operations preserve interleaved direct DAC triplets");
}
static void test_vesa_banked_transport(void)
{
    window_fixtures();fs_vbe_available=fs_banked_available=fs_vbe_passthrough=true;
    fs_direct_available=fs_native=false;fs_direct_bad=0;
    unsigned saved_flags=fs_bios_mode_flags;fs_bios_mode_flags=0x1b; /* physical mode has no LFB */
    struct dosvm *v;CHECK(!dosvm_create(0,&v));
    struct dosvm_key key=dosvm_key(v);v->owner_pid=10;fs_expected_owner=v;
    CHECK(dosvm_input_focus(key,true));v->fullscreen_parked=true;
    const unsigned modes[]={0x101,0x103,0x111,0x114};
    for (unsigned i=0;i<ARRAY_SIZE(modes);i++) for (unsigned linear=0;linear<2;linear++) {
        (void)vesa_call(v,0x4F02,modes[i]|(linear ? 0x4000 : 0),0,0);
        uint8_t pixel=0x73;CHECK(!dosvm_write(v,v->vbe_buffer.base+65536,&pixel,1));
        CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && v->vbe_hardware && !v->vbe_direct.pages);
        CHECK(v->vbe_hw_bytes && fs_linear[65536]==pixel);
        /* The virtual linear model and the virtual bank window both keep
         * RAM backing; neither can borrow the physical bank aperture. */
        CHECK(!dosvm_vbe_direct_enter(v));
        pixel=0x39;CHECK(!dosvm_write(v,v->vbe_buffer.base+900000,&pixel,1));
        *vbe_pte(v,900000/PAGE_SIZE)|=PTE_D;
        CHECK(dosvm_vbe_flush(v,false)>=0 && fs_linear[900000]==pixel);
        unsigned calls=fs_bios_calls[6];
        (void)vesa_call(v,0x4F06,2,dos_video_mode(modes[i])->pitch+16,0);
        CHECK(fs_bios_calls[6]>calls);
        (void)vesa_call(v,0x4F07,0x80,0,1);
        CHECK(v->fullscreen && !v->vbe_direct.pages);
        CHECK(!dosvm_fullscreen_leave(key,false) && !v->fullscreen && !fs_display);
        uint8_t retained=0;CHECK(!dosvm_read(v,v->vbe_buffer.base+900000,&retained,1) && retained==pixel);
    }
    destroy(v,true);empty();fs_expected_owner=0;
    fs_vbe_available=fs_banked_available=fs_vbe_passthrough=false;
    fs_bios_mode_flags=saved_flags;
    puts("PASS DOS VBE on a banked adapter: four modes, both guest memory models, physical restore and offscreen page flush, no borrowed PTEs, pitch/display-start pass-through and retained RAM on return");
}
/* fx-dosvesa (T23 trial, Duke Nukem 3D at 800x600x8, VGA-compatible VESA):
 * BUILD's VES2.H draws min(pages, 8) LFB pages, polls 3DAh before every
 * flip and loads the DAC through 3C8h/3C9h with a retrace wait per two
 * entries. The full-screen owner borrows its whole VBE extent, every display
 * start counts as a flip, and Input Status 1 plus the DAC are the owner's own
 * ports while the model's DAC is read back before any service that uses it. */
static void vesa_linear_lease(struct dosvm *v,struct dosvm_key key)
{
    bool passthrough=fs_vbe_passthrough,direct=fs_direct_available;
    fs_vbe_passthrough=true;fs_direct_available=true;fs_direct_phys=0x300000;fs_direct_cache=0;
    fs_bios_pitch=fs_bios_start=fs_bios_pending=0;fs_bios_mode_flags=0x049B;
    (void)vesa_call(v,0x4F02,0x4103,0,0);
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && v->vbe_hardware);
    const unsigned frame=(800u*600u+PAGE_SIZE-1)/PAGE_SIZE,image=800u*600u;
    /* 1. Every page of the VBE extent is the adapter's (not only page 0). */
    CHECK(v->vbe_hw_bytes>=8u*image && v->vbe_direct.pages==v->vbe_hw_bytes/PAGE_SIZE && v->vbe_direct.pages>frame);
    for (unsigned i=0;i<v->vbe_direct.pages;i++)
        CHECK(as_lookup(&v->as,v->vbe_buffer.base+i*PAGE_SIZE,0)==fs_direct_phys+i*PAGE_SIZE);
    /* 2. A BUILD page cycle: draw page n, flip to it (INT 10h and the PM
     * gateway), never a copy inside 4F07h, and every flip counted. */
    uint32_t starts=v->video_starts; unsigned copies=fs_linear_writes;
    for (unsigned n=1;n<8;n++) {
        uint8_t pixel=(uint8_t)(0x40+n); vbe_test_store(v,n*image+800*300+400,&pixel,1);
        CHECK(((uint8_t *)P2V(fs_direct_phys))[n*image+800*300+400]==pixel);
        if (n&1) (void)vesa_call(v,0x4F07,0,0,n*600);
        else {
            struct v86_frame f=vf(0xC14F,0,(n*image>>2)&0xFFFF,n*image>>18);
            CHECK(!dosvm_vbe_pm_start(v,&f) && (uint16_t)f.tf.eax==0x004F);
        }
        CHECK(fs_bios_start==n*image && v->vbe_start==n*image);
    }
    CHECK(v->video_starts==starts+7 && fs_linear_writes==copies);
    /* 3. The linear profile: status and DAC after the first frame. */
    uint8_t pixel=9; vbe_test_store(v,0,&pixel,1);
    dosvm_fullscreen_poll(); dosvm_fullscreen_poll();
    CHECK(fullscreen_frame_seen && linear_ports && linear_dac && linear_stale);
    dosvm_fullscreen_switch(v->task);
    CHECK(fs_grant.owner && fs_grant.linear && fs_grant.linear_dac);
    for (unsigned p=0x3B0;p<0x3E0;p++)
        CHECK(!(fs_bitmap[p/8]&(1u<<(p%8)))==(p==0x3BA || p==0x3DA || (p>=0x3C6 && p<=0x3C9)));
    /* The guest writes the adapter's DAC itself; the worker must not undo it. */
    const uint8_t own[3]={0x11,0x22,0x33};
    cvga_write_port(&fs_card,0x3C8,5);for (unsigned k=0;k<3;k++) cvga_write_port(&fs_card,0x3C9,own[k]);
    v->vga.display_changes++; dosvm_fullscreen_poll();
    CHECK(!memcmp(fs_card.dac[5],own,3) && memcmp(v->vga.dac[5],own,3));
    /* A monitor-retired access (a burst after another exit) reaches the
     * adapter in the guest's order, without the model's cursor. */
    unsigned reads=fs_status_reads; g_current=v->task;
    (void)port_in(v,0x3DA,1);
    port_out(v,0x3C8,1,6);port_out(v,0x3C9,1,0x0A);port_out(v,0x3C9,1,0x0B);port_out(v,0x3C9,1,0x0C);
    g_current=&caller;
    CHECK(fs_status_reads==reads+1 && fs_card.dac[6][0]==0x0A && fs_card.dac[6][2]==0x0C && v->vga.dac[6][0]!=0x0A);
    /* 4F07h keeps the profile; a service that uses the DAC reads it back first.
     * fx-dosvesa2 (img55 trial: 03C9h/03DAh trapped under policy=linear):
     * the PM display-start entry, bank, mode/scan-line queries and cursor
     * services keep it too; before, each of them read the DAC back, trapped
     * both ports again and, past FS_LINEAR_DAC_RECLAIMS, for the session. */
    (void)vesa_call(v,0x4F07,0,0,0); CHECK(linear_ports && linear_stale);
    {
        struct v86_frame pm=vf(0x4F07,0,(3*image>>2)&0xFFFF,3*image>>18);
        CHECK(!dosvm_vbe_pm_start(v,&pm) && (uint16_t)pm.tf.eax==0x004F && v->vbe_start==3*image && fs_bios_start==3*image);
        CHECK(linear_ports && linear_stale && !linear_reclaims);
        (void)vesa_call(v,0x4F03,0,0,0); (void)vesa_call(v,0x4F01,0,0x103,0);
        struct v86_frame q=vf(0x4F05,0,0,1); CHECK(!dosvm_vga_bios(v,&q) && (uint16_t)q.tf.eax==0x034F);
        q=vf(0x0F00,0,0,0); CHECK(!dosvm_vga_bios(v,&q));
        q=vf(0x0300,0,0,0); CHECK(!dosvm_vga_bios(v,&q));
        CHECK(linear_ports && linear_stale && !linear_reclaims);
        (void)vesa_call(v,0x4F07,0,0,0); CHECK(v->vbe_start==0);
    }
    struct v86_frame read=vf(0x1015,5,0,0); CHECK(!dosvm_vga_bios(v,&read));
    CHECK(!linear_ports && !linear_stale && !memcmp(v->vga.dac[5],own,3) && v->vga.dac[6][1]==0x0B);
    CHECK((uint8_t)(read.tf.edx>>8)==0x11 && (uint8_t)(read.tf.ecx>>8)==0x22 && (uint8_t)read.tf.ecx==0x33);
    dosvm_fullscreen_switch(v->task); CHECK(!fs_grant.owner);
    CHECK(!memcmp(fs_card.dac[5],own,3)); /* the readback changed no colour */
    /* The worker reopens it once model and adapter agree again. */
    dosvm_fullscreen_poll(); CHECK(linear_ports && linear_dac && linear_grants==2 && linear_reclaims==1);
    /* The switch away reads the owner's last palette back before the desktop. */
    cvga_write_port(&fs_card,0x3C8,7);for (unsigned k=0;k<3;k++) cvga_write_port(&fs_card,0x3C9,(uint8_t)(0x30+k));
    CHECK(!dosvm_fullscreen_leave(key,false) && !v->fullscreen && !fs_display);
    CHECK(v->vga.dac[7][0]==0x30 && v->vga.dac[7][2]==0x32 && !linear_ports && !linear_stale);
    /* Re-entry loads that palette into the adapter from the model. */
    memset(fs_card.dac,0,sizeof(fs_card.dac));
    CHECK(!dosvm_fullscreen_enter(key) && !memcmp(fs_card.dac[5],own,3) && fs_card.dac[7][1]==0x31);
    CHECK(!linear_ports && v->vbe_direct.pages==v->vbe_hw_bytes/PAGE_SIZE);
    CHECK(!dosvm_fullscreen_leave(key,false));
    (void)vesa_call(v,0x4F02,3,0,0);
    fs_vbe_passthrough=passthrough;fs_direct_available=direct;
    puts("PASS fx-dosvesa linear lease: whole VBE extent borrowed, BUILD page cycle without copies, 7/7 flips counted, status+DAC profile, guest palette kept, readback before INT 10h and return");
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
    window_fixtures(); fs_vbe_available=true; fs_direct_available=false;fs_native=false;
    struct dosvm *v; CHECK(!dosvm_create(0,&v));
    struct dosvm_key key=dosvm_key(v); v->owner_pid=10; fs_expected_owner=v;
    CHECK(dosvm_input_focus(key,true)); v->fullscreen_parked=true;
    const char *rfix=getenv("CIUKI_VM_DOSVESA_RFIX");
    unsigned finding=rfix ? (unsigned)atoi(rfix) : 0;
    if (!finding || finding==1) vesa_rfix_state(v);
    if (!finding || finding==2) vesa_rfix_timing(v,key);
    if (!finding || finding==3) vesa_rfix_pitch(v,key);
    if (!finding || finding==4) vesa_rfix_mask(v,key);
    if (!finding || finding==5) vesa_rfix_cursor(v,key);
    if (!finding || finding==6) vesa_linear_lease(v,key);
    if (rfix) {
        destroy(v,true);empty();fs_expected_owner=0;edid_inventory=false;g_boot=saved;return;
    }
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
    /* fx-dosvesa: the offscreen page is the adapter's own memory (the whole
     * VBE extent is borrowed): the store is there before the flip, with no
     * copy inside 4F07h. */
    unsigned copies=fs_linear_writes;
    (void)vesa_call(v,0x4F07,0x80,0,480);
    CHECK(v->fullscreen && fs_mode_sets==sets && fs_ends==ends && ((uint8_t *)P2V(fs_direct_phys))[page]==11 && fs_bios_start==page);
    CHECK(fs_linear_writes==copies && v->vbe_direct.pages==v->vbe_hw_bytes/PAGE_SIZE);
    CHECK(!dosvm_fullscreen_leave(key,false) && !v->fullscreen && !fs_display);
    struct v86_frame pos=vesa_call(v,0x4F07,1,0,0); CHECK((uint16_t)pos.tf.edx==480);
    CHECK(!dosvm_fullscreen_enter(key) && v->vbe_direct.pages && fs_linear[page]==11 && fs_bios_start==page);
    (void)vesa_call(v,0x4F02,0x4103,0,0); CHECK(v->fullscreen && v->vbe_pitch==800 && !v->vbe_start && v->vga.dac_bits==6);
    (void)vesa_call(v,0x4F02,3,0,0); CHECK(v->fullscreen && !v->vbe_mode && !v->vbe_flip_pending);
    CHECK(!dosvm_fullscreen_leave(key,false));
    (void)vesa_call(v,0x4F02,0x4101,0,0);
    /* fx-e500dos: a firmware without Function 09h still refuses a mode
     * whose DAC is not VGA compatible (ModeAttributes D5) or a controller
     * that is not (round 2, review F4: VbeInfoBlock Capabilities D1, as
     * biosvm_video_text); a VGA-compatible mode's palette is loaded through
     * 3C8h/3C9h instead: all three components and the mask (review F5). */
    fs_bios_fail=0x4F09; fs_bios_mode_flags=0x049B|0x20;
    CHECK(dosvm_fullscreen_enter(key)==DISPLAY_FULLSCREEN_WINDOWED && v->fullscreen_refusal==-EOPNOTSUPP && !v->fullscreen && !fs_display && !v->vbe_direct.pages);
    fs_bios_mode_flags=0x049B;
    port_out(v,0x3C6,1,0x3F); port_out(v,0x3C8,1,9); port_out(v,0x3C9,1,0x31); port_out(v,0x3C9,1,0x0A); port_out(v,0x3C9,1,0x22);
    uint8_t ctrl[sizeof(g_boot.vbe_ctrl)]; uint32_t boot_flags=g_boot.flags;
    memcpy(ctrl,g_boot.vbe_ctrl,sizeof(ctrl));
    g_boot.flags|=CBI_F_VBE_CTRL_VALID; g_boot.vbe_ctrl[10]=1|2;
    CHECK(dosvm_fullscreen_enter(key)==DISPLAY_FULLSCREEN_WINDOWED && v->fullscreen_refusal==-EOPNOTSUPP && !v->fullscreen && !fs_display && !v->vbe_direct.pages);
    g_boot.vbe_ctrl[10]=1;
    memset(fs_card.dac,0,sizeof(fs_card.dac));
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && linear_palette_ports && v->vbe_direct.pages);
    CHECK(fs_card.dac[9][0]==0x31 && fs_card.dac[9][1]==0x0A && fs_card.dac[9][2]==0x22 && fs_card.dac_mask==0x3F);
    CHECK(!memcmp(fs_card.dac[9],v->vga.dac[9],3));
    uint8_t refused[4]={1,2,3,0}; CHECK(!dosvm_write(v,0x20000,refused,4));
    struct v86_frame pal=vf(0x4F09,0,1,9); pal.es=0x2000;
    CHECK(!dosvm_vga_bios(v,&pal) && (uint16_t)pal.tf.eax==0x014F && v->vga.dac[9][0]==0x31);
    CHECK(!dosvm_fullscreen_leave(key,false));
    g_boot.flags=boot_flags; memcpy(g_boot.vbe_ctrl,ctrl,sizeof(ctrl));
    port_out(v,0x3C6,1,0xFF);
    fs_bios_fail=0;
    destroy(v,true); empty(); fs_expected_owner=0; fs_direct_available=false; fs_vbe_available=false;
    fs_vbe_passthrough=false;edid_inventory=false; g_boot=saved;
    puts("PASS fx-dosvesa Build/Quake: complete mode walk, six formats/sizes, DPMI maps, banks, DAC8/ports, pitch bounds, sync/async flips, RGB capture, fullscreen lease and restoration");
}
