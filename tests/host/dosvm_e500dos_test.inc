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
/* Round 2: every check of a DAC entry compares red, green and blue. */
static bool e500_card(unsigned index,uint8_t red,uint8_t green,uint8_t blue)
{ return fs_card.dac[index][0]==red && fs_card.dac[index][1]==green && fs_card.dac[index][2]==blue; }
static bool e500_model(const struct dosvm *v,unsigned index,uint8_t red,uint8_t green,uint8_t blue)
{ return v->vga.dac[index][0]==red && v->vga.dac[index][1]==green && v->vga.dac[index][2]==blue; }
/* 6-bit value on an 8-bit DAC: bit replication (dosvm_fullscreen.c dac_native). */
static uint8_t e500_up(uint8_t c) { return (uint8_t)((c&63)<<2|(c&63)>>4); }
/* Review F3: the VBE 2.0 protected-mode palette entry (Function 0Ah's
 * table), one entry at ES:0 through a DPMI selector, as fx-rfix-vesa does. */
static void e500_pm_palette_bl(struct dosvm *v,unsigned bl,unsigned index,const uint8_t entry[4])
{
    CHECK(!dosvm_write(v,0x20000,entry,4));
    v->dpmi.clients=1;v->dpmi.active=true;
    int ldt=dpmi_alloc_ldt(v,1,DPMI_CLIENT,0);CHECK(ldt>=0);
    dpmi_desc_set(v->dpmi.ldt[ldt],0x20000,3,0xF2,0);
    struct v86_frame f=vf(0,bl,1,index);f.tf.es=DPMI_SEL(ldt);
    CHECK(!dosvm_vbe_pm_palette(v,&f));
    dpmi_free_ldt(v,(unsigned)ldt);v->dpmi.clients=0;v->dpmi.active=false;
}
static void e500_pm_palette(struct dosvm *v,unsigned index,const uint8_t entry[4])
{ e500_pm_palette_bl(v,0,index,entry); }
/* Round 3 (review 2 N1): a firmware that refuses Function 09h only with
 * the retrace wait (BL=80h) and answers BL=00h. */
