/* Stateful hardware bus, plus the real ownership service and syscall adapter. */
static bool fs_slow_aperture;
static unsigned fs_aperture_bytes;
static void card_access(void) {
    if (fs_slow_aperture && !(++fs_aperture_bytes%500)) g_ticks++; /* 2 us/byte */
}
static uint8_t card_read(void *arg,unsigned a) { card_access();return cvga_read_vram(arg,0xA0000+a); }
static void card_write(void *arg,unsigned a,uint8_t b) { card_access();cvga_write_vram(arg,0xA0000+a,b); }
static uint8_t card_in(void *arg,uint16_t p) { return cvga_read_port(arg,p,0); }
static void card_out(void *arg,uint16_t p,uint8_t b) { cvga_write_port(arg,p,b); }
static struct vga_hardware_bus card_bus={&fs_card,card_in,card_out,card_read,card_write,true};
/* QEMU's std VGA has no 3C3h handler and reads 00h (hw/display/vga.c);
 * fx-egablank: 3C0h reads 00h while the attribute flip-flop selects data
 * (vga_ioport_read, VGA_ATT_W). */
static uint8_t qemu_in(void *arg,uint16_t p)
{
    const cvga_state *c=arg;
    return p==0x3C3 || (p==0x3C0 && c->attr_data_phase) ? 0 : cvga_read_port(arg,p,0);
}
static void qemu_out(void *arg,uint16_t p,uint8_t b) { if (p!=0x3C3) cvga_write_port(arg,p,b); }
static struct vga_hardware_bus qemu_bus={&fs_card,qemu_in,qemu_out,card_read,card_write,false};
static struct dosvm *fs_waiting_vm;
static uint64_t fs_park_tick;
static void delayed_fullscreen_park(void) {
    if (g_ticks>=fs_park_tick) fs_waiting_vm->fullscreen_parked=true;
}
/* Guest register tweaks, not provider presets. 13h has no unique BIOS
 * number for these rasters; preserve the entire programmed state. */
static void tweak_mode(cvga_state *g,unsigned width,unsigned height,bool chain)
{
    CHECK(cvga_set_bios_mode(g,0x13,0));
    if (height==240 || height==480) {
        const cvga_mode_params *v=cvga_find_mode(0x12);
        const unsigned vertical[]={6,7,9,0x10,0x11,0x12,0x15,0x16};
        for (unsigned i=0;i<ARRAY_SIZE(vertical);i++) g->crtc[vertical[i]]=v->crtc[vertical[i]];
    }
    g->crtc[9]=(g->crtc[9]&0xE0)|(height<=240 ? 1 : 0);
    if (width==360) {
        g->misc=0x67;
        g->crtc[0]=0x6B;g->crtc[1]=0x59;g->crtc[2]=0x5A;
        g->crtc[3]=0x8E;g->crtc[4]=0x5E;g->crtc[5]=0x8A;
        g->crtc[0x13]=45;
    }
    g->seq[4]=chain ? 0x0E : 6;
    g->crtc[0x14]=chain ? 0x40 : 0;
    g->crtc[0x17]=chain ? 0xA3 : 0xE3;
    g->display_changes++;
}
static cvga_state fs_saved,fs_captured;
static void test_fullscreen_transport(void)
{
    const unsigned modes[]={1,3,0x12,0x13};
    for (unsigned n=0;n<ARRAY_SIZE(modes);n++) {
        cvga_init(&fs_saved); CHECK(cvga_set_bios_mode(&fs_saved,modes[n],0));
        for (unsigned p=0;p<4;p++) for (unsigned a=0;a<CVGA_PLANE_SIZE;a++)
            fs_saved.plane[p][a]=(a*17u+(a>>8)*29u+p*37u)&255;
        for (unsigned i=0;i<256;i++) for (unsigned k=0;k<3;k++) fs_saved.dac[i][k]=(i*3+k*19)&63;
        fs_saved.latch[0]=0x12; fs_saved.latch[1]=0x67; fs_saved.latch[2]=0x91; fs_saved.latch[3]=0xAB;
        fs_saved.dac_index=37; fs_saved.dac_write_index=37; fs_saved.dac_component=2;
        fs_saved.seq_index=2; fs_saved.gc_index=4; fs_saved.crtc_index=12;
        fs_saved.attr_index=0x32; fs_saved.attr_data_phase=1;
        cvga_init(&fs_card);
        vga_hardware_load(&fs_saved,&card_bus);
        CHECK(!vga_hardware_verify(&fs_saved,&card_bus));
        fs_card.seq[1]^=0x20;
        CHECK(vga_hardware_verify(&fs_saved,&card_bus)==2);
        fs_card.seq[1]^=0x20;
        fs_card.gc[6]^=1;
        CHECK(vga_hardware_verify(&fs_saved,&card_bus)==4);
        fs_card.gc[6]^=1;
        CHECK(!vga_hardware_verify(&fs_saved,&qemu_bus));   /* 3C3h readback is adapter-defined */
        /* fx-acc4: a clock-select bit; bit 0 also moves the CRTC to 3B4h, so
         * the CRTC readback differed too (verify returned 9, not 1). */
        fs_card.misc^=0x04;
        CHECK(vga_hardware_verify(&fs_saved,&qemu_bus)==1);
        fs_card.misc^=0x04;
        vga_hardware_load(&fs_saved,&qemu_bus);
        CHECK(!memcmp(fs_saved.plane,fs_card.plane,sizeof(fs_card.plane)));
        CHECK(!memcmp(fs_saved.seq,fs_card.seq,sizeof(fs_card.seq)));
        CHECK(!memcmp(fs_saved.gc,fs_card.gc,sizeof(fs_card.gc)));
        CHECK(!memcmp(fs_saved.crtc,fs_card.crtc,sizeof(fs_card.crtc)));
        CHECK(!memcmp(fs_saved.attr,fs_card.attr,sizeof(fs_card.attr)));
        CHECK(!memcmp(fs_saved.dac,fs_card.dac,sizeof(fs_card.dac)));
        CHECK(!memcmp(fs_saved.latch,fs_card.latch,4));
        CHECK(fs_card.dac_component==2 && fs_card.dac_index==37);
        cvga_init(&fs_captured);
        vga_hardware_capture(&fs_captured,&qemu_bus);
        CHECK(fs_captured.enable==fs_saved.enable && fs_card.enable==fs_saved.enable);
        CHECK(!memcmp(fs_saved.plane,fs_captured.plane,sizeof(fs_card.plane)));
        CHECK(!memcmp(fs_saved.plane,fs_card.plane,sizeof(fs_card.plane)));
        CHECK(!memcmp(fs_saved.seq,fs_captured.seq,sizeof(fs_card.seq)));
        CHECK(!memcmp(fs_saved.gc,fs_captured.gc,sizeof(fs_card.gc)));
        CHECK(!memcmp(fs_saved.crtc,fs_captured.crtc,sizeof(fs_card.crtc)));
        CHECK(!memcmp(fs_saved.attr,fs_captured.attr,sizeof(fs_card.attr)));
        CHECK(!memcmp(fs_saved.dac,fs_captured.dac,sizeof(fs_card.dac)));
        CHECK(fs_captured.seq_index==fs_saved.seq_index && fs_captured.gc_index==fs_saved.gc_index &&
              fs_captured.crtc_index==fs_saved.crtc_index && fs_captured.attr_index==fs_saved.attr_index);
        /* fx-egablank: the flip-flop QEMU shows is captured and left as found. */
        CHECK(fs_captured.attr_data_phase && fs_card.attr_data_phase && fs_card.attr_index==0x32);
        cvga_geometry geometry;
        CHECK(cvga_get_geometry(&fs_captured,&geometry) && !geometry.blank);
        uint8_t captured_row[720],saved_row[720];
        unsigned width=cvga_render_row8(&fs_saved,0,saved_row,sizeof(saved_row),0);
        CHECK(width && cvga_render_row8(&fs_captured,0,captured_row,sizeof(captured_row),0)==width);
        CHECK(!memcmp(captured_row,saved_row,width));
        /* A real readable disabled bit is captured; an unavailable bit must
         * preserve BOTH possible model values rather than forcing enabled. */
        fs_card.enable=0;
        vga_hardware_read_registers(&fs_captured,&card_bus,false);
        CHECK(!fs_captured.enable);
        vga_hardware_read_registers(&fs_captured,&qemu_bus,false);
        CHECK(!fs_captured.enable);
        fs_card.enable=1;
        vga_hardware_read_registers(&fs_captured,&card_bus,false);
        CHECK(fs_captured.enable==1);
        if (modes[n]==0x13) {
            uint8_t before=cvga_read_vram(&fs_saved,0xA0000);
            CHECK(cvga_read_vram(&fs_captured,0xA0000)==before);
            cvga_write_vram(&fs_captured,0xA0000,before^0xFF);
            CHECK(cvga_read_vram(&fs_captured,0xA0000)==(uint8_t)(before^0xFF));
        }
    }
    puts("PASS full-screen VGA transport: text 01/03, planar 12, chain-4 13; all registers, DAC and 256 KiB planes; load latches/partial DAC; non-destructive capture");
}

