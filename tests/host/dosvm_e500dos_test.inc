/* fx-e500dos: DOS full screen on the Armada E500 (Rage Mobility 1002:4C4Dh,
 * 8 MiB, firmware-video provider). Owner trial 2026-12-07 (upd13r, boot 152):
 * Duke Nukem 3D went full screen in text mode 3, set 4F02h BX=4103h
 * (800x600x8, LFB), the BIOS completed 4F02h/4F03h/4F01h, the display
 * reported `fullscreen_mode mode=259 ... result=0`, and the session returned
 * at once with `fullscreen_watchdog ... cause=present-error`; the next entry
 * at mode 259 was refused with error=-95 (EOPNOTSUPP). Neither boot recorded
 * the `vbe_scanout` line that ends dosvm_vbe_fullscreen_restore, so a
 * firmware status check inside it refused: the DAC width (4F08h), the
 * display start (4F07h) after the mode set, or 4F01h.
 *
 * VBE 3.0 (VESA, 1998): a mode set returns the DAC to 6 bits (p. 26, BIOS
 * Implementation Note), Capabilities D0=0 is a DAC fixed at 6 bits (p. 26), a
 * controller that cannot take the requested width selects the next lower one
 * (Function 08h, p. 53). The restore keeps asking the guest's width where
 * D0 allows a switch, keeps the adapter's width when the firmware refuses or
 * answers narrower (palette converted), asks nothing of a fixed DAC, accepts
 * a refused 4F07h for the mode set's own start 0, and loads a VGA-compatible
 * mode's palette through the DAC ports when Function 09h is refused. Real
 * faults still return. Every tolerated refusal leaves a vbe_restore record. */
struct e500_case { const char *name; unsigned fail; bool fixed; };
static void e500_firmware(const struct e500_case *c)
{ fs_bios_fail=c->fail; fs_dac_fixed=c->fixed; }
static void e500_clear(void) { fs_bios_fail=0; fs_dac_fixed=false; }
/* The display layer refuses the call itself: no firmware status in AX. */
static int e500_display_refuses_08(struct biosvm_regs *r) { return (uint16_t)r->eax==0x4F08 ? -EOPNOTSUPP : 0; }
static void e500_inventory(void)
{
    memset(&g_boot.display,0,sizeof(g_boot.display));
    g_boot.display.tag=CBI_DISPLAY_TAG;
    /* The E500's VBE inventory for the modes the trial and the audit use;
     * TotalMemory 127 x 64 KiB (the BIOS keeps the last 64 KiB). */
    const struct ciuki_boot_display_mode modes[]={
        {0x101,640,480,8,640,1,0},{0x103,800,600,8,800,1,0},{0x105,1024,768,8,1024,1,0},
        {0x111,640,480,16,1280,1,6},{0x114,800,600,16,1600,1,6},{0x118,1024,768,32,4096,1,0}
    };
    memcpy(g_boot.display.modes,modes,sizeof(modes));
    g_boot.display.mode_count=ARRAY_SIZE(modes);
    g_boot.display.vram_bytes=8323072; g_boot.display.vbe_version=0x200;
    g_boot.panel_width=1024; g_boot.panel_height=768; g_boot.vbe_mode=0x118;
    /* The physical inventory, as on the machine: the loader's VbeInfoBlock
     * (VBE 2.0, Capabilities D0=1, so the restore asks 4F08h when needed). */
    memset(g_boot.vbe_ctrl,0,sizeof(g_boot.vbe_ctrl));
    memcpy(g_boot.vbe_ctrl,"VESA",4); vm_w16(g_boot.vbe_ctrl+4,0x0200);
    vm_w32(g_boot.vbe_ctrl+10,1); vm_w16(g_boot.vbe_ctrl+18,127);
    g_boot.flags|=CBI_F_VBE_CTRL_VALID;
    edid_inventory=true;
}
/* The boot-152 sequence: text full screen, the game's VBE mode set inside
 * it, then a second entry at the VBE mode (Alt+Enter). */
