/* fx-dosvga: production ownership hooks, with the real IOPB bit policy.
 * No guest image or adapter firmware is needed. */
static void dosvga_denied(void)
{
    for (unsigned i=0;i<sizeof(fs_bitmap);i++) CHECK(fs_bitmap[i]==0xFF);
}
static void dosvga_checkpoint(const char *step)
{
    if (strcmp(step,"guest-revoke")) return;
    dosvga_denied();
    dosvm_fullscreen_switch(fullscreen_owner->task); dosvga_denied();
}
static void test_dosvga(void)
{
    window_fixtures();
    memset(fs_bitmap,0xFF,sizeof(fs_bitmap));
    struct ciuki_dosvm_command w;
    CHECK(!create_window(0,"VGA ownership",&w));
    struct dosvm_key key={w.id,w.generation};
    struct dosvm *v=dosvm_lookup(key);
    CHECK(dosvm_input_focus(key,true));
    v->fullscreen_parked=true;
    int10(v,0x13,0,0,0);
    CHECK(!dosvm_fullscreen_enter(key)); hardware=card_bus;
    dosvm_fullscreen_switch(v->task); CHECK(fs_ports);
    /* fx-t30-dosvga: behind the firmware provider the owner holds every
     * decoded VGA register (the Windows 98 VDD ownership); the parallel
     * port, the undecoded addresses, 3C3h and the sentinel stay denied. */
    CHECK(fs_grant.direct && !fs_grant.status_virtual);
    for (unsigned p=0;p<65536;p++) CHECK(!!(fs_bitmap[p/8]&(1u<<(p%8)))==t30_direct_denied(p));
    dosvm_fullscreen_switch(&caller); dosvga_denied();
    /* A stop/mode transaction can revoke the lease before the worker has
     * cleared fullscreen or set hold. A scheduler hook must not reopen it. */
    fullscreen_revoked=true;
    dosvm_fullscreen_switch(v->task); dosvga_denied();
    fullscreen_revoked=false; fullscreen_return=true;
    dosvm_fullscreen_switch(v->task); dosvga_denied();
    fullscreen_return=false;
    dosvm_fullscreen_switch(v->task); CHECK(fs_ports);
    /* Return during an indexed transaction: no untrapped OUT can run between
     * the IRQ's request and the display worker's capture. */
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x38,1));
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x1C,1));
    dosvga_denied();
    dosvm_fullscreen_switch(v->task); dosvga_denied();
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x1C,0));
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x38,0));
    CHECK(!dosvm_fullscreen_leave(key,false)); dosvga_denied();
    /* A direct API return can yield in its first persistent checkpoint. */
    v->fullscreen_parked=true;
    CHECK(!dosvm_fullscreen_enter(key)); hardware=card_bus;
    dosvm_fullscreen_switch(v->task); CHECK(fs_ports);
    fs_checkpoint_hook=dosvga_checkpoint;
    CHECK(!dosvm_fullscreen_leave(key,false)); dosvga_denied();
    fs_checkpoint_hook=0;
    /* Secure attention revokes in the input path, before supervisor work. */
    v->fullscreen_parked=true;
    CHECK(!dosvm_fullscreen_enter(key)); hardware=card_bus;
    dosvm_fullscreen_switch(v->task); CHECK(fs_ports);
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x1D,1));
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x38,1));
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x153,1)); dosvga_denied();
    dosvm_fullscreen_switch(v->task); dosvga_denied();
    (void)dosvm_fullscreen_input(INPUT_RESYNC,0,0);
    CHECK(!dosvm_fullscreen_leave(key,false));
    /* Termination and the paired mode transaction must not reacquire
     * through a switch before completion. A bare completion is a no-op. */
    for (unsigned stop=0;stop<2;stop++) {
        v->fullscreen_parked=true;
        CHECK(!dosvm_fullscreen_enter(key)); hardware=card_bus;
        dosvm_fullscreen_switch(v->task); CHECK(fs_ports);
        if (stop) dosvm_fullscreen_stopping(v);
        else {
            dosvm_fullscreen_mode_changed(v);
            CHECK(fs_ports && !fullscreen_mode_vm && !fullscreen_return);
            CHECK(!dosvm_fullscreen_mode_begin(v));
            CHECK(fullscreen_mode_vm==v && fullscreen_busy && v->fullscreen_hold);
            /* A PIF shortcut assigned to the guest still reaches its
             * keyboard during a mode transaction, without queuing return. */
            v->guest_keys=CIUKI_DOSVM_KEY_ALT_ENTER|CIUKI_DOSVM_KEY_ALT_TAB;
            CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x38,1));
            static const uint16_t codes[]={0x1C,0x0F};
            for (unsigned k=0;k<ARRAY_SIZE(codes);k++) {
                unsigned keys=v->kbd.count;
                CHECK(dosvm_fullscreen_input(INPUT_KEY,codes[k],1));
                CHECK(!fullscreen_return && v->kbd.count>keys);
                CHECK(dosvm_fullscreen_input(INPUT_KEY,codes[k],0));
            }
            CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x38,0));
            v->guest_keys=0;
        }
        dosvga_denied();
        dosvm_fullscreen_switch(v->task); dosvga_denied();
        if (!stop) {
            unsigned ends=fs_ends;
            dosvm_fullscreen_mode_changed(v);
            CHECK(v->fullscreen && fs_display && fs_ends==ends && !fullscreen_return);
            CHECK(!fullscreen_busy && !fullscreen_mode_vm && !v->fullscreen_hold);
            dosvm_fullscreen_switch(v->task); CHECK(fs_ports);
        }
        CHECK(!dosvm_fullscreen_leave(key,false)); dosvga_denied();
    }
    w=command_for(key.id,key.generation); CHECK(!finish_test_vm(&w,sizeof(w))); empty();
    puts("PASS fx-dosvga: task ownership, revoked/returning owner, hotkey/CAD/API/checkpoint/stop/mode retrap, sentinel and unrelated ports");
}
static void dosvga_cursor_equal(const cvga_state *a,const cvga_state *b)
{
    CHECK(a->attr_index==b->attr_index && a->attr_data_phase==b->attr_data_phase);
    CHECK(a->seq_index==b->seq_index && a->gc_index==b->gc_index && a->crtc_index==b->crtc_index);
    CHECK(a->dac_index==b->dac_index && a->dac_component==b->dac_component && a->dac_read_mode==b->dac_read_mode);
    CHECK(a->dac_write_index==b->dac_write_index);
    if (!a->dac_read_mode) for (unsigned k=0;k<a->dac_component;k++) CHECK(a->dac_pending[k]==b->dac_pending[k]);
}
static void test_dosvga_cursors(void)
{
    /* Standard-readable IBM bus and QEMU's phase-dependent AC readback.
     * Every component boundary, both DAC directions and wrap at FFh. */
    for (unsigned bus=0;bus<2;bus++) for (unsigned phase=0;phase<2;phase++)
    for (unsigned read=0;read<2;read++) for (unsigned component=0;component<3;component++)
    for (unsigned wrap=0;wrap<2;wrap++) {
        cvga_init(&fs_saved); CHECK(cvga_set_bios_mode(&fs_saved,0x13,0));
        fs_saved.attr_index=0x32; fs_saved.attr_data_phase=phase;
        fs_saved.seq_index=2; fs_saved.gc_index=4; fs_saved.crtc_index=0x0D;
        fs_saved.dac_index=wrap ? 255 : 37; fs_saved.dac_component=component; fs_saved.dac_read_mode=read;
        fs_saved.dac_write_index=read ? 73 : fs_saved.dac_index;
        fs_saved.dac_pending[0]=0x2A; fs_saved.dac_pending[1]=0x35;
        for (unsigned i=0;i<256;i++) for (unsigned k=0;k<3;k++) fs_saved.dac[i][k]=(i*17+k*11)&63;
        const struct vga_hardware_bus *b=bus ? &qemu_bus : &card_bus;
        vga_hardware_load(&fs_saved,b); fs_captured=fs_saved;
        CHECK(!vga_hardware_capture_shadow(&fs_captured,b,0,0,0,true));
        dosvga_cursor_equal(&fs_captured,&fs_saved); dosvga_cursor_equal(&fs_card,&fs_saved);
        CHECK(!memcmp(fs_captured.dac,fs_saved.dac,sizeof(fs_saved.dac)));
        CHECK(!memcmp(fs_captured.attr,fs_saved.attr,sizeof(fs_saved.attr)));
        /* A restore onto a changed adapter, followed by the interrupted
         * AC byte, DAC component and indexed data write, matches the oracle. */
        memset(&fs_card,0,sizeof(fs_card)); vga_hardware_load(&fs_captured,b);
        dosvga_cursor_equal(&fs_card,&fs_saved);
        cvga_write_port(&fs_saved,0x3C0,0x12); b->out(b->arg,0x3C0,0x12);
        if (read) CHECK(cvga_read_port(&fs_saved,0x3C9,0)==b->in(b->arg,0x3C9));
        else { cvga_write_port(&fs_saved,0x3C9,0x2B); b->out(b->arg,0x3C9,0x2B); }
        cvga_write_port(&fs_saved,0x3D5,0x39); b->out(b->arg,0x3D5,0x39);
        dosvga_cursor_equal(&fs_card,&fs_saved);
        CHECK(!memcmp(fs_card.dac,fs_saved.dac,sizeof(fs_saved.dac)));
        CHECK(!memcmp(fs_card.attr,fs_saved.attr,sizeof(fs_saved.attr)));
        CHECK(!memcmp(fs_card.crtc,fs_saved.crtc,sizeof(fs_saved.crtc)));
    }
    puts("PASS fx-dosvga: 48 AC/DAC boundary captures/restores, both readback buses, read/write cursor, FFh wrap, interrupted indexed data");
}
static unsigned dosvga_pair_bytes;
static void dosvga_pair_out(void *arg,uint16_t port,uint8_t byte)
{
    CHECK(!(cpu_flags&V86_IF)); dosvga_pair_bytes++;
    card_out(arg,port,byte);
}
static void test_dosvga_indexed(void)
{
    /* fx-t30-dosvga: the filtered profile of a native provider's lease. */
    window_fixtures(); fs_native=true;
    struct ciuki_dosvm_command w; CHECK(!create_window(0,"VGA cursor",&w));
    struct dosvm *v=dosvm_lookup((struct dosvm_key){w.id,w.generation});
    struct dosvm_key key=dosvm_key(v); CHECK(dosvm_input_focus(key,true));
    int10(v,0x13,0,0,0); v->fullscreen_parked=true;
    CHECK(!dosvm_fullscreen_enter(key)); hardware=card_bus;
    vga_hardware_load(&v->vga,&hardware);
    hardware.out=dosvga_pair_out; dosvga_pair_bytes=0;
    port_out(v,0x3C4,2,0x0F02);
    CHECK(dosvga_pair_bytes==2 && fs_card.seq_index==2 && fs_card.seq[2]==15 && (cpu_flags&V86_IF));
    hardware=card_bus;
    uint8_t seq=v->vga.seq[0],gc=v->vga.gc[0],cr=v->vga.crtc[0];
    port_out(v,0x3C4,2,0x1210); /* extension 10h must not alias SR00 */
    port_out(v,0x3CE,2,0x1220); /* extension 20h must not alias GR00 */
    port_out(v,0x3D4,2,0x4838); port_out(v,0x3D4,2,0xA539);
    CHECK(fs_card.seq[0]==seq && fs_card.gc[0]==gc && fs_card.crtc[0]==cr);
    CHECK(v->vga.seq_index==0x10 && v->vga.gc_index==0x20 && v->vga.crtc_index==0x39);
    /* fx-claude-dosperf: with an extension index selected the data ports
     * exit again (Codex review P1); a standard index reopens them. */
    dosvm_fullscreen_switch(v->task);
    CHECK((fs_bitmap[0x3C5/8]&(1u<<(0x3C5%8))) && (fs_bitmap[0x3CF/8]&(1u<<(0x3CF%8))));
    CHECK(!(fs_bitmap[0x3CA/8]&(1u<<(0x3CA%8))));
    port_out(v,0x3C4,1,2); port_out(v,0x3CE,1,4); port_out(v,0x3D4,1,0x0D);
    dosvm_fullscreen_switch(v->task);
    CHECK(!(fs_bitmap[0x3C5/8]&(1u<<(0x3C5%8))) && !(fs_bitmap[0x3CF/8]&(1u<<(0x3CF%8))));
    (void)port_in(v,0x3DA,1); port_out(v,0x3C0,1,0x32);
    port_out(v,0x3C8,1,37); port_out(v,0x3C9,1,0x11); port_out(v,0x3C9,1,0x22);
    CHECK(v->vga.attr_data_phase && v->vga.dac_component==2);
    vga_sentry_begin(&sentry,&hardware,2,false,g_ticks);
    sentry_clear(); CHECK(fs_card.attr_data_phase==v->vga.attr_data_phase && fs_card.attr_index==v->vga.attr_index);
    war2_alt_enter(); CHECK(!dosvm_fullscreen_leave(key,false));
    CHECK(v->vga.attr_data_phase && v->vga.dac_index==37 && v->vga.dac_component==2);
    port_out(v,0x3C0,1,0x13); port_out(v,0x3C9,1,0x33); port_out(v,0x3D5,1,0x59);
    CHECK(v->vga.attr[18]==0x13 && v->vga.dac[37][2]==0x33 && v->vga.crtc[13]==0x59);
    CHECK(!v->vga.dac_component && v->vga.dac_index==38);
    /* Power must reject an in-flight transfer and leave the request for
     * the worker, then complete capture before a provider can suspend. */
    v->fullscreen_parked=true; CHECK(!dosvm_fullscreen_enter(key)); hardware=card_bus;
    fullscreen_busy=true;
    CHECK(dosvm_fullscreen_prepare_power()==-EBUSY); dosvga_denied();
    fullscreen_busy=false;
    CHECK(!dosvm_fullscreen_prepare_power() && !fullscreen_owner && !v->fullscreen);
    CHECK(!dosvm_fullscreen_prepare_power());
    dosvm_fullscreen_finish_power();
    w=command_for(key.id,key.generation); CHECK(!finish_test_vm(&w,sizeof(w))); empty();
    fs_native=false;
    puts("PASS fx-dosvga: extension/unlock filtering, shadowed trapped writes and hotkey return between index and data/components");
}
static struct dosvm *dosvga_native_vm(bool pm)
{
    struct dosvm *v=fx27_vm(pm);
    struct dosvm_key key=dosvm_key(v); v->owner_pid=10; fs_expected_owner=v;
    CHECK(dosvm_input_focus(key,true));
    struct v86_frame f=vf(0x4F02,0x101,0,0);
    CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x4F);
    v->fullscreen_parked=true; CHECK(!dosvm_fullscreen_enter(key));
    CHECK(v->fullscreen && fullscreen_linear); return v;
}
static void test_dosvga_palette(void)
{
    window_fixtures(); bool available=fs_vbe_available; fs_vbe_available=true;
    for (unsigned bits=6;bits<=8;bits+=2) {
        fs_dac_bits=bits;
        struct dosvm *v=dosvga_native_vm(true);
        unsigned writes=fs_palette_writes;
        uint64_t tsc_rate=g_tsc_per_ms; g_tsc_per_ms=1000000;
        unsigned long long clocks=fake_tsc_reads[1];
        port_out(v,0x3C8,1,255);
        for (unsigned i=0;i<7;i++) {
            unsigned c=(i*13+7)&63; port_out(v,0x3C9,1,c);
            CHECK(fs_palette_bytes[(writes+i)%768]==(bits==8 ? (uint8_t)((c<<2)|(c>>4)) : c));
        }
        CHECK(fs_palette_writes==writes+7 && fake_tsc_reads[1]==clocks);
        g_tsc_per_ms=tsc_rate;
        CHECK(v->vga.dac_index==1 && v->vga.dac_component==1);
        dosvm_fullscreen_poll(); CHECK(fs_palette_writes==writes+7 && fullscreen_frame_seen);
        /* The worker disturbs its physical cursor for a BIOS palette
         * change; the next guest component must still land at 1/green. */
        cvga_write_port(&v->vga,0x3C8,88); cvga_write_port(&v->vga,0x3C9,17);
        cvga_write_port(&v->vga,0x3C9,18); cvga_write_port(&v->vga,0x3C9,19);
        cvga_write_port(&v->vga,0x3C8,1); cvga_write_port(&v->vga,0x3C9,v->vga.dac[1][0]);
        dosvm_fullscreen_poll(); CHECK(!fullscreen_dac_cursor);
        port_out(v,0x3C9,1,63); CHECK(v->vga.dac_pending[1]==63 && fs_card.dac_index==1 && fs_card.dac_component==2);
        /* The VBE return skips physical VGA readback altogether. Prove
         * that every cursor boundary survives the real native -> window
         * -> native lifecycle, for both qualified DAC widths too. */
        for (unsigned phase=0;phase<2;phase++) for (unsigned read=0;read<2;read++)
        for (unsigned component=0;component<3;component++) {
            port_out(v,0x3C4,1,2); port_out(v,0x3CE,1,4); port_out(v,0x3D4,1,13);
            (void)port_in(v,0x3DA,1); port_out(v,0x3C0,1,0x32);
            if (!phase) (void)port_in(v,0x3DA,1);
            port_out(v,read ? 0x3C7 : 0x3C8,1,37);
            for (unsigned k=0;k<component;k++) {
                if (read) (void)port_in(v,0x3C9,1);
                else port_out(v,0x3C9,1,18+k*9);
            }
            fs_saved=v->vga;
            CHECK(!dosvm_fullscreen_leave(dosvm_key(v),false));
            dosvga_cursor_equal(&v->vga,&fs_saved);
            cvga_write_port(&fs_saved,0x3C0,0x13); port_out(v,0x3C0,1,0x13);
            if (read) CHECK(port_in(v,0x3C9,1)==cvga_read_port(&fs_saved,0x3C9,0));
            else { port_out(v,0x3C9,1,53); cvga_write_port(&fs_saved,0x3C9,53); }
            CHECK(!memcmp(v->vga.dac,fs_saved.dac,sizeof(fs_saved.dac)) &&
                !memcmp(v->vga.attr,fs_saved.attr,sizeof(fs_saved.attr)));
            dosvga_cursor_equal(&v->vga,&fs_saved);
            v->fullscreen_parked=true; CHECK(!dosvm_fullscreen_enter(dosvm_key(v)));
            dosvga_cursor_equal(&v->vga,&fs_saved);
        }
        CHECK(!dosvm_fullscreen_leave(dosvm_key(v),false)); destroy(v,true); empty();
    }
    fs_dac_bits=8; fs_vbe_available=available; fs_expected_owner=0;
    puts("PASS fx-dosvga: immediate six/eight-bit DAC conversion, cursor resync after worker, no per-component clock pairs or redundant palette reload");
    puts("PASS fx-dosvga: 24 native VBE returns/reentries at every AC/DAC boundary, committed CLUT and pending prefix preserved");
}
static void test_dosvga_strings(void)
{
    window_fixtures(); bool available=fs_vbe_available; fs_vbe_available=true;
    for (unsigned pm=0;pm<2;pm++) for (unsigned word=0;word<2;word++) for (unsigned df=0;df<2;df++) {
        struct dosvm *v=dosvga_native_vm(pm);
        uint8_t code[]={0xF3,0x6E,0x90}; code[1]+=word;
        /* 66h selects OUTSW in a 32-bit code segment. */
        uint8_t pmword[]={0x66,0xF3,0x6F,0x90};
        const uint8_t setup[]={0xEE,0x42,0xF3,0x6E,0x90};
        bool index_setup=!word && !df;
        const uint8_t *program=index_setup ? setup : pm && word ? pmword : code;
        unsigned size=index_setup ? sizeof(setup) : pm && word ? sizeof(pmword) : sizeof(code);
        uint32_t ip=fx27_code(pm),linear=fx27_linear(pm);
        CHECK(!dosvm_write(v,linear,program,size));
        uint8_t data[1536]; for (unsigned i=0;i<sizeof(data);i++) data[i]=(i*11+7)&63;
        CHECK(!dosvm_write(v,0x40000,data,sizeof(data)));
        if (!pm) { cur.ds=0x4000; cur.tf.esi=0xCAFE0000; } else cur.tf.esi=0x40000;
        if (df) cur.tf.esi+=sizeof(data)-(word ? 2 : 1);
        cur.tf.eip=ip; cur.tf.edx=index_setup ? 0x3C8 : 0x3C9; cur.tf.eax=0;
        cur.tf.ecx=pm ? 768 : 0xBEEF0300;
        cur.tf.eflags=(cur.tf.eflags&~0x400u)|(df ? 0x400u : 0);
        port_out(v,0x3C8,1,0);
        unsigned before=fs_palette_writes;
        /* Call the real trap once. No decoder-native REP support is used. */
        step(v,13,0);
        CHECK(!left && cur.tf.eip==ip+size-1 && !(uint16_t)cur.tf.ecx);
        CHECK(fs_palette_writes-before==768);
        for (unsigned i=0;i<768;i++) {
            unsigned at=df ? sizeof(data)-(word ? 2 : 1)-i*(word ? 2 : 1) : i*(word ? 2 : 1);
            /* OUTSW writes consecutive ports 3C9h,3CAh: only the low
             * byte is a DAC component, never two writes to 3C9h. */
            CHECK(v->vga.dac[i/3][i%3]==data[at]);
        }
        CHECK(v->vga.dac_index==0 && !v->vga.dac_component);
        CHECK(!dosvm_fullscreen_leave(dosvm_key(v),false)); destroy(v,true); empty();
    }
    fs_vbe_available=available; fs_expected_owner=0;
    puts("PASS fx-dosvga: REP OUTSB/OUTSW 768 elements in one exit, PM/V86 and DF both ways, consecutive-port word semantics");
}
static unsigned dosvga_hook_bytes,dosvga_hook_kind;
static void dosvga_interrupt(void)
{
    if (++dosvga_hook_bytes!=7) return;
    if (dosvga_hook_kind==0) g_need_resched=true;
    if (dosvga_hook_kind==1) g_ticks++;
    if (dosvga_hook_kind==2) { slots[0].monitor.pic[0].imr&=(uint8_t)~2u; CHECK(dosvm_irq_raise(dosvm_key(&slots[0]),1)); }
}
static void test_dosvga_string_limits(void)
{
    window_fixtures(); bool available=fs_vbe_available; fs_vbe_available=true;
    for (unsigned kind=0;kind<3;kind++) {
        struct dosvm *v=dosvga_native_vm(true);
        CHECK(v==&slots[0]);
        const uint8_t code[]={0xF3,0x6E,0x90}; uint8_t data[768]; memset(data,0x2A,sizeof(data));
        CHECK(!dosvm_write(v,0x30000,code,sizeof(code)) && !dosvm_write(v,0x40000,data,sizeof(data)));
        cur.tf.eip=0x30000; cur.tf.edx=0x3C9; cur.tf.esi=0x40000; cur.tf.ecx=768;
        port_out(v,0x3C8,1,0); CHECK(!dpmi_io_repeat(v,&cur)); /* first trapped element */
        dosvga_hook_bytes=0; dosvga_hook_kind=kind; fs_dac_hook=dosvga_interrupt;
        CHECK(!dosvm_io_burst(v,&cur)); fs_dac_hook=0;
        CHECK(dosvga_hook_bytes==7 && cur.tf.ecx==760 && cur.tf.esi==0x40008 && cur.tf.eip==0x30000);
        g_need_resched=false; v->monitor.pic[0].imr=255; v->monitor.pic[0].irr=0;
        CHECK(!dosvm_fullscreen_leave(dosvm_key(v),false)); destroy(v,true); empty();
    }
    struct dosvm *v=dosvga_native_vm(true);
    const uint8_t code[]={0xF3,0x6E,0x90}; uint8_t data[2048]; memset(data,0x31,sizeof(data));
    CHECK(!dosvm_write(v,0x30000,code,sizeof(code)) && !dosvm_write(v,0x40000,data,sizeof(data)));
    cur.tf.eip=0x30000; cur.tf.edx=0x3C9; cur.tf.esi=0x40000; cur.tf.ecx=2048;
    CHECK(!dpmi_io_repeat(v,&cur)); CHECK(!dosvm_io_burst(v,&cur));
    CHECK(cur.tf.ecx==1023 && cur.tf.esi==0x40401 && cur.tf.eip==0x30000);
    /* All debugger/IF boundaries retain the scalar path. */
    for (unsigned guard=0;guard<5;guard++) {
        cur.tf.ecx=100;
        if (guard==0) cur.tf.eflags|=V86_TF;
        if (guard==1) v->monitor.shadow=true;
        if (guard==2) v->dpmi.shadow=true;
        if (guard==3) v->dpmi.dr7=1;
        if (guard==4) v->dpmi.return_steps=1;
        CHECK(!dosvm_io_burst(v,&cur) && cur.tf.ecx==100);
        cur.tf.eflags&=~V86_TF; v->monitor.shadow=false; v->dpmi.shadow=false; v->dpmi.dr7=0; v->dpmi.return_steps=0;
    }
    /* Segment fault at the ninth element: no component or pointer is
     * advanced for the faulting memory operand. */
    client_desc(v,902,0,0x40007,0xF2,0x40); cur.tf.ds=DPMI_SEL(902);
    cur.tf.eip=0x30000; cur.tf.esi=0x40000; cur.tf.ecx=100;
    port_out(v,0x3C8,1,0);
    CHECK(!dpmi_io_repeat(v,&cur)); (void)dosvm_io_burst(v,&cur);
    CHECK(cur.tf.ecx==92 && cur.tf.esi==0x40008 && v->vga.dac_index==2 && v->vga.dac_component==2);
    CHECK(!dosvm_fullscreen_leave(dosvm_key(v),false)); destroy(v,true); empty();
    fs_expected_owner=0; fs_vbe_available=available;
    puts("PASS fx-dosvga: REP stops at IRQ/tick/reschedule, bounded 1024-element slice, TF/shadow/watch/return guards and exact fault progress");
}
static void test_dosvga_counted(void)
{
    window_fixtures(); bool available=fs_vbe_available; fs_vbe_available=true;
    struct dosvm *v=dosvga_native_vm(true);
    const uint8_t code[]={0xBA,0xC8,3,0,0,0xB0,0,0xEE,0x42, /* index OUT, INC EDX */
        0xBB,0,0,4,0,0xB9,0,3,0,0, /* MOV EBX,40000h; MOV ECX,768 */
        0xEB,0,0x8A,3,0x43,0xEE,0x49,0x75,0xF7,0x90};
    uint8_t data[768]; for (unsigned i=0;i<sizeof(data);i++) data[i]=(i*7+13)&63;
    CHECK(!dosvm_write(v,0x30000,code,sizeof(code)) && !dosvm_write(v,0x40000,data,sizeof(data)));
    cur.tf.eip=0x30000;
    unsigned counted=v->perf.dac_counted;
    unsigned exits=fx27_run(v,0x30000+sizeof(code)-1,100000,false);
    CHECK(exits<=2 && v->perf.dac_counted-counted>=760);
    CHECK(cur.tf.ecx==0 && cur.tf.ebx==0x40300);
    CHECK(!memcmp(v->vga.dac,data,sizeof(data)));
    printf("PASS fx-dosvga: native VBE counted palette exits=%u counted=%u (six decoded instructions reduced to one per recognized component)\n",
        exits,v->perf.dac_counted-counted);
    const uint8_t poll[]={0xEC,0xA8,8,0x74,0xFB,0x90};
    CHECK(!dosvm_write(v,0x30000,poll,sizeof(poll)));
    cur.tf.eip=0x30000; cur.tf.edx=0x3DA;
    v->video_blank=0; v->video_vblank_us=0;
    exits=fx27_run(v,0x30000+sizeof(poll)-1,100000,false);
    CHECK(exits==1 && (cur.tf.eax&8) && !v->vga.attr_data_phase);
    puts("PASS fx-dosvga: native VBE TEST/branch/status retrace loop uses one bounded exit with exact AC reset");
    CHECK(!dosvm_fullscreen_leave(dosvm_key(v),false)); destroy(v,true); empty();
    fs_expected_owner=0; fs_vbe_available=available;
}
#include "dosvm_dosvga_power_test.inc"
#include "dosvm_dosvga_bus_test.inc"
#include "dosvm_duke3c4_test.inc"
#include "dosvm_t30dosvga_test.inc" /* fx-t30-dosvga: direct VGA ownership of the full-screen owner */
static void test_dosvga_all(void)
{
    test_dosvga(); test_dosvga_cursors(); test_dosvga_indexed();
    test_dosvga_palette(); test_dosvga_strings(); test_dosvga_string_limits(); test_dosvga_counted();
    test_dosvga_power();
    test_dosvga_bus(); test_dosvga_direct();
    test_duke3c4();
    test_t30dosvga();
    printf("fx-dosvga checks=%u PASS\n",checks);
}