static struct dosvm *refused_dpmi_vm;
static bool refused_dpmi_irq;
static void refuse_parked_dpmi(void)
{
    struct dosvm *v=refused_dpmi_vm;
    CHECK(v->fullscreen_parked && v->fullscreen_hold && !v->frame_pm);
    struct task *guest=g_current;
    /* Replay the trial's display pause, well beyond the 50 ms ISR guard.
     * The clock service can run while the guest's continuation sleeps. */
    g_ticks+=1578;
    v->irq.owed|=1u<<3;
    if (refused_dpmi_irq) v->irq.owed|=1u<<5;
    uint16_t owed=v->irq.owed;
    dosvm_irq_release(v);
    CHECK(v->irq.owed==owed && dosvm_irq_held(v,3));
    if (refused_dpmi_irq) CHECK(dosvm_irq_held(v,5));
    g_current=&caller;
    CHECK(dosvm_fullscreen_enter(dosvm_key(v))==DISPLAY_FULLSCREEN_WINDOWED);
    CHECK(!v->fullscreen_hold && !v->fullscreen && !v->fullscreen_error);
    g_current=guest;
    sleep_hook=0;
}
static void test_fullscreen_dpmi_refusal(void)
{
    /* A 32-bit DOS/4GW-style client: default PM INT10 reflection, explicit
     * 0300h translation, and an RM interrupt nested in a reflected IRQ. */
    for (unsigned route=0;route<3;route++) {
        window_fixtures();
        struct dosvm *v=dpmi_vm(true);
        /* This route inspects the private ROM frame itself. Select the
         * PIF compatibility path for the nested V86 INT; the fast route's
         * identical mode result and preserved hooks are checked by PIF. */
        v->slow_video=route==2;
        v->owner_pid=10; v->window_input=true;
        CHECK(dosvm_input_focus(dosvm_key(v),true));
        v86_start(); enter(v,true); CHECK(in_pm());
        uint16_t data=(uint16_t)cur.tf.ds;
        struct v86_frame before;
        if (route==2) {
            uint16_t ivt[2]={0,IRET_SEG};
            CHECK(!dosvm_write(v,0x0D*4,ivt,4));
            v->monitor.pic[0].imr&=(uint8_t)~(1u<<5);
            CHECK(dosvm_irq_raise(dosvm_key(v),5));
            const uint8_t in21[]={0xE4,0x21};
            exec(v,in21,sizeof(in21),13,0); /* trapped PM instruction */
            CHECK(!in_pm() && v->dpmi.depth==1 && dosvm_irq_held(v,5));
            before=v->dpmi.rec[0].saved;
            cur.tf.eax=0x13; v86_int(v,0x10);
        } else if (route==1) {
            rmcs_set(v,0x13,0,0x0202,0,0,0,0,0);
            cur.tf.ebx=0x10; cur.tf.ecx=0; cur.tf.es=data; cur.tf.edi=0x200;
            before=cur; int31(v,0x0300);
        } else {
            cur.tf.eax=0x13; before=cur; pm_int(v,0x10);
        }
        CHECK(!in_pm() && cur.tf.cs==0xF000 && cur.tf.eip==0x100);
        step(v,13,0); /* synthetic BIOS INT FE, including mode 13h */
        CHECK(!in_pm() && cur.tf.eip==0x102 && !v->monitor.vif);
        uint8_t mode; CHECK(!dosvm_read(v,0x449,&mode,1) && mode==0x13);
        struct v86_frame bios_result=cur;
        struct dpmi_record record=v->dpmi.rec[0];
        uint8_t stack[32]; uint32_t at=(cur.tf.user_ss<<4)+(uint16_t)cur.tf.user_esp;
        CHECK(!dosvm_read(v,at,stack,sizeof(stack)));
        v->irq.rm[3].active=true; v->irq.rm[3].tick=g_ticks-10;
        refused_dpmi_vm=v; refused_dpmi_irq=route==2;
        fs_refuse=true; v->fullscreen_hold=true; sleep_hook=refuse_parked_dpmi;
        g_current=v->task;
        dosvm_fullscreen_checkpoint(v); /* production park and wake */
        g_current=&caller;
        CHECK(!v->fullscreen_parked && !v->fullscreen_hold && !v->monitor.vif);
        CHECK(!memcmp(&cur,&bios_result,sizeof(cur)) && v->dpmi.depth==1);
        uint8_t after[32]; CHECK(!dosvm_read(v,at,after,sizeof(after)) && !memcmp(stack,after,sizeof(stack)));
        CHECK(!memcmp(&v->dpmi.rec[0].saved,&record.saved,sizeof(record.saved)));
        CHECK(dosvm_irq_held(v,3) && (!refused_dpmi_irq || dosvm_irq_held(v,5)));
        CHECK(!v->dpmi.rec[0].isr_expired);
        v->irq.rm[3].active=false; v->irq.owed=0;
        /* The guest completes the exact BIOS IRET, then its own IRQ IRET
         * if applicable, then the real host trampoline to PM. */
        step(v,13,0);
        if (route==2) {
            CHECK(!in_pm() && cur.tf.cs==IRET_SEG && cur.tf.eip==2);
            uint32_t value=0x20; CHECK(!v86_io(&v->monitor,0x20,1,true,&value));
            op1(v,0xCF);
        }
        CHECK(!in_pm() && cur.tf.cs==0xF000 && cur.tf.eip==DPMI_RM_RETURN);
        step(v,13,0);
        CHECK(in_pm() && v->frame_pm && !v->dpmi.depth && v->monitor.vif);
        CHECK(cur.tf.cs==before.tf.cs && cur.tf.user_ss==before.tf.user_ss &&
            cur.tf.user_esp==before.tf.user_esp && cur.tf.eip==before.tf.eip+(route==2 ? 0 : 2));
        CHECK(!(cur.tf.eflags&V86_VM) && (cur.tf.eflags&V86_IF));
        if (route==1) CHECK(!cf() && (rmcs32(v,0x1C)&0xFF)==0x13);
        unsigned pm_exits=v->perf.exits[5]; op1(v,0xFA); op1(v,0xFB);
        CHECK(v->perf.exits[5]>pm_exits && in_pm());
        fs_refuse=false;
        destroy(v,true); empty();
    }
    puts("PASS fx-biosvm2 refusal: 32-bit PM INT10/0300h mode 13h, held RM/DPMI IRQs across 1578-ms park, byte-identical BIOS stack/frame, IRET/trampoline resumes PM");
}
static void test_fullscreen_service(void)
{
    window_fixtures();
    memset(fs_bitmap,0xFF,sizeof(fs_bitmap));
    uint32_t old_flags=g_boot.flags,old_length=g_boot.test_request_len;
    char old_request[sizeof(g_boot.test_request)]; memcpy(old_request,g_boot.test_request,sizeof(old_request));
    static const char request[]="f3:vm-fullscreen run=12345678";
    g_boot.flags|=CBI_F_TEST_REQUEST; g_boot.test_request_len=sizeof(request)-1;
    memcpy(g_boot.test_request,request,sizeof(request));
    struct ciuki_dosvm_command w;
    CHECK(!create_window(0,"Fullscreen",&w));
    struct dosvm_key key={w.id,w.generation}; struct dosvm *v=dosvm_lookup(key);
    CHECK(!strcmp(v->probe,"vm-fullscreen") && strstr(last_record,"probe=vm-fullscreen "));
    CHECK(dosvm_input_focus(key,true));
    /* The fake CPU is parked at its host boundary, rather than executing
     * hardware VGA cycles. All service/PTE/owner operations are production. */
    v->fullscreen_parked=true;
    int10(v,0x0013,0,0,0);
    dosvm_vga_sync(v,true);
    uint32_t saved[32]; for (unsigned i=0;i<32;i++) as_lookup(&v->as,0xA0000+i*4096,&saved[i]);
    fs_refuse=true; CHECK(dosvm_fullscreen_enter(key)==DISPLAY_FULLSCREEN_WINDOWED && !v->fullscreen && !v->fullscreen_hold && !v->fullscreen_error);
    struct ciuki_dosvm_command attempt=command_for(key.id,key.generation);attempt.focused=1;
    CHECK(!dosvm_call(CIUKI_DOSVM_FOCUS,&attempt,sizeof(attempt)));
    attempt=command_for(key.id,key.generation);attempt.focused=1;
    CHECK(!dosvm_call(CIUKI_DOSVM_FULLSCREEN,&attempt,sizeof(attempt)) && !v->fullscreen && !v->fullscreen_error);
    struct ciuki_dosvm_command refused=command_for(key.id,key.generation);
    CHECK(!dosvm_call(CIUKI_DOSVM_STATUS,&refused,sizeof(refused)) &&
          !(refused.changed & CIUKI_DOSVM_FULLSCREEN_REFUSED));
    fs_refuse=false;
    uint64_t retry_tick=g_ticks;
    g_ticks+=50;
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && !v->fullscreen_error);
    /* fx-gamesquit round 3: a VGA-mode full screen (mode 13h: the adapter's
     * planes, held by the session) is no capture source. */
    {uint16_t shot_mode=0;uint32_t shot_lut[256];CHECK(dosvm_fullscreen_capture_info(&shot_mode,shot_lut)==-EOPNOTSUPP && !shot_mode);}
    CHECK(g_ticks-retry_tick<100);
    CHECK(!dosvm_fullscreen_leave(key,false) && !v->fullscreen && !v->fullscreen_hold);
    CHECK(!v->fullscreen_error && !fs_ports);
    fs_test_checkpoint_pin=true;
    fs_fail_checkpoint="vm-park";
    unsigned before=fs_begins;
    CHECK(dosvm_fullscreen_enter(key)==DISPLAY_FULLSCREEN_WINDOWED && !v->fullscreen && !v->fullscreen_hold && fs_begins==before);
    fs_fail_checkpoint="guest-grant";
    CHECK(dosvm_fullscreen_enter(key)==DISPLAY_FULLSCREEN_WINDOWED && !fs_display && !v->fullscreen && !v->fullscreen_hold);
    for (unsigned i=0;i<32;i++) { uint32_t pte;as_lookup(&v->as,0xA0000+i*4096,&pte);CHECK((pte&~0x60u)==(saved[i]&~0x60u)); }
    fs_fail_checkpoint=0;
    fs_stuck_blank=true;
    CHECK(dosvm_fullscreen_enter(key)==DISPLAY_FULLSCREEN_WINDOWED && !fs_display && !v->fullscreen && !v->fullscreen_hold);
    fs_stuck_blank=false;
    CHECK(!v->fullscreen_error && !fullscreen_owner && !fs_ports);
    /* A failure to restore after partial entry must still reach the owner. */
    fs_fail_checkpoint="guest-grant";fs_end_result=-EIO;
    CHECK(dosvm_fullscreen_enter(key)==-EIO && v->fullscreen_error==-EIO && !v->fullscreen_hold);
    fs_fail_checkpoint=0;fs_end_result=0;
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && fs_display);
    hardware=card_bus; vga_hardware_load(&v->vga,&hardware);
    for (unsigned i=0;i<32;i++) {
        uint32_t pte; CHECK(as_lookup(&v->as,0xA0000+i*4096,&pte)==0xA0000+i*4096);
        CHECK((pte&(PTE_U|PTE_W|PTE_PCD|PTE_PWT))==(PTE_U|PTE_W|PTE_PCD|PTE_PWT));
    }
    dosvm_fullscreen_switch(v->task); CHECK(fs_ports);
    /* fx-t30-dosvga: every decoded VGA register is the owner's (the
     * firmware provider's lease, direct profile); the rest stays denied. */
    for (unsigned p=0;p<65536;p++) CHECK(!!(fs_bitmap[p/8]&(1u<<(p%8)))==t30_direct_denied(p));
    CHECK((fs_bitmap[0x3BC/8]&0xF0)==0xF0); /* 3BCh-3BFh: parallel port, denied */
    CHECK(fs_bitmap[8192]==0xFF);
    dosvm_fullscreen_switch(&caller); CHECK(!fs_ports);
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x1D,1));
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x38,1));
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x153,1));
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x153,0));
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x53,1));
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x53,0));
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x1D,0));
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x38,0));
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x38,1)==false);
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x1C,1) && fullscreen_return);
    CHECK(!(v->kbd.held[0x1C>>3]&(1u<<(0x1C&7))));
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x1C,2) && dosvm_fullscreen_input(INPUT_KEY,0x1C,0));
    CHECK(dosvm_fullscreen_input(INPUT_REL,INPUT_X,10));
    fs_return_order=true;fs_exit_stage=0;fs_expected_owner=v;
    memcpy(fs_expected_ptes,saved,sizeof(saved));
    unsigned exits=fs_ends,returns=fs_watchdog_returns;
    dosvm_fullscreen_poll(); CHECK(!v->fullscreen && !fs_display && !fs_ports);
    CHECK(fs_exit_stage==3 && fs_ends==exits+1 && fs_watchdog_returns==returns+1);
    CHECK(strstr(last_dosvm_log,"revoke_result=0 restore_result=0"));
    fs_return_order=false;
    for (unsigned i=0;i<32;i++) { uint32_t pte; as_lookup(&v->as,0xA0000+i*4096,&pte); CHECK((pte&~0x60u)==(saved[i]&~0x60u)); }
    struct ciuki_input_event out;
    CHECK(dosvm_fullscreen_desktop_event(&out) && out.type==CIUKI_INPUT_RESYNC);
    CHECK(!dosvm_fullscreen_desktop_event(&out));
    dosvm_fullscreen_input(INPUT_KEY,0x38,0);
    v->fullscreen_parked=true;
    CHECK(!dosvm_fullscreen_enter(key)); hardware=card_bus;
    int32_t old_x=v->mouse.x;
    CHECK(dosvm_fullscreen_input(INPUT_REL,INPUT_X,10) && v->mouse.x>=old_x);
    CHECK(dosvm_fullscreen_input(INPUT_BTN,INPUT_LEFT,1) && (v->mouse.buttons&1));
    CHECK(dosvm_fullscreen_input(INPUT_BTN,INPUT_LEFT,0) && !(v->mouse.buttons&1));
    v->fullscreen_pause=true;
    dosvm_fullscreen_input(INPUT_KEY,0x38,1);
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x0F,1));
    dosvm_fullscreen_poll(); CHECK(!v->fullscreen && v->fullscreen_suspended);
    const uint16_t codes[]={0,0x38,0x0F,0x0F,0x38};
    for (unsigned i=0;i<5;i++) { CHECK(dosvm_fullscreen_desktop_event(&out)); CHECK(out.code==codes[i]); }
    CHECK(!dosvm_fullscreen_desktop_event(&out));
    CHECK(dosvm_input_focus(key,true) && !v->fullscreen_suspended);
    dosvm_fullscreen_input(INPUT_KEY,0x0F,0); dosvm_fullscreen_input(INPUT_KEY,0x38,0);
    v->fullscreen_parked=true; CHECK(!dosvm_fullscreen_enter(key)); hardware=card_bus;
    uint32_t *pd=P2V(v->as.pd_phys),*pt=P2V(pd[0]&~0xFFFu);
    pt[0xA0]|=0x40;
    dosvm_fullscreen_poll(); CHECK(fullscreen_frame_seen && strstr(last_dosvm_log,"fullscreen_first_frame"));
    v->idle.sleeping=true;
    g_ticks+=15000; dosvm_fullscreen_poll(); CHECK(v->fullscreen && fs_display);
    v->idle.sleeping=false; v->fullscreen_progress=g_ticks;
    g_ticks+=15000; dosvm_fullscreen_poll(); CHECK(!v->fullscreen && !fs_display);
    /* fx-fsframe: EGA/VGA loaders read for 10/20 s at the same trap IP.
     * Real completed BIOS reads (including cache hits) extend progress. */
    for (unsigned mode=0;mode<2;mode++) {
        int10(v,mode ? 0x13 : 0x0D,0,0,0); dosvm_vga_sync(v,true);
        v->fullscreen_parked=true; CHECK(!dosvm_fullscreen_enter(key)); hardware=card_bus;
        uint64_t began=g_ticks;
        for (unsigned second=0;second<(mode ? 20u : 10u);second++) {
            g_ticks+=1000;
            struct v86_frame read=disk_frame(0x0201);
            CHECK(!dosvm_bios(v,&read,0x13) && !(read.tf.eflags&V86_CF));
            dosvm_fullscreen_poll(); CHECK(v->fullscreen && !fullscreen_frame_seen);
        }
        CHECK(g_ticks-began>5000);
        pt[0xA0]|=0x40; dosvm_fullscreen_poll(); CHECK(v->fullscreen && fullscreen_frame_seen);
        CHECK(!dosvm_fullscreen_leave(key,false));
    }
    /* CPU/IRQ time counts even at the same sampled IP, but a progressing
     * guest that never stores still meets the absolute first-frame bound. */
    v->fullscreen_parked=true; CHECK(!dosvm_fullscreen_enter(key)); hardware=card_bus;
    while (g_ticks+1000<fullscreen_frame_deadline) {
        g_ticks+=1000; v->perf.guest_cycles++;
        dosvm_fullscreen_poll(); CHECK(v->fullscreen && !fullscreen_frame_seen);
    }
    g_ticks=fullscreen_frame_deadline; v->perf.guest_cycles++;
    dosvm_fullscreen_poll(); CHECK(!v->fullscreen && v->fullscreen_error==-ETIMEDOUT);
    CHECK(v->fullscreen_cause==DOSVM_FS_FIRST_FRAME_TIMEOUT && v->fullscreen_retry);
    /* A fresh mode set rearms; window presentation/capture alone does not. */
    struct ciuki_rect retry_damage;
    dosvm_vga_present(v,capture_row,frame_buffer,g_ticks,&retry_damage);
    CHECK(v->fullscreen_error==-ETIMEDOUT && v->fullscreen_retry);
    int10(v,0x0013,0,0,0);
    CHECK(!v->fullscreen_error && !v->fullscreen_retry);
    v->fullscreen_parked=true; CHECK(!dosvm_fullscreen_enter(key)); hardware=card_bus;
    /* Idle hints cannot excuse a no-frame guest with no actual progress. */
    v->idle.sleeping=true;
    g_ticks+=FS_PROGRESS_MS-1; dosvm_fullscreen_poll(); CHECK(v->fullscreen);
    g_ticks++; dosvm_fullscreen_poll();
    CHECK(!v->fullscreen && !fs_display && v->fullscreen_error==-ETIMEDOUT && v->fullscreen_retry);
    CHECK(v->fullscreen_cause==DOSVM_FS_FIRST_FRAME_TIMEOUT);
    v->idle.sleeping=false;
    uint8_t pixel=0x47;
    CHECK(!dosvm_write(v,0xA0000,&pixel,1));
    CHECK(!v->fullscreen_error && !v->fullscreen_retry); /* later first store */
    puts("PASS fx-fsframe: mode 0Dh/13h loaders 10/20 s, completed disk progress, CPU/IRQ progress, absolute bound, dead guest at 15 s, mode/store recovery without capture credit");
    /* The same ordered leave handles a synchronous clean exit, a watchdog
     * return after successful recovery, and a reported restoration failure. */
    for (unsigned failure=0;failure<2;failure++) {
        v->fullscreen_parked=true;CHECK(!dosvm_fullscreen_enter(key));hardware=card_bus;
        fs_return_order=true;fs_exit_stage=0;fs_end_result=failure ? -EIO : 0;
        exits=fs_ends;
        if (!failure) CHECK(!dosvm_fullscreen_leave(key,false));
        else { fullscreen_return=true;dosvm_fullscreen_poll(); }
        CHECK(fs_exit_stage==3 && fs_ends==exits+1 && !fs_display && !v->fullscreen && !fs_ports);
        CHECK(!fullscreen_owner && !fullscreen_busy && !v->fullscreen_hold);
        CHECK(v->fullscreen_error==fs_end_result);
        CHECK(strstr(last_dosvm_log,failure ? "revoke_result=0 restore_result=-5" : "revoke_result=0 restore_result=0"));
        fs_return_order=false;fs_end_result=0;
    }
    /* Slow UC capture plus native recovery; a stuck VM cannot consume the
     * recovery budget or retain its physical aperture/port lease. */
    for (unsigned delay=0;delay<3;delay++) {
        bool stuck=delay==2;
        v->fullscreen_parked=true;v->fullscreen_suspended=false;
        CHECK(!dosvm_fullscreen_enter(key));hardware=card_bus;
        v->started=true;v->fullscreen_parked=delay==0;
        if (stuck) {
            uint64_t began=g_ticks;unsigned before=fs_ends;
            /* Negative control: the old 2 s handshake expires while leaving
             * the physical display/owner in place, without desktop restore. */
            CHECK(park(v,2000)==-EBUSY && g_ticks-began==2000);
            unhold(v);
            CHECK(v->fullscreen && fs_display && fullscreen_owner==v && fs_ends==before);
            puts("F1-80 old park policy elapsed_ms=2000 result=-16 desktop_restored=0 PASS");
        }
        if (delay==1) {
            fs_waiting_vm=v;fs_park_tick=g_ticks+100;sleep_hook=delayed_fullscreen_park;
        }
        fs_slow_aperture=true;fs_aperture_bytes=0;fs_recovery_ms=160;
        /* fx-22: the guest stored through every aperture page (a game), so
         * the dirty-page capture reads back all 256 KiB as before. */
        { uint32_t *gpd=P2V(v->as.pd_phys),*gpt=P2V(gpd[0]&~0xFFFu); for (unsigned i=0xA0;i<0xC0;i++) gpt[i]|=0x40u; }
        uint64_t began=g_ticks;unsigned before=fs_ends;
        fullscreen_return=true;dosvm_fullscreen_poll();
        sleep_hook=0;fs_waiting_vm=0;
        CHECK(!v->fullscreen && !fs_display && !fs_ports && fs_ends==before+1);
        CHECK(g_ticks-began<=2000 && !fullscreen_owner && !v->fullscreen_hold);
        CHECK(v->fullscreen_suspended==!!stuck);
        CHECK(!stuck || v->fullscreen_error==-ETIMEDOUT);
        for (unsigned i=0;i<32;i++) {
            uint32_t pte;as_lookup(&v->as,0xA0000+i*4096,&pte);
            CHECK((pte&~0x60u)==(saved[i]&~0x60u));
        }
        /* Resume a C transport continuation after revocation: no physical
         * port/aperture access may escape, even though the task stays alive. */
        struct task *prior=g_current;g_current=v->task;
        uint8_t byte=0x5a;fs_write(&byte,0,0);CHECK(byte==0x5a && fs_read(&byte,0)==0xff);
        CHECK(fs_in(0,0x3c4)==0xff);fs_out(0,0x3c4,4);
        /* A later lease must not reauthorize this old continuation. */
        static struct dosvm later_owner;
        later_owner.task=prior;later_owner.fullscreen=true;
        fullscreen_owner=&later_owner;fullscreen_service_task=prior;
        fs_write(&byte,0,0);CHECK(byte==0x5a && fs_read(&byte,0)==0xff);
        CHECK(fs_in(0,0x3c4)==0xff);fs_out(0,0x3c4,4);
        fullscreen_owner=0;
        g_current=prior;
        printf("F1-80 VM park_delay=%u stuck=%u watchdog-return->desktop-restored=%llums aperture_bytes=%u PASS\n",
               delay==1 ? 100u : 0u,stuck,(unsigned long long)(g_ticks-began),fs_aperture_bytes);
        fs_slow_aperture=false;fs_recovery_ms=0;v->fullscreen_suspended=false;
    }
    v->fullscreen_parked=true; CHECK(!dosvm_fullscreen_enter(key)); hardware=card_bus;
    CHECK(!dosvm_stop(key,DOSVM_FAULT) && !fs_ports);
    dosvm_fullscreen_poll(); CHECK(!v->fullscreen && !fs_display);
    struct ciuki_dosvm_command close=command_for(key.id,key.generation);
    CHECK(!finish_test_vm(&close,sizeof(close))); empty();
    fs_test_checkpoint_pin=false;
    g_boot.flags=old_flags; g_boot.test_request_len=old_length; memcpy(g_boot.test_request,old_request,sizeof(old_request));
    puts("PASS full-screen service: refusal/rollback, UC aperture grant/revoke, task-local ports, Alt+Enter/Tab consumed, PS/2/USB mouse path, pause/resume, watchdog and fault cleanup");
    puts("PASS f3-39 VM refusal: windowed continuation has no owner error/port/PTE grant; actual rollback failure remains EIO");
    puts("PASS f3-26 full-screen: pre-mutation checkpoint failure, rollback before guest grant, VGA register readback, first-write evidence and bounded first-frame timeout");
    puts("PASS f3-36 VM exit: clean and return-or-fault watchdog share revoke -> capture -> restore, one lease return, exact PTE/port cleanup, restore result and failure surfaced");
}
static void test_fullscreen_more_modes(void)
{
    window_fixtures();
    struct ciuki_dosvm_command w;CHECK(!create_window(0,"More modes",&w));
    struct dosvm_key key={w.id,w.generation};struct dosvm *v=dosvm_lookup(key);
    CHECK(dosvm_input_focus(key,true));v->fullscreen_parked=true;
    const unsigned heights[]={200,240,400,480};
    for (unsigned wide=0;wide<2;wide++) for (unsigned h=0;h<4;h++) for (unsigned chain=0;chain<2;chain++) {
        int10(v,0x13,0,0,0);dosvm_vga_sync(v,true);
        unsigned width=wide ? 360 : 320;tweak_mode(&v->vga,width,heights[h],chain);guest_programmed_all(v);
        for (unsigned p=0;p<4;p++) memset(v->vga.plane[p],p+1,CVGA_PLANE_SIZE);
        cvga_geometry g;CHECK(cvga_get_geometry(&v->vga,&g) && g.width==width && g.height==heights[h]);
        CHECK(!dosvm_fullscreen_enter(key));hardware=card_bus;vga_hardware_load(&v->vga,&hardware);
        uint8_t pixels[640];CHECK(cvga_render_row8(&fs_card,0,pixels,sizeof(pixels),0)==width && pixels[0]);
        uint32_t *pd=P2V(v->as.pd_phys),*pt=P2V(pd[0]&~0xFFFu);pt[0xA0]|=0x40;
        dosvm_fullscreen_poll();CHECK(fullscreen_frame_seen);
        CHECK(!dosvm_fullscreen_leave(key,false) && !fs_display && !fs_ports && !v->fullscreen_hold);
        CHECK(cvga_get_geometry(&v->vga,&g) && g.width==width && g.height==heights[h]);
    }
    const unsigned planar[]={0x0D,0x0E,0x10,0x11,0x12,0x12};
    for (unsigned i=0;i<ARRAY_SIZE(planar);i++) {
        int10(v,planar[i],0,0,0);dosvm_vga_sync(v,true);
        if (i==5) {
            const cvga_mode_params *p=cvga_find_mode(0x13);
            const unsigned vertical[]={6,7,9,0x10,0x11,0x12,0x15,0x16};
            for (unsigned k=0;k<ARRAY_SIZE(vertical);k++) v->vga.crtc[vertical[k]]=p->crtc[vertical[k]];
            v->vga.crtc[9]&=0xE0;
            guest_programmed_all(v);
        }
        memset(v->vga.plane[0],255,CVGA_PLANE_SIZE);
        CHECK(!dosvm_fullscreen_enter(key));hardware=card_bus;vga_hardware_load(&v->vga,&hardware);
        uint8_t pixels[640];cvga_geometry g;CHECK(cvga_get_geometry(&v->vga,&g));
        CHECK(cvga_render_row8(&fs_card,0,pixels,sizeof(pixels),0)==g.width && pixels[0]);
        uint32_t *pd=P2V(v->as.pd_phys),*pt=P2V(pd[0]&~0xFFFu);pt[0xA0]|=0x40;
        dosvm_fullscreen_poll();CHECK(fullscreen_frame_seen);CHECK(!dosvm_fullscreen_leave(key,false));
    }
    struct ciuki_dosvm_command close=command_for(key.id,key.generation);
    CHECK(!finish_test_vm(&close,sizeof(close)));empty();
    puts("PASS f3-37 VGA: 16 chain-4/unchained 320/360 x200/240/400/480 variants and planar 0d/0e/10/11/12 plus 640x400, enter/nonblack frame/dirty-store proof/capture/return");
}
/* fx-gamesquit round 4 (lead decision 2): screen snapshots of VGA-mode full
 * screens whose picture only the adapter holds. Planar fixtures on the
 * stateful card: an unchained Mode X raster (320x240, register-programmed,
 * its CRTC start and DAC entries written by the direct owner on the
 * adapter only), chain-4 mode 13h and 16-colour mode 12h (its internal
 * palette written on the adapter only). The shot equals the card's own
 * scanout (cvga_render_row8 of the card, DAC expanded from six bits), reads
 * only the visible bytes of the pages the guest wrote (fullscreen_dirty),
 * leaves the card's registers, indexes and attribute flip-flop as the
 * guest left them, the model untouched and the owner in full screen; a
 * guest that does not park in time is refused and resumes. */