static void e500_sequence(struct dosvm *v,struct dosvm_key key,const struct e500_case *c,unsigned mode)
{
    (void)vesa_call(v,0x4F02,3,0,0);
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && !v->vbe_mode);
    e500_firmware(c);
    unsigned returns=fs_watchdog_returns,records=vbe_restore_logs;
    struct v86_frame set=vf(0x4F02,0x4000|mode,0,0); set.es=0x2000;
    CHECK(!dosvm_vga_bios(v,&set));
    if ((uint16_t)set.tf.eax!=0x004F) printf("fx-e500dos refused mode=%x ax=%x error=%d hw=%u bytes=%u dac=%u/%u\n",mode,(unsigned)(uint16_t)set.tf.eax,v->fullscreen_error,v->vbe_hw_bytes,v->vbe_bytes,fs_dac_bits,v->vga.dac_bits);
    CHECK((uint16_t)set.tf.eax==0x004F);
    CHECK(v->fullscreen && v->vbe_mode==mode && v->vbe_hardware && !v->fullscreen_error);
    CHECK(!fullscreen_return && !fullscreen_cause_next && fs_display && fs_current_mode==mode);
    /* The trial's next log names the firmware's answer (vbe_restore). */
    const struct dos_video_mode *m=dos_video_mode((uint16_t)mode);
    if (c->fail==0x4F07) CHECK(vbe_restore_logs==records+1 && strstr(vbe_restore_log,"fn=4f07 ax=014f") &&
                               strstr(vbe_restore_log,"decision=mode-set-start"));
    else if (c->fail==0x4F08 && m->bpp==8) CHECK(vbe_restore_logs==records+1 && strstr(vbe_restore_log,"fn=4f08 ax=014f bx=0600") &&
                                                 strstr(vbe_restore_log,"decision=mode-set-width"));
    else CHECK(vbe_restore_logs==records);
    unsigned expected=(8323072u<v->vbe_bytes ? 8323072u : v->vbe_bytes)&~65535u;
    CHECK(v->vbe_hw_bytes==expected && v->vbe_direct.pages==expected/PAGE_SIZE);
    uint8_t pixel=0x5A; vbe_test_store(v,0,&pixel,1);
    dosvm_fullscreen_poll(); dosvm_fullscreen_poll();
    CHECK(v->fullscreen && !fullscreen_return && fs_watchdog_returns==returns);
    CHECK(!dosvm_fullscreen_leave(key,false) && !v->fullscreen && !fs_display);
    /* The second entry of boot 152 (refused with -95 before the fix). */
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && v->vbe_hardware && v->vbe_mode==mode);
    CHECK(!dosvm_fullscreen_leave(key,false));
    e500_clear();
    (void)vesa_call(v,0x4F02,3,0,0);
    printf("PASS fx-e500dos %s mode=%x: full screen kept after the VBE mode set and on re-entry\n",c->name,mode);
}
static void test_e500dos(void)
{
    struct ciuki_boot_info saved=g_boot;
    bool passthrough=fs_vbe_passthrough,direct=fs_direct_available;
    CHECK(!edid_inventory);
    e500_inventory();
    window_fixtures(); fs_vbe_available=true; fs_native=false;
    fs_vbe_passthrough=true; fs_direct_available=true; fs_direct_phys=0x300000; fs_direct_cache=0;
    fs_bios_pitch=fs_bios_start=fs_bios_pending=0; fs_bios_mode_flags=0x049B;
    fs_lfb_bytes=8323072; fs_vbe_dac_reset=true; fs_dac_bits=6;
    struct dosvm *v; CHECK(!dosvm_create(0,&v));
    struct dosvm_key key=dosvm_key(v); v->owner_pid=10; fs_expected_owner=v;
    CHECK(dosvm_input_focus(key,true)); v->fullscreen_parked=true;
    g_current=&caller;
    /* 1. The trial's sequence on each firmware answer the log allows, then
     * the audit's VBE LFB modes (640x480x8/16, 800x600x16, 1024x768x8). */
    const struct e500_case cases[]={
        {"firmware-complete",0,false},
        {"no-function-08h",0x4F08,false},
        {"fixed-6-bit-dac",0,true},
        {"no-function-07h",0x4F07,false},
    };
    for (unsigned i=0;i<ARRAY_SIZE(cases);i++) e500_sequence(v,key,&cases[i],0x103);
    const uint16_t audit[]={0x101,0x111,0x114,0x105};
    for (unsigned i=0;i<ARRAY_SIZE(audit);i++) {
        e500_sequence(v,key,&cases[1],audit[i]);
        e500_sequence(v,key,&cases[3],audit[i]);
    }
    /* 2. D0=1: the restore still asks 4F08h for the guest's 6 bits once, as
     * before fx-e500dos (the T23's qualified path); D0=0: a DAC fixed at 6
     * bits is asked nothing and nothing is recorded (VBE 3.0 p. 26). */
    for (unsigned pass=0;pass<2;pass++) {
        unsigned switchable=pass==0;
        g_boot.vbe_ctrl[10]=(uint8_t)switchable;
        (void)vesa_call(v,0x4F02,3,0,0);
        CHECK(!dosvm_fullscreen_enter(key));
        memset(fs_bios_calls,0,sizeof(fs_bios_calls));
        unsigned records=vbe_restore_logs;
        (void)vesa_call(v,0x4F02,0x4103,0,0);
        CHECK(v->fullscreen && v->vga.dac_bits==6 && fs_dac_bits==6 && fs_bios_calls[8]==switchable);
        CHECK(vbe_restore_logs==records);
        CHECK(!dosvm_fullscreen_leave(key,false));
    }
    g_boot.vbe_ctrl[10]=1;
    /* 3. A guest that chose 8 bits in its window, on a DAC that cannot:
     * the adapter keeps 6 bits and every load is converted (entries >> 2),
     * the guest's own 8-bit values stay in its model. Under the physical
     * inventory a window holds no VESA mode (the mode set enters); the case
     * is the VM-only inventory's window, or the windowed continuation of a
     * refused entry (boot 152's 1 fps window), so the loader's VbeInfoBlock
     * is withdrawn for it. */
    g_boot.flags&=~CBI_F_VBE_CTRL_VALID;
    const struct e500_case narrow[]={{"refused",0x4F08,false},{"next-lower",0,true}};
    for (unsigned n=0;n<ARRAY_SIZE(narrow);n++) {
        (void)vesa_call(v,0x4F02,0x4103,0,0); CHECK(!v->fullscreen);
        (void)vesa_call(v,0x4F08,0x0800,0,0); CHECK(v->vga.dac_bits==8);
        const uint8_t entry[4]={0x19,0x83,0xE7,0}; /* blue, green, red */
        CHECK(!dosvm_write(v,0x20000,entry,4));
        (void)vesa_call(v,0x4F09,0,1,5);
        CHECK(v->vga.dac[5][0]==0xE7 && v->vga.dac[5][2]==0x19 && !v->fullscreen);
        e500_firmware(&narrow[n]);
        memset(fs_card.dac,0,sizeof(fs_card.dac));
        unsigned records=vbe_restore_logs;
        CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && v->vbe_hardware && fs_dac_bits==6);
        CHECK(vbe_restore_logs==records+1 && strstr(vbe_restore_log,"fn=4f08") && strstr(vbe_restore_log,"decision=adapter-width"));
        CHECK(fs_card.dac[5][0]==0xE7>>2 && fs_card.dac[5][1]==0x83>>2 && fs_card.dac[5][2]==0x19>>2);
        const uint8_t next[4]={0x40,0x80,0xFC,0};
        CHECK(!dosvm_write(v,0x20000,next,4));
        (void)vesa_call(v,0x4F09,0,1,6);
        CHECK(fs_card.dac[6][0]==0xFC>>2 && fs_card.dac[6][1]==0x80>>2 && fs_card.dac[6][2]==0x40>>2);
        CHECK(v->vga.dac[6][0]==0xFC && v->vga.dac[6][2]==0x40 && v->vga.dac_bits==8);
        CHECK(!dosvm_fullscreen_leave(key,false));
        e500_clear();
    }
    g_boot.flags|=CBI_F_VBE_CTRL_VALID;
    printf("PASS fx-e500dos 8-bit guest DAC on a 6-bit adapter: entry kept, palette converted, guest model unchanged\n");
    /* 4. Capabilities D0=0 (DAC fixed at 6 bits): no 4F08h is asked. */
    g_boot.vbe_ctrl[10]=0;
    memset(fs_bios_calls,0,sizeof(fs_bios_calls));
    unsigned fixed_records=vbe_restore_logs;
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && v->vbe_hardware && !fs_bios_calls[8]);
    CHECK(vbe_restore_logs==fixed_records+1 && strstr(vbe_restore_log,"fn=4f08 ax=0000 bx=0800") &&
          strstr(vbe_restore_log,"decision=fixed-dac"));
    CHECK(!dosvm_fullscreen_leave(key,false));
    g_boot.vbe_ctrl[10]=1;
    /* 5. Real faults still return (driver rule 1): a non-zero display start
     * the firmware refuses to program, and 4F09h refused in a mode whose DAC
     * is not VGA compatible (ModeAttributes D5). The window's own VBE
     * calls again use the VM-only inventory (see 3). */
    g_boot.flags&=~CBI_F_VBE_CTRL_VALID;
    (void)vesa_call(v,0x4F08,0x0600,0,0);
    (void)vesa_call(v,0x4F07,0,0,100); CHECK(v->vbe_start==100*800);
    fs_bios_fail=0x4F07;
    CHECK(dosvm_fullscreen_enter(key)==DISPLAY_FULLSCREEN_WINDOWED && v->fullscreen_refusal==-EOPNOTSUPP && !v->fullscreen && !fs_display);
    fs_bios_fail=0;
    (void)vesa_call(v,0x4F07,0,0,0);
    fs_bios_hook=e500_display_refuses_08;
    CHECK(dosvm_fullscreen_enter(key)==DISPLAY_FULLSCREEN_WINDOWED && v->fullscreen_refusal==-EOPNOTSUPP && !v->fullscreen && !fs_display);
    CHECK(strstr(vbe_restore_log,"fn=4f08 ax=0000") && strstr(vbe_restore_log,"decision=fault"));
    fs_bios_hook=0;
    fs_bios_mode_flags=0x049B|0x20; fs_bios_fail=0x4F09;
    CHECK(dosvm_fullscreen_enter(key)==DISPLAY_FULLSCREEN_WINDOWED && v->fullscreen_refusal==-EOPNOTSUPP && !v->fullscreen && !fs_display);
    /* A VGA-compatible mode's palette goes through 3C8h/3C9h instead. */
    fs_bios_mode_flags=0x049B;
    memset(fs_card.dac,0,sizeof(fs_card.dac));
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && linear_palette_ports && fs_card.dac[5][0]==v->vga.dac[5][0]);
    CHECK(!dosvm_fullscreen_leave(key,false));
    fs_bios_fail=0;
    g_boot.flags|=CBI_F_VBE_CTRL_VALID;
    printf("PASS fx-e500dos real faults: refused non-zero display start, 4F08h without a firmware answer and non-VGA 4F09h still windowed; VGA DAC through ports\n");
    /* 6. VGA mode 13h full screen is untouched by the VBE services. */
    (void)vesa_call(v,0x4F02,3,0,0);
    fs_bios_fail=0x4F08;
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen);
    int10(v,0x0013,0,0,0);
    CHECK(v->fullscreen && !v->vbe_mode && !fullscreen_return && !v->fullscreen_error);
    CHECK(!dosvm_fullscreen_leave(key,false));
    fs_bios_fail=0;
    (void)vesa_call(v,0x4F02,3,0,0);
    printf("PASS fx-e500dos VGA mode 13h full screen unaffected\n");
    destroy(v,true); empty(); fs_expected_owner=0; fs_direct_available=direct; fs_vbe_available=false;
    fs_vbe_passthrough=passthrough; fs_lfb_bytes=0; fs_vbe_dac_reset=false; fs_dac_bits=8; e500_clear();
    edid_inventory=false; g_boot=saved;
    puts("PASS fx-e500dos E500 VBE full screen: boot-152 sequence, audit modes, DAC width, display start, palette path, real faults");
}