static int e500_refuses_09_retrace(struct biosvm_regs *r)
{
    if ((uint16_t)r->eax==0x4F09) fs_bios_fail=(r->ebx&255)==0x80 ? 0x4F09 : 0;
    return 0;
}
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
                                                 strstr(vbe_restore_log,"get_ax=014f") && strstr(vbe_restore_log,"width=6") &&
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
    /* The fake card's DAC width (the seam's 4F09h sets it): later suites
     * in the default sequence expect the one they found. */
    uint8_t card_bits=fs_card.dac_bits;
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
    /* Round 2 (review F2): a refused set is followed by the get; refused
     * too, the mode set's 6 bits stand (mode-set-width). */
    const struct e500_case narrow[]={{"refused",0x4F08,false},{"next-lower",0,true}};
    const char *const narrow_decision[]={"decision=mode-set-width","decision=adapter-width"};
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
        CHECK(vbe_restore_logs==records+1 && strstr(vbe_restore_log,"fn=4f08") && strstr(vbe_restore_log,narrow_decision[n]));
        CHECK(e500_card(5,0xE7>>2,0x83>>2,0x19>>2) && fs_card.dac_mask==v->vga.dac_mask);
        const uint8_t next[4]={0x40,0x80,0xFC,0};
        CHECK(!dosvm_write(v,0x20000,next,4));
        (void)vesa_call(v,0x4F09,0,1,6);
        CHECK(e500_card(6,0xFC>>2,0x80>>2,0x40>>2));
        CHECK(e500_model(v,6,0xFC,0x80,0x40) && v->vga.dac_bits==8);
        /* Review F3: the protected-mode entry converts as 4F09h does. */
        const uint8_t pm[4]={0x10,0xC4,0x88,0};
        e500_pm_palette(v,7,pm);
        CHECK(e500_card(7,0x88>>2,0xC4>>2,0x10>>2) && e500_model(v,7,0x88,0xC4,0x10));
        for (unsigned i=0;i<4;i++) dosvm_fullscreen_poll();
        CHECK(v->fullscreen && e500_card(5,0xE7>>2,0x83>>2,0x19>>2) && e500_card(6,0xFC>>2,0x80>>2,0x40>>2) &&
              e500_card(7,0x88>>2,0xC4>>2,0x10>>2));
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
    /* A VGA-compatible mode's palette goes through 3C8h/3C9h instead,
     * when the controller is VGA compatible too (round 2, review F4:
     * VbeInfoBlock Capabilities D1 clear, as biosvm_video_text). */
    fs_bios_mode_flags=0x049B;
    port_out(v,0x3C6,1,0x7F); port_out(v,0x3C8,1,5); port_out(v,0x3C9,1,0x2A); port_out(v,0x3C9,1,0x15); port_out(v,0x3C9,1,0x07);
    CHECK(v->vga.dac_mask==0x7F && e500_model(v,5,0x2A,0x15,0x07));
    g_boot.flags|=CBI_F_VBE_CTRL_VALID; g_boot.vbe_ctrl[10]=1|2; /* D1: not VGA compatible */
    CHECK(dosvm_fullscreen_enter(key)==DISPLAY_FULLSCREEN_WINDOWED && v->fullscreen_refusal==-EOPNOTSUPP && !v->fullscreen && !fs_display);
    g_boot.vbe_ctrl[10]=1;
    memset(fs_card.dac,0,sizeof(fs_card.dac));
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && linear_palette_ports);
    CHECK(e500_card(5,0x2A,0x15,0x07) && fs_card.dac_mask==0x7F);
    /* The guest's own 4F09h receives the firmware's refusal. */
    const uint8_t refused[4]={0x01,0x02,0x03,0};
    CHECK(!dosvm_write(v,0x20000,refused,4));
    struct v86_frame pal=vf(0x4F09,0,1,5); pal.es=0x2000;
    CHECK(!dosvm_vga_bios(v,&pal) && (uint16_t)pal.tf.eax==0x014F && e500_model(v,5,0x2A,0x15,0x07));
    /* Round 3 (review 2 N1, the reviewer's probe_pm_ports): the VBE 2.0
     * protected-mode palette entry (Function 0Ah) has no status for its
     * client; under the port fallback it skips the refusing firmware, the
     * model takes the entry and the worker loads it through 3C8h/3C9h,
     * with and without the retrace wait. Before: dropped (model 00 00 3f,
     * card 00 00 00). */
    const uint8_t pm_ports[4]={0x10,0x20,0x30,0}; /* blue, green, red */
    const uint8_t pm_wait[4]={0x05,0x2B,0x3E,0};
    unsigned calls09=fs_bios_calls[9];
    memset(fs_card.dac[9],0,3); memset(fs_card.dac[10],0,3);
    e500_pm_palette(v,9,pm_ports);
    e500_pm_palette_bl(v,0x80,10,pm_wait);
    CHECK(fs_bios_calls[9]==calls09 && e500_model(v,9,0x30,0x20,0x10) && e500_model(v,10,0x3E,0x2B,0x05));
    for (unsigned i=0;i<4;i++) dosvm_fullscreen_poll();
    CHECK(v->fullscreen && linear_palette_ports && !fullscreen_return && !v->fullscreen_error && fs_bios_calls[9]==calls09);
    CHECK(e500_card(9,0x30,0x20,0x10) && e500_card(10,0x3E,0x2B,0x05) && e500_card(5,0x2A,0x15,0x07) &&
          fs_card.dac_mask==0x7F);
    CHECK(!dosvm_fullscreen_leave(key,false));
    CHECK(e500_model(v,9,0x30,0x20,0x10) && e500_model(v,10,0x3E,0x2B,0x05));
    /* A refusal seen first by this entry (the firmware answers 4F09h BL=00h
     * but refuses BL=80h): the model takes the entry and the worker's own
     * BL=00h load puts it on the card through the firmware; no fallback. */
    fs_bios_fail=0;
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && v->vbe_hardware && !linear_palette_ports);
    for (unsigned i=0;i<2;i++) dosvm_fullscreen_poll();
    fs_bios_hook=e500_refuses_09_retrace;
    const uint8_t pm_first[4]={0x11,0x22,0x33,0};
    memset(fs_card.dac[11],0,3);
    e500_pm_palette_bl(v,0x80,11,pm_first);
    CHECK(e500_model(v,11,0x33,0x22,0x11));
    for (unsigned i=0;i<4;i++) dosvm_fullscreen_poll();
    CHECK(v->fullscreen && !linear_palette_ports && !fullscreen_return && !v->fullscreen_error && e500_card(11,0x33,0x22,0x11));
    fs_bios_hook=0;
    CHECK(!dosvm_fullscreen_leave(key,false));
    fs_bios_fail=0;
    g_boot.flags&=~CBI_F_VBE_CTRL_VALID; port_out(v,0x3C6,1,0xFF); g_boot.flags|=CBI_F_VBE_CTRL_VALID;
    printf("PASS fx-e500dos real faults: refused non-zero display start, 4F08h without a firmware answer, non-VGA mode or controller with 4F09h refused still windowed; VGA DAC through ports, 4F0Ah PM palette included\n");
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
    /* 7. Review F1 (all firmware-video machines, the T23 included): the
     * firmware answers 4F07h/4F08h/4F09h; the game selects an 8-bit DAC
     * with its own 4F08h inside the VBE full screen and loads entries with
     * 4F09h; the display worker's reloads must keep the adapter's 8 bits
     * (before the fix: card 39 20 06, a quarter of the intensity). Then
     * 8->6: an entry at 8 bits (the restore sets 8) and the game's 4F08h
     * back to 6 bits (before the fix: 6-bit values expanded into a 6-bit
     * DAC). */
    (void)vesa_call(v,0x4F02,3,0,0);
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen);
    (void)vesa_call(v,0x4F02,0x4103,0,0);
    CHECK(v->fullscreen && v->vbe_hardware && fs_dac_bits==6 && v->vga.dac_bits==6);
    dosvm_fullscreen_poll(); dosvm_fullscreen_poll();
    struct v86_frame wide=vesa_call(v,0x4F08,0x0800,0,0);
    CHECK((wide.tf.ebx>>8&255)==8 && fs_dac_bits==8 && v->vga.dac_bits==8);
    const uint8_t bright[4]={0x19,0x83,0xE7,0};
    CHECK(!dosvm_write(v,0x20000,bright,4));
    (void)vesa_call(v,0x4F09,0,1,5);
    CHECK(e500_card(5,0xE7,0x83,0x19));
    for (unsigned i=0;i<4;i++) dosvm_fullscreen_poll();
    CHECK(v->fullscreen && !fullscreen_return && !v->fullscreen_error && fs_card.dac_bits==8);
    CHECK(e500_card(5,0xE7,0x83,0x19) && e500_model(v,5,0xE7,0x83,0x19));
    /* With the width current, the adapter and guest widths agree again and
     * the owner gets the DAC ports (linear_grant): the guest's mask reaches
     * the card, the model catches up at the reclaim (fx-dosvesa), and the
     * worker's reloads leave both alone. */
    g_current=v->task; port_out(v,0x3C6,1,0xFE); g_current=&caller;
    for (unsigned i=0;i<4;i++) dosvm_fullscreen_poll();
    CHECK(e500_card(5,0xE7,0x83,0x19) && fs_card.dac_mask==0xFE);
    const uint8_t pm8[4]={0x10,0xC4,0x88,0};
    e500_pm_palette(v,7,pm8);
    for (unsigned i=0;i<4;i++) dosvm_fullscreen_poll();
    CHECK(e500_card(7,0x88,0xC4,0x10) && e500_card(5,0xE7,0x83,0x19));
    CHECK(!dosvm_fullscreen_leave(key,false) && !v->fullscreen && v->vga.dac_mask==0xFE && e500_model(v,7,0x88,0xC4,0x10));
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && v->vbe_hardware && fs_dac_bits==8 && v->vga.dac_bits==8);
    CHECK(e500_card(5,0xE7,0x83,0x19) && fs_card.dac_mask==0xFE);
    struct v86_frame narrowed=vesa_call(v,0x4F08,0x0600,0,0);
    CHECK((narrowed.tf.ebx>>8&255)==6 && fs_dac_bits==6 && v->vga.dac_bits==6);
    const uint8_t dim[4]={0x01,0x20,0x3F,0};
    CHECK(!dosvm_write(v,0x20000,dim,4));
    (void)vesa_call(v,0x4F09,0,1,6);
    for (unsigned i=0;i<4;i++) dosvm_fullscreen_poll();
    CHECK(v->fullscreen && !fullscreen_return && fs_card.dac_bits==6);
    CHECK(e500_card(6,0x3F,0x20,0x01) && e500_card(5,0xE7&63,0x83&63,0x19&63) && e500_model(v,5,0xE7&63,0x83&63,0x19&63));
    CHECK(fs_card.dac_mask==0xFE);
    CHECK(!dosvm_fullscreen_leave(key,false));
    g_current=v->task; port_out(v,0x3C6,1,0xFF); g_current=&caller;
    printf("PASS fx-e500dos guest 4F08h in the VBE full screen: 6->8 and 8->6 reloads at the adapter's width, mask kept\n");
    /* 8. Review F2: a firmware that refuses the 4F08h set and did not reset
     * its DAC at the mode set (8 bits kept from the 24 bpp desktop). The
     * display knows only the VBE reset rule's 6 until the get answers. The
     * guest keeps 6 bits; every load (4F09h, 4F0Ah, worker) is expanded
     * 6->8 by bit replication. Before round 2 the restore assumed 6. */
    fs_vbe_dac_reset=false; fs_dac_bits=8; fs_dac_set_refused=true; fs_dac_display_model=true;
    (void)vesa_call(v,0x4F02,3,0,0);
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen);
    unsigned queried=vbe_restore_logs;
    (void)vesa_call(v,0x4F02,0x4103,0,0);
    CHECK(v->fullscreen && v->vbe_hardware && fs_dac_bits==8 && fs_dac_recorded==8 && v->vga.dac_bits==6);
    CHECK(vbe_restore_logs==queried+1 && strstr(vbe_restore_log,"fn=4f08 ax=014f bx=0600") &&
          strstr(vbe_restore_log,"get_ax=004f get_bx=0801") && strstr(vbe_restore_log,"width=8") &&
          strstr(vbe_restore_log,"decision=queried-width"));
    const uint8_t six[4]={0x01,0x20,0x3F,0};
    CHECK(!dosvm_write(v,0x20000,six,4));
    (void)vesa_call(v,0x4F09,0,1,5);
    CHECK(e500_card(5,e500_up(0x3F),e500_up(0x20),e500_up(0x01)) && e500_model(v,5,0x3F,0x20,0x01));
    const uint8_t pm6[4]={0x10,0x08,0x2A,0};
    e500_pm_palette(v,7,pm6);
    CHECK(e500_card(7,e500_up(0x2A),e500_up(0x08),e500_up(0x10)) && e500_model(v,7,0x2A,0x08,0x10));
    for (unsigned i=0;i<4;i++) dosvm_fullscreen_poll();
    CHECK(v->fullscreen && !fullscreen_return && e500_card(5,0xFF,0x82,0x04) && e500_card(7,0xAA,0x20,0x41));
    CHECK(fs_card.dac_mask==v->vga.dac_mask);
    CHECK(!dosvm_fullscreen_leave(key,false));
    fs_dac_set_refused=false; fs_dac_display_model=false; fs_vbe_dac_reset=true; fs_dac_bits=6;
    (void)vesa_call(v,0x4F02,3,0,0);
    printf("PASS fx-e500dos refused 4F08h set: the BIOS's width (4F08h BL=01) is used, palettes expanded 6->8\n");
    destroy(v,true); empty(); fs_expected_owner=0; fs_direct_available=direct; fs_vbe_available=false;
    fs_vbe_passthrough=passthrough; fs_lfb_bytes=0; fs_vbe_dac_reset=false; fs_dac_bits=8; e500_clear();
    edid_inventory=false; g_boot=saved; fs_card.dac_bits=card_bits;
    puts("PASS fx-e500dos E500 VBE full screen: boot-152 sequence, audit modes, DAC width, display start, palette path, real faults");
}