static uint32_t snap_colour(unsigned c, unsigned bits) { return bits==8 ? c&255u : ((c&63u)<<2)|((c&63u)>>4); }
static void snapshot_expect(struct dosvm_vga_snapshot *s, unsigned width, unsigned height)
{
    static uint8_t line[2048];
    static uint32_t row[2048];
    unsigned bits=fs_card.dac_bits==8 ? 8 : 6;
    for (unsigned y=0;y<height;y++) {
        CHECK(cvga_render_row8(&fs_card,y,line,sizeof(line),0)==width);
        CHECK(!dosvm_vga_snapshot_row(s,y,row));
        for (unsigned x=0;x<width;x++) {
            const uint8_t *c=fs_card.dac[line[x]];
            uint32_t want=snap_colour(c[0],bits)<<16|snap_colour(c[1],bits)<<8|snap_colour(c[2],bits);
            if (row[x]!=want) { printf("snapshot %u,%u index %u: %06x expected %06x\n",x,y,line[x],row[x],want); CHECK(false); }
        }
    }
    CHECK(dosvm_vga_snapshot_row(s,height,row)==-EIO);
}
static void snapshot_indexes(uint8_t out[6])
{
    out[0]=fs_card.seq_index; out[1]=fs_card.gc_index; out[2]=fs_card.crtc_index;
    out[3]=fs_card.attr_index; out[4]=fs_card.attr_data_phase; out[5]=fs_card.dac_write_index;
}
static void test_fullscreen_snapshot(void)
{
    window_fixtures();
    struct ciuki_dosvm_command w;CHECK(!create_window(0,"Snapshot",&w));
    struct dosvm_key key={w.id,w.generation};struct dosvm *v=dosvm_lookup(key);
    CHECK(dosvm_input_focus(key,true));v->fullscreen_parked=true;
    struct dosvm_vga_snapshot *shot=malloc(dosvm_vga_snapshot_bytes());CHECK(shot);
    static cvga_state model;
    unsigned width=0,height=0;
    /* 1. Mode X 320x240 (unchained, byte mode, 80 bytes a row). */
    int10(v,0x13,0,0,0);dosvm_vga_sync(v,true);tweak_mode(&v->vga,320,240,false);
    for (unsigned p=0;p<4;p++) for (unsigned a=0;a<CVGA_PLANE_SIZE;a++) v->vga.plane[p][a]=(uint8_t)((a*7u+p*61u)&255);
    for (unsigned i=0;i<256;i++) for (unsigned k=0;k<3;k++) v->vga.dac[i][k]=(uint8_t)((i+k*21u)&63);
    guest_programmed_all(v);
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen);hardware=card_bus;vga_hardware_load(&v->vga,&hardware);
    CHECK(fs_card.dac_bits!=8);
    /* The owner draws and pans on the adapter: page flip to 1000h, new
     * pixels in plane page 1, palette entries 0-255 rewritten. */
    fs_card.crtc[12]=0x10;fs_card.crtc[13]=0x00;
    for (unsigned p=0;p<4;p++) for (unsigned a=0x1000;a<0x2000;a++) fs_card.plane[p][a]=(uint8_t)(a^(p*0x35u));
    for (unsigned i=0;i<256;i++) { fs_card.dac[i][0]=(uint8_t)(63-(i&63)); fs_card.dac[i][1]=(uint8_t)((i>>2)&63); fs_card.dac[i][2]=(uint8_t)(i&63); }
    fullscreen_dirty=0x3;   /* guest pages A0000h, A1000h: plane pages 0, 1 (and 8, 9) */
    outb(0x3C4,2);outb(0x3CE,5);outb(0x3D4,0x0C);outb(0x3C8,0x33);
    /* Attribute index 11h with the source bit, the flip-flop back in its
     * index state: an IBM VGA reads 3C0h the same in both states, so only
     * that state is restored there (the return's capture shares this). */
    (void)inb(0x3DA);outb(0x3C0,0x31);outb(0x3C0,fs_card.attr[0x11]);
    uint8_t before[6],after[6];snapshot_indexes(before);
    uint8_t seq2=fs_card.seq[2],seq4=fs_card.seq[4],gc4=fs_card.gc[4],gc5=fs_card.gc[5],gc8=fs_card.gc[8];
    memcpy(&model,&v->vga,sizeof(model));
    CHECK(!dosvm_fullscreen_vga_snapshot(shot,&width,&height) && width==320 && height==240);
    snapshot_expect(shot,width,height);
    /* Visible plane bytes 1000h..5AFFh (pages 1-5) in stale pages {0,1,8,9}: page 1, four planes. */
    CHECK(snapshot_read_bytes==4u*4096u);
    snapshot_indexes(after);CHECK(!memcmp(before,after,sizeof(before)));
    CHECK(fs_card.seq[2]==seq2 && fs_card.seq[4]==seq4 && fs_card.gc[4]==gc4 && fs_card.gc[5]==gc5 && fs_card.gc[8]==gc8);
    CHECK(!memcmp(&model,&v->vga,sizeof(model)));
    CHECK(v->fullscreen && !v->fullscreen_hold && !fullscreen_busy && !fullscreen_revoked && !fullscreen_return);
    CHECK(fullscreen_owner==v && strstr(last_dosvm_log,"fullscreen_snapshot") && strstr(last_dosvm_log,"kind=vga width=320 height=240"));
    dosvm_fullscreen_switch(v->task);CHECK(fs_ports && fs_grant.owner && fs_grant.direct);   /* the direct grant reopens */
    /* A guest that does not reach its checkpoint keeps running: refused, released. */
    v->fullscreen_parked=false;uint64_t began=g_ticks;
    CHECK(dosvm_fullscreen_vga_snapshot(shot,&width,&height)==-EBUSY);
    CHECK(g_ticks-began>=FS_SNAPSHOT_PARK_MS && g_ticks-began<FS_SNAPSHOT_PARK_MS+10);
    CHECK(!v->fullscreen_hold && !fullscreen_busy && v->fullscreen && !fullscreen_revoked);
    v->fullscreen_parked=true;
    /* A transition in flight: refused at once, nothing held. */
    fullscreen_busy=true;CHECK(dosvm_fullscreen_vga_snapshot(shot,&width,&height)==-EBUSY);fullscreen_busy=false;
    CHECK(!v->fullscreen_hold);
    {uint16_t shot_mode=0;uint32_t shot_lut[256];CHECK(dosvm_fullscreen_capture_info(&shot_mode,shot_lut)==-EOPNOTSUPP);}
    CHECK(dosvm_fullscreen_dac_snapshot(shot->lut)==-EOPNOTSUPP);   /* a VGA mode: the planes path */
    CHECK(!dosvm_fullscreen_leave(key,false) && !v->fullscreen && !v->fullscreen_hold);
    CHECK(dosvm_fullscreen_vga_snapshot(shot,&width,&height)==-EOPNOTSUPP);   /* no full screen */
    /* 2. Chain-4 mode 13h: only the bytes scanout reads (every fourth offset, four planes). */
    int10(v,0x13,0,0,0);dosvm_vga_sync(v,true);
    for (unsigned p=0;p<4;p++) for (unsigned a=0;a<CVGA_PLANE_SIZE;a++) v->vga.plane[p][a]=(uint8_t)((a*3u+p*17u)&255);
    /* QEMU's std VGA bus: 3C0h reads 00h in the data state, so the guest's
     * half-written attribute pair is seen and left as found. */
    CHECK(!dosvm_fullscreen_enter(key));hardware=qemu_bus;vga_hardware_load(&v->vga,&hardware);
    for (unsigned p=0;p<4;p++) for (unsigned a=0;a<0x1000;a+=4) fs_card.plane[p][a]=(uint8_t)(0xC0+p);
    fs_card.dac[0xC2][0]=63;fs_card.dac[0xC2][1]=0;fs_card.dac[0xC2][2]=31;
    fullscreen_dirty=0x1;   /* plane page 0 (fx-egavideo: A0000h-A0FFFh decodes no B8000h alias page) */
    (void)inb(0x3DA);outb(0x3C0,0x32);   /* index 12h, flip-flop in its data state */
    snapshot_indexes(before);CHECK(before[4]);
    CHECK(!dosvm_fullscreen_vga_snapshot(shot,&width,&height) && width==320 && height==200);
    snapshot_expect(shot,width,height);
    CHECK(snapshot_read_bytes==1u*1024u*4u);
    snapshot_indexes(after);CHECK(!memcmp(before,after,sizeof(before)));
    hardware=card_bus;
    {uint32_t row[320];CHECK(!dosvm_vga_snapshot_row(shot,0,row) && row[2]==0xff007du);}
    CHECK(!dosvm_fullscreen_leave(key,false));
    /* 3. Mode 12h: the direct owner's own internal palette is read back. */
    int10(v,0x12,0,0,0);dosvm_vga_sync(v,true);
    for (unsigned p=0;p<4;p++) memset(v->vga.plane[p],p==0 ? 0xFF : 0,CVGA_PLANE_SIZE);   /* colour 1 everywhere */
    CHECK(!dosvm_fullscreen_enter(key));hardware=card_bus;vga_hardware_load(&v->vga,&hardware);
    fs_card.attr[1]=0x3C;CHECK(v->vga.attr[1]!=0x3C);
    fs_card.dac[0x3C][0]=10;fs_card.dac[0x3C][1]=20;fs_card.dac[0x3C][2]=30;
    fullscreen_dirty=0;   /* nothing written: the planes come from the model */
    snapshot_indexes(before);
    CHECK(!dosvm_fullscreen_vga_snapshot(shot,&width,&height) && width==640 && height==480);
    snapshot_expect(shot,width,height);
    CHECK(!snapshot_read_bytes);
    snapshot_indexes(after);CHECK(!memcmp(before,after,sizeof(before)) && (fs_card.attr_index&0x20));
    {uint32_t row[640];CHECK(!dosvm_vga_snapshot_row(shot,479,row) && row[639]==((uint32_t)snap_colour(10,6)<<16|snap_colour(20,6)<<8|snap_colour(30,6)));}
    CHECK(!dosvm_fullscreen_leave(key,false));
    free(shot);
    struct ciuki_dosvm_command close=command_for(key.id,key.generation);
    CHECK(!finish_test_vm(&close,sizeof(close)));empty();
    puts("PASS fx-gamesquit round 4 VGA snapshots: Mode X page flip and DAC on the adapter, chain-4 13h, planar 12h internal palette; visible bytes of written pages only, registers/indexes/flip-flop kept, model untouched, owner keeps the direct grant; park timeout refused");
}
/* fx-dosfull: STATUS reports a graphics mode (the DOS Box enters full screen
 * at a program's first one, Windows 98 Resource Kit ch. 25 "Running Games")
 * and whether the last full-screen entry or return was the user's Alt+Enter,
 * the only transition the DOS Box remembers per program. The DOS Box's own
 * request, a mode change or a refused entry is no choice. */
static uint32_t dosfull_status(struct dosvm_key key)
{
    struct ciuki_dosvm_command s=command_for(key.id,key.generation);
    CHECK(!dosvm_call(CIUKI_DOSVM_STATUS,&s,sizeof(s)));
    return s.changed&(CIUKI_DOSVM_GRAPHICS|CIUKI_DOSVM_FULLSCREEN_HOTKEY|CIUKI_DOSVM_FULL_SCREEN|CIUKI_DOSVM_FULLSCREEN_REFUSED);
}
static void dosfull_hotkey(struct dosvm *v)
{
    struct ciuki_input_event out;
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x38,1));
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x1C,1));
    v->fullscreen_parked=true; dosvm_fullscreen_poll();
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x1C,0));
    dosvm_fullscreen_input(INPUT_KEY,0x38,0);
    while (dosvm_fullscreen_desktop_event(&out)) {}
    if (v->fullscreen) hardware=card_bus;
}
static void test_fullscreen_dosfull(void)
{
    window_fixtures();
    struct ciuki_dosvm_command w; CHECK(!create_window(0,"Usage",&w));
    struct dosvm_key key={w.id,w.generation}; struct dosvm *v=dosvm_lookup(key);
    CHECK(v && w.video_mode==3 && !dosfull_status(key));
    CHECK(dosvm_input_focus(key,true));
    struct ciuki_dosvm_command f=command_for(key.id,key.generation); f.focused=1;
    CHECK(!dosvm_call(CIUKI_DOSVM_FOCUS,&f,sizeof(f)));
    v->fullscreen_parked=true;
    /* INT 10h mode 13h: a BIOS graphics mode in the BDA. */
    int10(v,0x0013,0,0,0); dosvm_vga_sync(v,true);
    struct ciuki_dosvm_command s=command_for(key.id,key.generation);
    CHECK(!dosvm_call(CIUKI_DOSVM_STATUS,&s,sizeof(s)) && s.video_mode==0x13);
    CHECK(dosfull_status(key)==CIUKI_DOSVM_GRAPHICS);
    /* The DOS Box's automatic request enters: not the user's choice. */
    f=command_for(key.id,key.generation); f.focused=1;
    CHECK(!dosvm_call(CIUKI_DOSVM_FULLSCREEN,&f,sizeof(f)) && v->fullscreen); hardware=card_bus;
    CHECK(dosfull_status(key)==(CIUKI_DOSVM_GRAPHICS|CIUKI_DOSVM_FULL_SCREEN));
    /* Alt+Enter returns to the window: the user's choice. */
    dosfull_hotkey(v); CHECK(!v->fullscreen && !fs_display);
    CHECK(dosfull_status(key)==(CIUKI_DOSVM_GRAPHICS|CIUKI_DOSVM_FULLSCREEN_HOTKEY));
    /* Alt+Enter in the window enters: the user's choice again. */
    dosfull_hotkey(v); CHECK(v->fullscreen && fs_display);
    CHECK(dosfull_status(key)==(CIUKI_DOSVM_GRAPHICS|CIUKI_DOSVM_FULL_SCREEN|CIUKI_DOSVM_FULLSCREEN_HOTKEY));
    /* An ordered return the user did not ask for (a VBE mode change, the
     * DOS Box leaving for a notice) clears it. */
    v->fullscreen_parked=true; CHECK(!dosvm_fullscreen_leave(key,false) && !v->fullscreen);
    CHECK(dosfull_status(key)==CIUKI_DOSVM_GRAPHICS);
    /* A refused Alt+Enter (the QEMU readback, f3-29) changes nothing: the
     * game continues in its window, one refusal record. */
    dosfull_hotkey(v); dosfull_hotkey(v);
    CHECK(!v->fullscreen && dosfull_status(key)==(CIUKI_DOSVM_GRAPHICS|CIUKI_DOSVM_FULLSCREEN_HOTKEY));
    uint32_t refusals=v->fullscreen_refusals; fs_refuse=true;
    dosfull_hotkey(v);
    CHECK(!v->fullscreen && v->fullscreen_refusals==refusals+1 && strstr(last_dosvm_log,"continuation=windowed"));
    CHECK(dosfull_status(key)==(CIUKI_DOSVM_GRAPHICS|CIUKI_DOSVM_FULLSCREEN_HOTKEY));
    f=command_for(key.id,key.generation); f.focused=1;
    CHECK(!dosvm_call(CIUKI_DOSVM_FULLSCREEN,&f,sizeof(f)) && !v->fullscreen && v->fullscreen_refusals==refusals+2);
    CHECK(dosfull_status(key)==(CIUKI_DOSVM_GRAPHICS|CIUKI_DOSVM_FULLSCREEN_HOTKEY));
    fs_refuse=false;
    /* Text modes are not graphics; registers alone (a tweaked Mode X with
     * the BDA still at 3) and a VBE mode are. */
    int10(v,0x0003,0,0,0); dosvm_vga_sync(v,true);
    CHECK(!(dosfull_status(key)&CIUKI_DOSVM_GRAPHICS));
    uint8_t mono=7; CHECK(!dosvm_write(v,0x449,&mono,1)); CHECK(!(dosfull_status(key)&CIUKI_DOSVM_GRAPHICS));
    uint8_t text=3; CHECK(!dosvm_write(v,0x449,&text,1));
    tweak_mode(&v->vga,320,240,false); guest_programmed_all(v); CHECK(dosfull_status(key)&CIUKI_DOSVM_GRAPHICS);
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen);
    CHECK(dosfull_status(key)&CIUKI_DOSVM_GRAPHICS);
    CHECK(!dosvm_fullscreen_leave(key,false));
    int10(v,0x0003,0,0,0); dosvm_vga_sync(v,true); CHECK(!(dosfull_status(key)&CIUKI_DOSVM_GRAPHICS));
    v->vbe_mode=0x101; CHECK(dosfull_status(key)&CIUKI_DOSVM_GRAPHICS); v->vbe_mode=0;
    struct ciuki_dosvm_command close=command_for(key.id,key.generation);
    CHECK(!finish_test_vm(&close,sizeof(close))); empty();
    puts("PASS fx-dosfull STATUS: graphics in BIOS 13h, register-only Mode X and VBE (not text 3/7); Alt+Enter entry/return marked as the user's choice, own request, ordered return and refusals not");
}
static int vbe_changing_row(void *arg,unsigned y,const void *pixels,unsigned bytes)
{
    struct dosvm *v=arg;
    if (!y) v->vga.display_changes++;
    return capture_row(frame_buffer,y,pixels,bytes);
}
static void vbe_saved_vga_restore(struct dosvm *v,struct dosvm_key key,bool fullscreen)
{
    int10(v,3,0,0,0);
    struct v86_frame f=vf(0x4F03,0,0,0);
    CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F && (uint16_t)f.tf.ebx==3);
    unsigned saved=(uint16_t)f.tf.ebx;
    f=vf(0x4F02,0x4101,0,0);
    CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F && v->vbe_mode==0x101);
    if (fullscreen) CHECK(!dosvm_fullscreen_enter(key));
    f=vf(0x4F02,saved,0,0);
    CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F && !v->vbe_mode);
    if (fullscreen) {
        CHECK(v->fullscreen && !fullscreen_return && !v->fullscreen_hold && fs_display);
        CHECK(!dosvm_fullscreen_leave(key,false));
    }
    CHECK(!v->fullscreen && !v->fullscreen_hold && !fs_display);
    f=vf(0x4F03,0,0,0);
    CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.ebx==saved);
    /* DOS text writes must reach the VGA presenter after the restore. */
    int10(v,0x0E43,7,0,0);int10(v,0x0E3E,7,0,0);
    CHECK(cvga_peek_vram(&v->vga,0xB8000)=='C' && cvga_peek_vram(&v->vga,0xB8002)=='>');
    compare_with_reference(v,g_ticks);
    bool visible=false;
    for (unsigned i=0;i<sizeof(frame_buffer);i++) visible|=frame_buffer[i]!=0;
    CHECK(visible);
}
static void test_fullscreen_vbe(void)
{
    window_fixtures();fs_vbe_available=true;fs_expected_owner=NULL;
    struct ciuki_dosvm_command w;CHECK(!create_window(0,"VBE modes",&w));
    struct dosvm_key key={w.id,w.generation};struct dosvm *v=dosvm_lookup(key);
    CHECK(dosvm_input_focus(key,true));v->fullscreen_parked=true;
    struct v86_frame f=vf(0x4F00,0,0,0);f.es=0x2000;
    CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F);
    uint8_t info[512];CHECK(!dosvm_read(v,0x20000,info,256));
    CHECK(!memcmp(info,"VESA",4) && vm_u16(info+4)==0x300 && vm_u16(info+18)==64);
    const unsigned modes[]={0x101,0x103,0x111,0x114};
    const unsigned vga_modes[]={0,1,2,3,0x0D,0x0E,0x10,0x11,0x12,0x13};
    uint8_t list[70];CHECK(!dosvm_read(v,vm_far(vm_u32(info+14)),list,sizeof(list)));
    for (unsigned i=0;i<4;i++) CHECK(vm_u16(list+2*i)==modes[i]);
    for (unsigned i=0;i<20;i++) CHECK(vm_u16(list+8+2*i)==0x120+i);
    for (unsigned i=0;i<ARRAY_SIZE(vga_modes);i++) CHECK(vm_u16(list+48+2*i)==vga_modes[i]);
    CHECK(vm_u16(list+68)==0xFFFF && !dosvm_range(v,0xF3900,sizeof(list),true));
    for (unsigned i=34;i<256;i++) CHECK(!info[i]);
    CHECK(!dosvm_write(v,0x20000,"VBE2",4));f=vf(0x4F00,0,0,0);f.es=0x2000;
    CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F && !dosvm_read(v,0x20000,info,512));
    CHECK(vm_u16(info+20)==1 && vm_u32(info+22)==0xF0003810);
    /* Complete-buffer rejection, no ROM or wrapping segment output. */
    f=vf(0x4F01,0,0x111,0);f.es=0x2000;f.tf.edi=0xFF80;
    CHECK(dosvm_vga_bios(v,&f)==-EFAULT && !v->vbe_mode);
    f.tf.edi=0;f.es=0xF000;CHECK(dosvm_vga_bios(v,&f)==-EFAULT);
    for (unsigned i=0;i<ARRAY_SIZE(vga_modes);i++) {
        unsigned mode=vga_modes[i];const cvga_mode_params *m=cvga_find_mode(mode);
        f=vf(0x4F01,0,mode,0);f.es=0x2000;
        CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F && !dosvm_read(v,0x20000,info,256));
        CHECK(vm_u16(info)==(m->text ? 0xF : 0x1F) && info[2]==6 && !info[3]);
        CHECK(vm_u16(info+8)==m->segment && !vm_u32(info+40));
        CHECK(vm_u16(info+18)==(m->text ? m->columns : m->width) &&
              vm_u16(info+20)==(m->text ? m->rows : m->height));
        CHECK(info[24]==(m->text || mode==0x13 ? 1 : 4) && info[25]==(mode==0x13 ? 8 : 4));
        f=vf(0x4F02,mode,0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F && !v->vbe_mode);
        f=vf(0x4F03,0,0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.ebx==mode);
        uint8_t ctl;CHECK(!dosvm_read(v,0x487,&ctl,1) && !(ctl&0x80));
        cvga_store_plane(&v->vga,0,0,0x5A);
        f=vf(0x4F02,mode|0x8000,0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F);
        CHECK(v->vga.plane[0][0]==0x5A && !dosvm_read(v,0x487,&ctl,1) && (ctl&0x80));
        f=vf(0x4F03,0,0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.ebx==(mode|0x8000));
    }
    vbe_saved_vga_restore(v,key,false);
    vbe_saved_vga_restore(v,key,true);
    for (unsigned i=0;i<4;i++) {
        const struct dos_video_mode *m=dos_video_mode(modes[i]);
        f=vf(0x4F01,0,m->number,0);f.es=0x2000;
        CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F);
        /* war2vbe: window A (D6 clear, attributes 7) beside the linear buffer (D7). */
        CHECK(!dosvm_read(v,0x20000,info,256) && (vm_u16(info)&0xD1)==0x91);
        CHECK(vm_u16(info+16)==m->pitch && vm_u16(info+18)==m->width && vm_u16(info+20)==m->height);
        CHECK(info[25]==m->bpp && vm_u32(info+40)==DOS_VBE_PHYS && info[2]==7 && !info[3]);
        f=vf(0x4F02,m->number|0x4000,0,0);
        CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F && v->vbe_mode==m->number);
        v->video_vblank_us=1000000;v->video_blank=0;
        for (unsigned k=0;k<37;k++) (void)dosvm_vga_status(v,1000);
        CHECK(v->video_vblank_us==1000000+(m->width==640 ? 16683u : 16579u));
        f=vf(0x4F03,0,0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.ebx==(m->number|0x4000));
        f=vf(0x4F06,0xA501,0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F &&
            (uint16_t)f.tf.ebx==m->pitch && (uint16_t)f.tf.ecx==m->width && (uint16_t)f.tf.edx==v->vbe_bytes/m->pitch);
        /* Bit 15 and the BDA agree; replaying 4F03 must retain RAM. */
        uint8_t ctl=0x65,byte=0x5A;
        CHECK(!dosvm_write(v,0x487,&ctl,1) && !dosvm_write(v,v->vbe_buffer.base,&byte,1));
        f=vf(0x4F02,m->number|0xC000,0,0);
        CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F && !dosvm_read(v,0x487,&ctl,1) && ctl==0xE5);
        f=vf(0x4F03,0,0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.ebx==(m->number|0xC000));
        f.tf.eax=0x4F02;CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F);
        CHECK(!dosvm_read(v,v->vbe_buffer.base,&byte,1) && byte==0x5A);
        f=vf(0x4F02,m->number|0x4000,0,0);
        CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F && !dosvm_read(v,0x487,&ctl,1) && ctl==0x65);
        CHECK(!dosvm_read(v,v->vbe_buffer.base,&byte,1) && !byte);
        f=vf(0x4F03,0,0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.ebx==(m->number|0x4000));
        uint8_t pattern[4]={0x1F,0xF8,0xE0,0x07};CHECK(!dosvm_write(v,v->vbe_buffer.base,pattern,4));
        struct ciuki_rect damage;v->video_presented=false;
        CHECK(dosvm_vga_present(v,capture_row,frame_buffer,g_ticks,&damage)==1);
        CHECK(*(uint32_t *)frame_buffer!=0 && damage.width==640 && damage.height==480);
        unsigned pages=v->vbe_buffer.pages;uint32_t saved[1024];CHECK(pages==1024);
        for (unsigned p=0;p<pages;p++) as_lookup(&v->as,v->vbe_buffer.base+p*PAGE_SIZE,&saved[p]);
        /* Warcraft II's 101h BIOS transport uses the VBE six-bit default;
         * native indexed transport uses its verified eight-bit CLUT.
         * Exercise real guest palette calls, entry and running updates,
         * observing raw DAC writes before the VGA model truncates them. */
        fs_dac_bits=i ? 8 : 6;
        uint8_t palette[4]={16,32,63,0};
        if (m->bpp==8) {
            CHECK(!dosvm_write(v,0x20000,palette,sizeof(palette)));
            f=vf(0x4F09,0,1,0);f.es=0x2000;
            CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F);
        }
        fs_linear_writes=fs_palette_writes=0;
        CHECK(!dosvm_fullscreen_enter(key) && fs_linear_writes && !memcmp(fs_linear,pattern,4));
        if (m->bpp==8) {
            CHECK(fs_palette_writes==sizeof(fs_palette_bytes));
            for (unsigned k=0;k<3;k++) {
                unsigned c=palette[2-k];
                CHECK(fs_palette_bytes[k]==(fs_dac_bits==8 ? (c<<2)|(c>>4) : c));
            }
            CHECK(!linear_palette(v,false) && fs_palette_writes==sizeof(fs_palette_bytes));
            /* fx-gamesquit round 3 (lead decision 3): the screen read-back's
             * table is the colour the DAC shows: entry 0 is R 63, G 32, B 16
             * (six-bit guest values), loaded as six bits (101h BIOS default)
             * or converted to the eight-bit CLUT; both show 255,130,65 (six
             * bits expanded by bit replication). The DAC mask selects the
             * entry; while the owner holds the DAC ports the copy may lag. */
            uint16_t shot_mode=0;uint32_t shot_lut[256];
            CHECK(!dosvm_fullscreen_capture_info(&shot_mode,shot_lut) && shot_mode==m->number && shot_lut[0]==0xff8241u);
            uint8_t shot_mask=fullscreen_mask;fullscreen_mask=0x0F;
            CHECK(!dosvm_fullscreen_capture_info(&shot_mode,shot_lut) && shot_lut[0x10]==0xff8241u && shot_lut[0xF0]==0xff8241u);
            fullscreen_mask=shot_mask;
            /* fx-gamesquit round 4: while the owner holds the DAC ports the
             * copy may lag: capture_info asks for the adapter's table (1),
             * which dac_snapshot reads with the owner parked, leaving the
             * model, the copy, the grant and the guest's write index alone. */
            linear_stale=true;
            CHECK(dosvm_fullscreen_capture_info(&shot_mode,shot_lut)==1 && shot_mode==m->number);
            CHECK(!dosvm_fullscreen_capture_info(&shot_mode,NULL));
            {
                bool was_parked=v->fullscreen_parked;v->fullscreen_parked=true;
                uint8_t copy[256][3];memcpy(copy,fullscreen_dac,sizeof(copy));
                uint8_t vga_dac[256][3];memcpy(vga_dac,v->vga.dac,sizeof(vga_dac));
                unsigned reclaims=linear_reclaims,top=fs_dac_bits==8 ? 255 : 63;
                fs_card.dac[0][0]=(uint8_t)top;fs_card.dac[0][1]=0;fs_card.dac[0][2]=(uint8_t)(top/2);
                fs_card.dac[0x10][0]=1;fs_card.dac[0x10][1]=2;fs_card.dac[0x10][2]=3;
                outb(0x3C8,0x33);
                uint32_t want=snap_colour(top,fullscreen_dac_bits)<<16|snap_colour(top/2,fullscreen_dac_bits);
                CHECK(!dosvm_fullscreen_dac_snapshot(shot_lut) && shot_lut[0]==want);
                CHECK(shot_lut[0x10]==(snap_colour(1,fullscreen_dac_bits)<<16|snap_colour(2,fullscreen_dac_bits)<<8|snap_colour(3,fullscreen_dac_bits)));
                CHECK(cvga_read_port(&fs_card,0x3C8,0)==0x33);
                CHECK(!memcmp(copy,fullscreen_dac,sizeof(copy)) && !memcmp(vga_dac,v->vga.dac,sizeof(vga_dac)));
                CHECK(linear_stale && linear_reclaims==reclaims && !v->fullscreen_hold && !fullscreen_busy);
                CHECK(strstr(last_dosvm_log,"fullscreen_snapshot") && strstr(last_dosvm_log,"kind=dac"));
                fs_card.dac_mask=0x0F;   /* the adapter's mask selects the entry */
                CHECK(!dosvm_fullscreen_dac_snapshot(shot_lut) && shot_lut[0x10]==want && shot_lut[0xF0]==want);
                fs_card.dac_mask=0xFF;
                v->fullscreen_parked=false;   /* no checkpoint in time: refused, released */
                CHECK(dosvm_fullscreen_dac_snapshot(shot_lut)==-EBUSY && !v->fullscreen_hold && !fullscreen_busy);
                v->fullscreen_parked=was_parked;
                CHECK(dosvm_fullscreen_vga_snapshot(NULL,NULL,NULL)==-EOPNOTSUPP);   /* a linear full screen */
            }
            linear_stale=false;
            palette[0]=63;palette[1]=1;palette[2]=32;
            CHECK(!dosvm_write(v,0x20000,palette,sizeof(palette)));
            f=vf(0x4F09,0,1,0);f.es=0x2000;
            CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F);
            dosvm_fullscreen_poll();
            CHECK(fs_palette_writes==2*sizeof(fs_palette_bytes));
            for (unsigned k=0;k<3;k++) {
                unsigned c=palette[2-k];
                CHECK(fs_palette_bytes[k]==(fs_dac_bits==8 ? (c<<2)|(c>>4) : c));
            }
            /* fx-gamesquit round 3: the running update is what the shot shows (R 32, G 1, B 63). */
            CHECK(!dosvm_fullscreen_capture_info(&shot_mode,shot_lut) && shot_lut[0]==0x8204ffu);
        } else {
            CHECK(!fs_palette_writes);
            uint16_t shot_mode=0;CHECK(!dosvm_fullscreen_capture_info(&shot_mode,NULL) && shot_mode==m->number);
        }
        dosvm_fullscreen_switch(v->task);CHECK(!fs_ports); /* VBE is always trapped */
        uint8_t physical=*(uint8_t *)P2V(0xB8000),virtual_byte=physical^0x80;
        CHECK(!dosvm_write(v,0xB8000,&virtual_byte,1) && *(uint8_t *)P2V(0xB8000)==physical);
        uint8_t pixel=0x42;CHECK(!dosvm_write(v,v->vbe_buffer.base,&pixel,1));
        *vbe_pte(v,0)|=0x40;dosvm_fullscreen_poll();CHECK(fullscreen_frame_seen && fs_linear[0]==pixel);
        CHECK(!dosvm_fullscreen_leave(key,false) && !fs_display && !v->fullscreen_hold);
        {uint16_t shot_mode=0;CHECK(dosvm_fullscreen_capture_info(&shot_mode,NULL)==-EOPNOTSUPP);}
        for (unsigned p=0;p<pages;p++) {
            uint32_t pte;as_lookup(&v->as,v->vbe_buffer.base+p*PAGE_SIZE,&pte);CHECK((pte&~0x60u)==(saved[p]&~0x60u));
        }
        CHECK(!dosvm_read(v,v->vbe_buffer.base,&pixel,1) && pixel==0x42);
        v->video_presented=false;CHECK(dosvm_vga_present(v,capture_row,frame_buffer,g_ticks,&damage)==1);
        /* Failed restore is surfaced for each mode; framebuffer RAM survives. */
        CHECK(!dosvm_fullscreen_enter(key));fs_end_result=-EIO;
        CHECK(dosvm_fullscreen_leave(key,false)==-EIO && !fullscreen_owner && !v->fullscreen_hold);
        fs_end_result=0;
    }
    struct ciuki_rect race_damage;v->video_presented=false;
    CHECK(dosvm_vga_present(v,vbe_changing_row,v,g_ticks,&race_damage)==1 && !v->video_presented);
    CHECK(dosvm_vga_present(v,capture_row,frame_buffer,g_ticks,&race_damage)==1 && v->video_presented);
    /* A whole failed palette buffer cannot partially alter guest colours. */
    uint8_t saved_dac[3];memcpy(saved_dac,v->vga.dac[255],3);
    f=vf(0x4F09,0,2,255);f.es=0x2000;
    CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x014F && !memcmp(saved_dac,v->vga.dac[255],3));
    f=vf(0x4F08,0x0800,0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x034F);
    f=vf(0x4F02,0x4101,0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F);
    f=vf(0x4F09,0,2,0);f.es=0x2000;f.tf.edi=0xFFFC;
    CHECK(dosvm_vga_bios(v,&f)==-EFAULT);
    uint8_t palette[8]={1,2,3,0,4,5,6,0};CHECK(!dosvm_write(v,0x20000,palette,8));
    f=vf(0x4F08,0xA501,0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F && (uint16_t)f.tf.ebx==0x0601);
    /* Keep the queried width in BH and select palette write in BL. */
    f.tf.ebx&=0xFF00;
    f.tf.eax=0x4F09;f.tf.ecx=2;f.es=0x2000;
    CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F);
    CHECK(v->vga.dac[0][0]==3 && v->vga.dac[1][2]==4);
    CHECK(!dosvm_write(v,0x20000,info,8));
    f=vf(0x4F09,0xA501,2,0);f.es=0x2000;CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F && !dosvm_read(v,0x20000,info,8) && !memcmp(info,palette,8));
    f=vf(0x4F08,0x0600,0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F);
    f=vf(0x4F08,0x0800,0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F && v->vga.dac_bits==8);
    f=vf(0x4F02,0x4114,0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F && v->vga.dac_bits==6);
    f=vf(0x4F07,0x0601,0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x014F);
    f=vf(0x4F07,0x0600,0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x014F);
    /* Unsupported/custom-refresh modes leave the current state intact (the
     * windowed model of a listed mode, e.g. 101h, is valid since war2vbe). */
    const unsigned bad[]={0x110|0x4000,0x113|0x4000,0x105,0x114|0x4800,0x118|0x4000,0x83,0x4003,4};
    for (unsigned i=0;i<ARRAY_SIZE(bad);i++) {
        uint8_t ctl=0xE5;CHECK(!dosvm_write(v,0x487,&ctl,1));
        f=vf(0x4F02,bad[i],0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x014F && v->vbe_mode==0x114);
        CHECK(!dosvm_read(v,0x487,&ctl,1) && ctl==0xE5);
        f=vf(0x4F03,0,0,0);CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.ebx==0xC114);
    }
    CHECK(!dosvm_fullscreen_enter(key));fs_linear_error=-EIO;
    *vbe_pte(v,0)|=0x40;dosvm_fullscreen_poll();
    CHECK(!v->fullscreen && !v->fullscreen_hold && v->fullscreen_error==-EIO);fs_linear_error=0;
    /* DPMI maps only the private token, never arbitrary physical memory. */
    v->dpmi.clients=1;
    f=vf(0x0800,DOS_VBE_PHYS>>16,0,0);CHECK(dosvm_vbe_map(v,&f,0x0800)==1);
    f.tf.esi=65;CHECK(dosvm_vbe_map(v,&f,0x0800)==1);
    f=vf(0x0800,DOS_VBE_PHYS>>16,0,0);f.tf.esi=64;f.tf.edi=0;
    CHECK(!dosvm_vbe_map(v,&f,0x0800) && (((f.tf.ebx&65535)<<16)|(f.tf.ecx&65535))==v->vbe_buffer.base);
    CHECK(dpmi_linear_owned(v,v->vbe_buffer.base,v->vbe_buffer.bytes));
    f=vf(0x0800,0xFEC0,0,0);f.tf.edi=4096;CHECK(dosvm_vbe_map(v,&f,0x0800)==1);
    f=vf(0x0801,v->vbe_buffer.base>>16,v->vbe_buffer.base&65535,0);
    CHECK(!dosvm_vbe_map(v,&f,0x0801) && dosvm_vbe_map(v,&f,0x0801)==1);v->dpmi.clients=0;
    /* The same lease spans 13h -> 101h -> 13h, in each provider profile.
     * Neither a transient busy response nor a text screen restores desktop. */
    for (unsigned native=0;native<2;native++) {
        fs_native=native;
        int10(v,0x13,0,0,0);
        fs_begin_busy=10000;
        unsigned refused=v->fullscreen_refusals;
        uint64_t requested=g_ticks;
        CHECK(dosvm_fullscreen_enter(key)==-EBUSY && !v->fullscreen && !v->fullscreen_hold);
        CHECK(g_ticks-requested==FS_MODE_RETRY_MS && !v->fullscreen_error && v->fullscreen_refusals==refused);
        fs_begin_busy=3;
        unsigned refusals=v->fullscreen_refusals;
        CHECK(!dosvm_fullscreen_enter(key) && !fs_begin_busy);
        CHECK(v->fullscreen_refusals==refusals);
        unsigned begins=fs_begins,ends=fs_ends,sets=fs_mode_sets;
        const unsigned chain[]={0x4101,0x13,0x101,0x13,3,0x13};
        for (unsigned i=0;i<ARRAY_SIZE(chain);i++) {
            fs_mode_busy=i==0 ? 3 : 0;
            uint64_t switched=g_ticks;
            v->irq.rm[3].active=true; v->irq.rm[3].tick=switched-10;
            v->dpmi.depth=1; v->dpmi.rec[0]=(struct dpmi_record){.flags=DPMI_RF_HWINT,
                .isr_measured=true,.isr_tick=switched-20};
            f=vf(0x4F02,chain[i],0,0);
            CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x004F);
            CHECK(v->irq.rm[3].tick==g_ticks-10 && v->dpmi.rec[0].isr_tick==g_ticks-20);
            v->irq.rm[3].active=false; v->dpmi.depth=0;
            CHECK(v->fullscreen && fs_display && !v->fullscreen_hold && !fullscreen_return);
            CHECK(!fullscreen_busy && !fullscreen_mode_vm && !fullscreen_revoked);
            CHECK(fs_begins==begins && fs_ends==ends && !v->fullscreen_refusals);
            CHECK(fs_mode_sets==sets+i+1+3 && !fs_mode_busy);
            dosvm_fullscreen_poll(); CHECK(v->fullscreen && fs_ends==ends);
            if (!v->vbe_mode) { hardware=card_bus; vga_hardware_load(&v->vga,&hardware); }
        }
        dosfull_hotkey(v); CHECK(!v->fullscreen && fs_ends==ends+1);
        dosfull_hotkey(v); CHECK(v->fullscreen && fs_begins==begins+1);
        CHECK(!dosvm_fullscreen_leave(key,false));
    }
    fs_native=false;
    int10(v,0x13,0,0,0); CHECK(!dosvm_fullscreen_enter(key));
    unsigned ends=fs_ends;
    fs_mode_busy=10000;
    uint64_t began=g_ticks;
    f=vf(0x4F02,0x4101,0,0);
    CHECK(!dosvm_vga_bios(v,&f) && v->fullscreen && fullscreen_return);
    CHECK(g_ticks-began==2*FS_MODE_RETRY_MS && fs_ends==ends && v->fullscreen_error==-EBUSY);
    fs_mode_busy=0; dosvm_fullscreen_poll(); CHECK(!v->fullscreen && fs_ends==ends+1);
    CHECK(!dosvm_fullscreen_enter(key));
    fs_linear_error=-EIO; f=vf(0x4F02,0x4114,0,0);
    CHECK(!dosvm_vga_bios(v,&f) && fullscreen_return && v->fullscreen_error==-EIO);
    fs_linear_error=0; dosvm_fullscreen_poll(); CHECK(!v->fullscreen && !fs_display);
    puts("PASS fx-dosfsmode: retained 13h/101h/13h and text mode chains, both providers, bounded EBUSY retries, paused IRQ guards, Alt+Enter both ways, contained failure");
    struct ciuki_dosvm_command close=command_for(key.id,key.generation);
    CHECK(!finish_test_vm(&close,sizeof(close)));empty();
    v=create();f=vf(0x4F02,0x4101,0,0);
    CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x014F && !v->vbe_buffer.used && !v->vbe_mode);
    destroy(v,true);empty();fs_vbe_available=false;fs_expected_owner=NULL;
    puts("PASS f3-37 review fixes: saved VGA restore windowed/fullscreen with visible text, modeled VGA enumeration/info, nonzero-BH palette/scanline calls, preserve-memory/BDA round trips and refused-set retention");
    puts("PASS f3-37 guest VBE: four modes query/set/get, bounded buffers and refusals, private DPMI mapping, window frames, enter/first linear write/exact RAM PTEs/restore failure, ordered VGA return and cleanup");
}
