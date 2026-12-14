/* fx-t30-dosvga: direct VGA ownership of the full-screen DOS VM (T23 img30
 * 18cc885e, Duke Nukem 3D window n=176: vga_io exits=125096 us=971009,
 * port 3C4h 117176 exits, 3CEh 7128, every one on the entry route at about
 * 8 us). The owner behind the firmware provider holds every decoded VGA
 * register and exits on none of them; the switch away reads the adapter
 * back into the model; a background, windowed or returning VM never holds
 * a port. docs/validation/fx-t30-dosvga.md.
 * SPDX-License-Identifier: GPL-2.0-only */
static unsigned t30_exits;
/* One guest port cycle under the live I/O bitmap: every addressed byte
 * permitted is an adapter cycle without an exit (Intel SDM Vol. 1 19.5.2:
 * a word checks both bits); otherwise the access exits to the monitor. */
static bool t30_passed(uint16_t port, unsigned width)
{
    if (!fs_ports) return false;
    for (unsigned i=0;i<width;i++) if (fs_bitmap[(port+i)/8]&(1u<<((port+i)%8))) return false;
    return true;
}
static void t30_out(struct dosvm *v, uint16_t port, unsigned width, uint32_t value)
{
    if (t30_passed(port,width)) {
        g_current=v->task;
        for (unsigned i=0;i<width;i++) hardware.out(hardware.arg,(uint16_t)(port+i),(uint8_t)(value>>(8*i)));
        g_current=&caller;
        return;
    }
    t30_exits++;
    dosvga_owner_out(v,port,width,value);
}
static uint8_t t30_in(struct dosvm *v, uint16_t port)
{
    if (t30_passed(port,1)) {
        g_current=v->task; uint8_t byte=hardware.in(hardware.arg,port); g_current=&caller;
        return byte;
    }
    t30_exits++;
    g_current=v->task; uint8_t byte=(uint8_t)port_in(v,port,1); g_current=&caller;
    return byte;
}
static void t30_denied_all(void)
{
    for (unsigned i=0;i<sizeof(fs_bitmap);i++) CHECK(fs_bitmap[i]==0xFF);
}
static struct dosvm *t30_vm(const char *name, struct dosvm_key *key)
{
    memset(fs_bitmap,0xFF,sizeof(fs_bitmap)); /* the TSS map starts all denied (gdt_init) */
    struct ciuki_dosvm_command w;
    CHECK(!create_window(0,name,&w));
    *key=(struct dosvm_key){w.id,w.generation};
    struct dosvm *v=dosvm_lookup(*key);
    CHECK(dosvm_input_focus(*key,true));
    int10(v,0x13,0,0,0);
    return v;
}
static void t30_enter(struct dosvm *v, struct dosvm_key key)
{
    v->fullscreen_parked=true;
    CHECK(!dosvm_fullscreen_enter(key));
    dosvm_fullscreen_switch(v->task); CHECK(fs_ports);
}
static void t30_finish(struct dosvm_key key)
{
    struct ciuki_dosvm_command w=command_for(key.id,key.generation);
    CHECK(!finish_test_vm(&w,sizeof(w))); empty();
}
/* 1. The table, both profiles, every port, the sentinel. */
static void test_t30_audit(void)
{
    static uint8_t map[8193];
    memset(map,0xFF,sizeof(map));
    CHECK(ARCH_VGA_PORT_ROWS==0x30);
    for (unsigned i=0;i<ARCH_VGA_PORT_ROWS;i++) {
        CHECK(arch_vga_port_table[i].port==0x3B0+i && arch_vga_port_table[i].note);
        CHECK(arch_vga_port_table[i].class<=ARCH_VGA_PORT_STATUS);
    }
    CHECK(arch_vga_port_class_of(0x3AF)==ARCH_VGA_PORT_NONE && arch_vga_port_class_of(0x3E0)==ARCH_VGA_PORT_NONE);
    /* No owner: nothing opens, whatever the other flags say. */
    struct arch_vga_grant none={.owner=false,.direct=true};
    arch_vga_bitmap_grant(map,&none);
    for (unsigned p=0;p<65536;p++) CHECK(map[p/8]&(1u<<(p%8)));
    CHECK(map[8192]==0xFF);
    /* Direct: the audited set, the parallel port and 3C3h denied. */
    struct arch_vga_grant direct={.owner=true,.direct=true};
    arch_vga_bitmap_grant(map,&direct);
    for (unsigned p=0;p<65536;p++) CHECK(!!(map[p/8]&(1u<<(p%8)))==t30_direct_denied(p));
    CHECK((map[0x3BC/8]&0xF0)==0xF0 && map[8192]==0xFF);
    CHECK(!t30_direct_denied(0x3C4) && !t30_direct_denied(0x3C5) && !t30_direct_denied(0x3CE) &&
          !t30_direct_denied(0x3CF) && !t30_direct_denied(0x3C0) && !t30_direct_denied(0x3C8) &&
          !t30_direct_denied(0x3C9) && !t30_direct_denied(0x3DA) && t30_direct_denied(0x3C3) &&
          t30_direct_denied(0x3BC));
    /* Review 2: the CRTC pair stays trapped in the direct profile too. */
    CHECK(t30_direct_denied(0x3D4) && t30_direct_denied(0x3D5) && t30_direct_denied(0x3B4) && t30_direct_denied(0x3B5));
    /* Direct without a scanout retrace bit (fx-war2ret): only the status
     * addresses exit. */
    struct arch_vga_grant toggling={.owner=true,.direct=true,.status_virtual=true};
    arch_vga_bitmap_grant(map,&toggling);
    for (unsigned p=0;p<65536;p++)
        CHECK(!!(map[p/8]&(1u<<(p%8)))==(t30_direct_denied(p) || p==0x3BA || p==0x3DA));
    /* Filtered (a native provider's lease): the policy before this change,
     * the data ports following the shadow index. */
    for (unsigned seq=0;seq<2;seq++) for (unsigned gc=0;gc<2;gc++) {
        struct arch_vga_grant filtered={.owner=true,.direct=false,.seq_extension=seq,.gc_extension=gc};
        arch_vga_bitmap_grant(map,&filtered);
        for (unsigned p=0;p<65536;p++) {
            bool open=arch_vga_direct_port(p) && !(p==0x3C5 && seq) && !(p==0x3CF && gc);
            CHECK(!!(map[p/8]&(1u<<(p%8)))==!open);
        }
    }
    /* A revocation after any grant denies the table again and nothing else. */
    map[0x300/8]=0;
    arch_vga_bitmap(map,false);
    for (unsigned p=0x3B0;p<0x3E0;p++) CHECK(map[p/8]&(1u<<(p%8)));
    CHECK(map[0x300/8]==0 && map[8192]==0xFF);
    puts("PASS fx-t30-dosvga audit: 48-row table, direct/filtered/status-virtual profiles over 65536 ports, parallel port and sentinel");
}
/* 2. The img30 exit mix replayed under the live bitmap: in the direct
 * profile not one VGA cycle exits; the adapter receives every byte. */
static void test_t30_replay(void)
{
    window_fixtures();
    struct dosvm_key key; struct dosvm *v=t30_vm("Duke3D replay",&key);
    dosvga_bus_reset(6);
    t30_enter(v,key);
    CHECK(fs_grant.direct && !fs_grant.status_virtual);
    CHECK(strstr(last_ports_log,"policy=direct") && strstr(last_ports_log,"provider=firmware-video") &&
          strstr(last_ports_log,"status=adapter") && strstr(last_ports_log,"capture=hardware") &&
          strstr(last_ports_log,"crtc=shadow") && strstr(last_ports_log,"sr_guard=none"));
    t30_exits=0;
    /* n=176: 117176 OUT DX,AX 3C4h (SR02 map mask, one plane column after
     * another), 7128 OUT DX,AX 3CEh (GR08 bit mask / GR04 read map). */
    const unsigned mix_3c4=117176, mix_3ce=7128;
    for (unsigned i=0;i<mix_3c4;i++) t30_out(v,0x3C4,2,(uint32_t)((1u<<(i&3))<<8)|2u);
    for (unsigned i=0;i<mix_3ce;i++) t30_out(v,0x3CE,2,(i&1) ? 0xA508u : (uint32_t)(((i>>1)&3)<<8)|4u);
    /* The other audited ports of a Mode X frame: retrace waits, a page
     * flip, a border, a palette fade step, the mask. */
    for (unsigned i=0;i<500;i++) (void)t30_in(v,0x3DA);
    for (unsigned i=0;i<70;i++) { t30_out(v,0x3D4,2,0x120Cu|((i&1)<<8)); t30_out(v,0x3D4,2,0x340Du); }
    (void)t30_in(v,0x3DA); t30_out(v,0x3C0,1,0x11); t30_out(v,0x3C0,1,0x2A);
    t30_out(v,0x3C0,1,0x20); (void)t30_in(v,0x3DA); /* the index written, the flip-flop reset */
    t30_out(v,0x3C8,1,0);
    for (unsigned i=0;i<256;i++) for (unsigned k=0;k<3;k++) t30_out(v,0x3C9,1,(uint8_t)((i+k*7)&63));
    t30_out(v,0x3C6,1,0xFF);
    (void)t30_in(v,0x3CC); (void)t30_in(v,0x3CA); (void)t30_in(v,0x3C2);
    unsigned total=mix_3c4+mix_3ce+500+140+5+1+768+1+3;
    printf("fx-t30-dosvga replay: cycles=%u exits=%u (img30 window n=176: 125096 exits, 971009 us)\n",total,t30_exits);
    CHECK(t30_exits*100u<125096u); /* the directive's bound: under 1 % of the img30 figure */
    CHECK(t30_exits==140); /* only the 70 page flips' CRTC words (review 2), forwarded by the shadow */
    /* The adapter has the guest's last values: nothing was swallowed. */
    CHECK(dosvga_bus.si==2 && dosvga_bus.seq[2]==(1u<<((mix_3c4-1)&3)));
    CHECK(dosvga_bus.gi==8 && dosvga_bus.gc[8]==0xA5 && dosvga_bus.gc[4]==(((mix_3ce-2)>>1)&3));
    CHECK(dosvga_bus.ci==0x0D && dosvga_bus.crtc[0x0C]==0x13 && dosvga_bus.crtc[0x0D]==0x34);
    CHECK(dosvga_bus.attr[0x11]==0x2A && dosvga_bus.ai==0x20 && !dosvga_bus.ac_data);
    CHECK(dosvga_bus.clut[255][2]==(uint8_t)(((255+14)&63)<<2) && dosvga_bus.mask==0xFF && dosvga_bus.wi==0);
    /* Alt+Tab: the ports close at the key, before any worker runs; the
     * switch away reads everything back from the adapter. */
    (void)dosvm_fullscreen_input(INPUT_KEY,0x38,1);
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x0F,1));
    t30_denied_all(); dosvm_fullscreen_switch(v->task); t30_denied_all();
    dosvm_fullscreen_poll(); CHECK(!v->fullscreen && !fullscreen_owner);
    (void)dosvm_fullscreen_input(INPUT_KEY,0x0F,0); (void)dosvm_fullscreen_input(INPUT_KEY,0x38,0);
    CHECK(v->vga.seq[2]==(1u<<((mix_3c4-1)&3)) && v->vga.seq_index==2);
    CHECK(v->vga.gc[8]==0xA5 && v->vga.gc_index==8);
    CHECK(v->vga.crtc[0x0C]==0x13 && v->vga.crtc[0x0D]==0x34 && v->vga.crtc_index==0x0D);
    CHECK(v->vga.attr[0x11]==0x2A && v->vga.attr_index==0x20 && !v->vga.attr_data_phase);
    for (unsigned i=0;i<256;i++) for (unsigned k=0;k<3;k++) CHECK(v->vga.dac[i][k]==((i+k*7)&63));
    CHECK(v->vga.dac_mask==0xFF && v->vga.dac_index==0 && !v->vga.dac_component);
    CHECK(strstr(last_dosvm_log,"fullscreen=0"));
    struct ciuki_input_event out;
    while (dosvm_fullscreen_desktop_event(&out)) {}
    CHECK(dosvm_input_focus(key,true));
    t30_finish(key);
    puts("PASS fx-t30-dosvga replay: 125096-cycle img30 mix and the audited ports retire without an exit; Alt+Tab closes the ports at the key and the adapter state reaches the model");
}
/* 3. State capture round trip on the S3 register oracle: the guest leaves
 * every controller mid-transaction; the model gets the adapter's state;
 * a re-entry on a fresh adapter restores it, flip-flop and cursors too. */
static void test_t30_roundtrip(void)
{
    window_fixtures();
    struct dosvm_key key; struct dosvm *v=t30_vm("VGA round trip",&key);
    dosvga_bus_reset(6);
    t30_enter(v,key);
    t30_exits=0;
    t30_out(v,0x3C2,1,0xE3);                               /* Mode X 480-line clock/polarity */
    t30_out(v,0x3D4,2,0x120Cu); t30_out(v,0x3D4,2,0x340Du);  /* page flip, index left at 0Dh */
    t30_out(v,0x3C4,2,0x0502u); t30_out(v,0x3C4,1,4);        /* SR02=05h, index left at 04h */
    t30_out(v,0x3CE,2,0xA508u); t30_out(v,0x3CE,1,5);        /* GR08=A5h, index left at 05h */
    (void)t30_in(v,0x3DA); t30_out(v,0x3C0,1,0x11); t30_out(v,0x3C0,1,0x2A); /* border */
    t30_out(v,0x3C0,1,0x31);                                /* index written, data pending */
    t30_out(v,0x3C8,1,37);
    t30_out(v,0x3C9,1,0x2A); t30_out(v,0x3C9,1,0x35); t30_out(v,0x3C9,1,0x3F);
    t30_out(v,0x3C8,1,38); t30_out(v,0x3C9,1,0x11); t30_out(v,0x3C9,1,0x22); /* partial triplet */
    t30_out(v,0x3C6,1,0xFE);
    CHECK(t30_exits==2); /* the two CRTC words, forwarded by the shadow */
    CHECK(dosvga_bus.ac_data && dosvga_bus.ai==0x31 && dosvga_bus.wc==2);
    /* Return to the desktop by the API (the desktop's own request). */
    CHECK(!dosvm_fullscreen_leave(key,false)); t30_denied_all();
    dosvm_fullscreen_switch(v->task); t30_denied_all();
    const cvga_state *g=&v->vga;
    CHECK(g->misc==0xE3 && g->crtc[0x0C]==0x12 && g->crtc[0x0D]==0x34 && g->crtc_index==0x0D);
    CHECK(g->seq[2]==0x05 && g->seq_index==4 && g->gc[8]==0xA5 && g->gc_index==5);
    /* An IBM-class VGA returns the attribute address from 3C0h in both
     * flip-flop states and hides the state itself (vga_attr_address): the
     * capture takes the index state, as the VDD's readback must. The
     * address survives; a data byte pending at the exact switch instant
     * is the one loss, the same as on Windows 98. */
    CHECK(g->attr[0x11]==0x2A && g->attr_index==0x31 && !g->attr_data_phase);
    CHECK(g->dac[37][0]==0x2A && g->dac[37][1]==0x35 && g->dac[37][2]==0x3F && g->dac_mask==0xFE);
    /* The partial triplet of entry 38 cannot be read back from a VGA DAC:
     * the write index is kept and the entry starts over (Windows 98). */
    CHECK(g->dac_index==38 && g->dac_write_index==38 && !g->dac_component && !g->dac_read_mode);
    /* Re-entry on a reset adapter: the model's state, cursors included. */
    dosvga_bus_reset(6);
    t30_enter(v,key);
    CHECK(dosvga_bus.misc==0xE3 && dosvga_bus.crtc[0x0C]==0x12 && dosvga_bus.crtc[0x0D]==0x34 && dosvga_bus.ci==0x0D);
    CHECK(dosvga_bus.seq[2]==0x05 && dosvga_bus.si==4 && dosvga_bus.gc[8]==0xA5 && dosvga_bus.gi==5);
    CHECK(dosvga_bus.attr[0x11]==0x2A && dosvga_bus.ai==0x31 && !dosvga_bus.ac_data);
    dosvga_bus_cursor(&v->vga); dosvga_bus_palette(&v->vga,false);
    CHECK(dosvga_bus.wi==38 && !dosvga_bus.wc && dosvga_bus.mask==0xFE);
    /* The guest continues: a fresh AC transaction (every real sequence
     * resets the flip-flop with a status read first) and entry 38 from its
     * red component. */
    t30_exits=0;
    (void)t30_in(v,0x3DA); t30_out(v,0x3C0,1,0x31); t30_out(v,0x3C0,1,0x05);
    t30_out(v,0x3C9,1,0x11); t30_out(v,0x3C9,1,0x22); t30_out(v,0x3C9,1,0x33);
    CHECK(!t30_exits && dosvga_bus.attr[0x11]==0x05 && !dosvga_bus.ac_data);
    CHECK(dosvga_bus.clut[38][0]==0x11<<2 && dosvga_bus.clut[38][1]==0x22<<2 && dosvga_bus.clut[38][2]==0x33<<2);
    CHECK(!dosvm_fullscreen_leave(key,false)); t30_denied_all();
    CHECK(v->vga.attr[0x11]==0x05 && v->vga.dac[38][2]==0x33 && v->vga.dac_index==39);
    t30_finish(key);
    fs_port_in=0; fs_port_out=0;
    /* QEMU's std VGA reads 00h from 3C0h in the data state (hw/display/
     * vga.c vga_ioport_read, VGA_ATT_W): there the phase is captured too. */
    window_fixtures();
    v=t30_vm("VGA QEMU phase",&key);
    t30_enter(v,key);
    hardware=qemu_bus; vga_hardware_load(&v->vga,&hardware);
    (void)cvga_read_port(&fs_card,0x3DA,0); cvga_write_port(&fs_card,0x3C0,0x11); cvga_write_port(&fs_card,0x3C0,0x2A);
    cvga_write_port(&fs_card,0x3C0,0x31); /* data pending */
    CHECK(fs_card.attr_data_phase && !v->vga.attr_data_phase);
    CHECK(!dosvm_fullscreen_leave(key,false)); t30_denied_all();
    CHECK(v->vga.attr[0x11]==0x2A && v->vga.attr_index==0x31 && v->vga.attr_data_phase);
    memset(&fs_card,0,sizeof(fs_card));
    t30_enter(v,key); hardware=qemu_bus; vga_hardware_load(&v->vga,&hardware);
    CHECK(fs_card.attr_index==0x31 && fs_card.attr_data_phase && fs_card.attr[0x11]==0x2A);
    cvga_write_port(&fs_card,0x3C0,0x05); CHECK(fs_card.attr[0x11]==0x05 && !fs_card.attr_data_phase);
    CHECK(!dosvm_fullscreen_leave(key,false));
    CHECK(v->vga.attr[0x11]==0x05 && !v->vga.attr_data_phase);
    t30_finish(key);
    puts("PASS fx-t30-dosvga round trip: misc/CRTC/sequencer/GC/AC/DAC written directly, captured from the adapter (address, write index; the flip-flop phase where the adapter shows it), restored on re-entry, transactions continued");
}
/* 4. Planes written through the direct aperture reach the model at the
 * switch away (the PTE dirty bits name the pages). */
static void test_t30_planes(void)
{
    window_fixtures();
    struct dosvm_key key; struct dosvm *v=t30_vm("VGA planes",&key);
    t30_enter(v,key);
    hardware=card_bus; vga_hardware_load(&v->vga,&hardware);
    /* Mode X stores: plane 1 at offset 0x0010 and plane 3 at 0x5020 with
     * the map mask, chain-4 off. */
    cvga_write_port(&fs_card,0x3C4,4); cvga_write_port(&fs_card,0x3C5,0x06);
    cvga_write_port(&fs_card,0x3C4,2); cvga_write_port(&fs_card,0x3C5,0x02);
    cvga_write_vram(&fs_card,0xA0010,0x5A);
    cvga_write_port(&fs_card,0x3C5,0x08);
    cvga_write_vram(&fs_card,0xA5020,0xC3);
    CHECK(v->vga.plane[1][0x0010]!=0x5A && v->vga.plane[3][0x5020]!=0xC3);
    uint32_t *pd=P2V(v->as.pd_phys),*pt=P2V(pd[0]&~0xFFFu);
    pt[0xA0]|=0x40u; pt[0xA5]|=0x40u;
    /* Alt+Enter back to the window. */
    (void)dosvm_fullscreen_input(INPUT_KEY,0x38,1);
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x1C,1)); t30_denied_all();
    (void)dosvm_fullscreen_input(INPUT_KEY,0x1C,0); (void)dosvm_fullscreen_input(INPUT_KEY,0x38,0);
    dosvm_fullscreen_poll(); CHECK(!v->fullscreen);
    CHECK(v->vga.plane[1][0x0010]==0x5A && v->vga.plane[3][0x5020]==0xC3);
    CHECK(v->vga.seq[2]==0x08 && v->vga.seq[4]==0x06 && v->vga.seq_index==2);
    t30_finish(key);
    puts("PASS fx-t30-dosvga planes: direct aperture stores and the map mask captured on the hotkey return");
}
/* 5. Every switch-away path closes the ports at once and captures the
 * register the guest wrote directly: hotkey, background, secure attention,
 * API return, stop, power, watchdog owner-lost. */
static void test_t30_paths(void)
{
    for (unsigned path=0;path<7;path++) {
        window_fixtures();
        struct dosvm_key key; struct dosvm *v=t30_vm("VGA switch paths",&key);
        dosvga_bus_reset(6);
        t30_enter(v,key);
        t30_exits=0;
        t30_out(v,0x3C4,2,(uint32_t)((path+1)<<8)|2u);
        CHECK(!t30_exits && dosvga_bus.seq[2]==path+1);
        switch (path) {
        case 0: (void)dosvm_fullscreen_input(INPUT_KEY,0x38,1); CHECK(dosvm_fullscreen_input(INPUT_KEY,0x1C,1)); break;
        case 1: (void)dosvm_fullscreen_input(INPUT_KEY,0x38,1); CHECK(dosvm_fullscreen_input(INPUT_KEY,0x0F,1)); break;
        case 2:
            CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x1D,1)); CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x38,1));
            CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x153,1)); break;
        case 3: CHECK(!dosvm_fullscreen_leave(key,false)); break;
        case 4: dosvm_fullscreen_stopping(v); break;
        case 5: CHECK(!dosvm_fullscreen_prepare_power()); break;
        case 6: CHECK(dosvm_input_focus(key,false)); break; /* the watchdog sees owner-lost */
        }
        /* The keys and the stop close the ports in their own path; a lost
         * owner is the watchdog's finding, at its next poll. */
        if (path<3 || path==4) { t30_denied_all(); dosvm_fullscreen_switch(v->task); t30_denied_all(); }
        if (path==6) {
            t30_exits=0; t30_out(v,0x3C4,2,0x0F02u); CHECK(!t30_exits && dosvga_bus.seq[2]==0x0F);
            dosvm_fullscreen_poll(); t30_denied_all();
            CHECK(!v->fullscreen && !fullscreen_owner && v->vga.seq[2]==0x0F);
            t30_out(v,0x3C4,2,(uint32_t)((path+1)<<8)|2u);
            CHECK(t30_exits==1 && dosvga_bus.seq[2]==0x0F && v->vga.seq[2]==path+1);
        }
        /* Until the worker captures, a hotkey's guest still holds the
         * display: its cycle now exits and is forwarded through the
         * monitor, then read back. After the API return, a stop or power
         * preparation nothing reaches the adapter. */
        bool live=path<3;
        t30_exits=0; t30_out(v,0x3C4,2,0x0F02u);
        CHECK(t30_exits==1 && dosvga_bus.seq[2]==(live || path==6 ? 0x0Fu : path+1));
        if (path==4) CHECK(!dosvm_fullscreen_leave(key,false));
        if (path<3) dosvm_fullscreen_poll();
        CHECK(!v->fullscreen && !fullscreen_owner); t30_denied_all();
        /* The model: the captured adapter value (live), the window's own
         * model after a completed return (3, 5, 6), or the direct write
         * that the stop captured with the revoked cycle dropped (4). */
        CHECK(v->vga.seq[2]==(path==4 ? path+1 : 0x0Fu));
        if (path==5) dosvm_fullscreen_finish_power();
        (void)dosvm_fullscreen_input(INPUT_RESYNC,0,0);
        struct ciuki_input_event out;
        while (dosvm_fullscreen_desktop_event(&out)) {}
        CHECK(dosvm_input_focus(key,true));
        v->fullscreen_suspended=false; v->fullscreen_error=0;
        t30_finish(key);
    }
    fs_port_in=0; fs_port_out=0;
    puts("PASS fx-t30-dosvga paths: hotkey, Alt+Tab, Ctrl+Alt+Del, API, stop, power and owner-lost close the ports at once and capture the direct writes");
}
/* 6. A background or windowed VM never holds a port; the owner's grant
 * follows its task alone. */
static void test_t30_background(void)
{
    window_fixtures();
    struct dosvm_key ka,kb; struct dosvm *a=t30_vm("VGA owner",&ka);
    struct ciuki_dosvm_command w;
    fake_current=&fake_proc[1]; CHECK(!create_window(3,"VGA background",&w)); fake_current=&fake_proc[0];
    kb=(struct dosvm_key){w.id,w.generation}; struct dosvm *b=dosvm_lookup(kb);
    int10(b,0x13,0,0,0);
    CHECK(dosvm_input_focus(ka,true));
    dosvga_bus_reset(6);
    t30_enter(a,ka);
    dosvm_fullscreen_switch(b->task); t30_denied_all(); CHECK(!fs_ports);
    dosvm_fullscreen_switch(&caller); t30_denied_all();
    dosvm_fullscreen_switch(a->task); CHECK(fs_ports && !t30_direct_denied(0x3C4) && !(fs_bitmap[0x3C4/8]&(1u<<(0x3C4%8))));
    /* The windowed VM's cycles go to its own model, never to the adapter. */
    uint8_t before=dosvga_bus.seq[2];
    g_current=b->task; port_out(b,0x3C4,2,0x0F02u); g_current=&caller;
    CHECK(b->vga.seq[2]==0x0F && dosvga_bus.seq[2]==before);
    /* A parked or held owner is not live either. */
    a->fullscreen_hold=true; dosvm_fullscreen_switch(a->task); t30_denied_all();
    a->fullscreen_hold=false; dosvm_fullscreen_switch(a->task); CHECK(fs_ports);
    CHECK(!dosvm_fullscreen_leave(ka,false)); t30_denied_all();
    dosvm_fullscreen_switch(a->task); t30_denied_all();
    fake_current=&fake_proc[1]; w=command_for(kb.id,kb.generation); CHECK(!finish_test_vm(&w,sizeof(w)));
    fake_current=&fake_proc[0];
    t30_finish(ka);
    fs_port_in=0; fs_port_out=0;
    puts("PASS fx-t30-dosvga background: a second VM, the caller and a held owner get no port; the owner's grant follows its own task");
}
/* 7. The two exceptions keep their trap: an adapter whose retrace bit is
 * not a scanout (status virtual), and a native provider's lease (filtered). */
static void test_t30_exceptions(void)
{
    window_fixtures();
    struct dosvm_key key; struct dosvm *v=t30_vm("VGA status",&key);
    hardware=card_bus; fs_dumb_retrace=true;
    t30_enter(v,key);
    CHECK(fs_grant.direct && fs_grant.status_virtual);
    CHECK(strstr(last_dosvm_log,"policy=direct") && strstr(last_dosvm_log,"status=vm-clock"));
    for (unsigned p=0;p<65536;p++)
        CHECK(!!(fs_bitmap[p/8]&(1u<<(p%8)))==(t30_direct_denied(p) || p==0x3BA || p==0x3DA));
    t30_exits=0; unsigned reads=fs_status_reads;
    (void)t30_in(v,0x3DA);
    CHECK(t30_exits==1 && fs_status_reads==reads+1);
    t30_out(v,0x3C4,2,0x0702u); CHECK(t30_exits==1 && fs_card.seq[2]==7);
    CHECK(!dosvm_fullscreen_leave(key,false)); t30_denied_all();
    CHECK(v->vga.seq[2]==7);
    fs_dumb_retrace=false;
    t30_finish(key);
    /* Filtered: a native provider. */
    window_fixtures();
    v=t30_vm("VGA native",&key);
    dosvga_bus_reset(6); fs_native=true;
    t30_enter(v,key);
    CHECK(!fs_grant.direct);
    CHECK(strstr(last_dosvm_log,"policy=filtered") && strstr(last_dosvm_log,"provider=native-driver") &&
          strstr(last_dosvm_log,"capture=shadow"));
    for (unsigned p=0;p<65536;p++) CHECK(!!(fs_bitmap[p/8]&(1u<<(p%8)))==!arch_vga_direct_port(p));
    t30_exits=0;
    t30_out(v,0x3C4,2,0x0302u); CHECK(t30_exits==1 && dosvga_bus.seq[2]==3 && v->vga.seq[2]==3);
    t30_out(v,0x3C5,1,0x05); CHECK(t30_exits==1 && dosvga_bus.seq[2]==5);
    t30_out(v,0x3C4,1,0x08); t30_out(v,0x3C5,1,0x06); /* the S3 unlock stays filtered */
    CHECK(t30_exits==3 && !dosvga_bus.seq[8] && dosvga_bus.si==2);
    CHECK(!dosvm_fullscreen_leave(key,false)); t30_denied_all();
    CHECK(v->vga.seq[2]==5 && v->vga.seq_index==8);
    fs_native=false;
    t30_finish(key);
    fs_port_in=0; fs_port_out=0;
    puts("PASS fx-t30-dosvga exceptions: a toggling retrace bit keeps 3BAh/3DAh trapped under direct ownership; a native provider keeps the filtered shadow policy");
}
/* 8. Review 1: the hold window. Between the key and the worker's capture
 * the owner runs trapped; its cycles reach the adapter byte for byte, in
 * its own order, with no stale shadow in between. */
static void test_t30_hold(void)
{
    window_fixtures();
    struct dosvm_key key; struct dosvm *v=t30_vm("VGA hold window",&key);
    dosvga_bus_reset(6);
    t30_enter(v,key);
    t30_exits=0;
    (void)t30_in(v,0x3DA); t30_out(v,0x3C0,1,0x31);   /* AC index written, data pending */
    t30_out(v,0x3C8,1,38);                            /* DAC write index */
    t30_out(v,0x3C4,1,4);                             /* sequencer index SR04 */
    CHECK(!t30_exits && dosvga_bus.ac_data && dosvga_bus.wi==38 && dosvga_bus.si==4);
    (void)dosvm_fullscreen_input(INPUT_KEY,0x38,1);
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x0F,1)); t30_denied_all();
    /* The pending AC data byte: through the monitor, straight to 3C0h,
     * without a status read in between. */
    t30_out(v,0x3C0,1,0x05);
    CHECK(t30_exits==1 && dosvga_bus.attr[0x11]==0x05 && !dosvga_bus.ac_data && dosvga_bus.ai==0x31);
    CHECK(t30_in(v,0x3C8)==38);                       /* the adapter's cursor, not a shadow's */
    t30_out(v,0x3C9,1,0x11); t30_out(v,0x3C9,1,0x22); t30_out(v,0x3C9,1,0x33);
    CHECK(dosvga_bus.clut[38][0]==0x11<<2 && dosvga_bus.clut[38][2]==0x33<<2 && dosvga_bus.wi==39);
    t30_out(v,0x3C5,1,0x0E);                          /* data for the index the guest selected directly */
    CHECK(dosvga_bus.seq[4]==0x0E && dosvga_bus.si==4);
    t30_out(v,0x3C4,2,0x0702u); CHECK(dosvga_bus.seq[2]==7);
    (void)t30_in(v,0x3DA); t30_out(v,0x3C0,1,0x20);   /* display on again, index state */
    unsigned exits=t30_exits;
    dosvm_fullscreen_poll(); CHECK(!v->fullscreen && !fullscreen_owner);
    (void)dosvm_fullscreen_input(INPUT_KEY,0x0F,0); (void)dosvm_fullscreen_input(INPUT_KEY,0x38,0);
    CHECK(t30_exits==exits && v->vga.attr[0x11]==0x05 && v->vga.dac[38][1]==0x22 && v->vga.seq[4]==0x0E && v->vga.seq[2]==7);
    CHECK(v->vga.attr_index==0x20 && !v->vga.attr_data_phase && v->vga.dac_index==39 && v->vga.seq_index==2);
    struct ciuki_input_event out;
    while (dosvm_fullscreen_desktop_event(&out)) {}
    CHECK(dosvm_input_focus(key,true));
    t30_finish(key);
    fs_port_in=0; fs_port_out=0;
    puts("PASS fx-t30-dosvga hold window: trapped AC data, DAC cursor read, DAC triplet and sequencer data after a direct index reach the adapter exactly; captured after the poll");
}
/* 9. Review 2: the CRTC pair stays trapped in the direct profile; S3's
 * CR38h/CR39h unlocks and the CR extension space never reach the adapter,
 * the standard registers do. */
static void test_t30_crtc_lock(void)
{
    window_fixtures();
    struct dosvm_key key; struct dosvm *v=t30_vm("VGA CRTC lock",&key);
    dosvga_bus_reset(6);
    t30_enter(v,key);
    CHECK(!t30_passed(0x3D4,1) && !t30_passed(0x3D5,1) && !t30_passed(0x3B4,1) && !t30_passed(0x3B5,1));
    uint8_t ci=dosvga_bus.ci;
    t30_exits=0;
    t30_out(v,0x3D4,2,0x4838u); t30_out(v,0x3D4,2,0xA039u);   /* the X.Org unlock words */
    t30_out(v,0x3D4,1,0x40); t30_out(v,0x3D5,1,0x01);         /* CR40 bit 0: engine enable */
    t30_out(v,0x3D4,1,0x31); t30_out(v,0x3D5,1,0x08);         /* CR31 bit 3: planar override */
    CHECK(t30_exits==6);
    CHECK(!dosvga_bus.crtc[0x38] && !dosvga_bus.crtc[0x39] && !dosvga_bus.crtc[0x40] && !dosvga_bus.crtc[0x31]);
    CHECK(dosvga_bus.ci==ci && v->vga.crtc_index==0x31);
    t30_out(v,0x3D4,2,0x120Cu); t30_out(v,0x3D4,1,0x0D); t30_out(v,0x3D5,1,0x34);
    CHECK(dosvga_bus.crtc[0x0C]==0x12 && dosvga_bus.crtc[0x0D]==0x34 && dosvga_bus.ci==0x0D);
    CHECK(!dosvm_fullscreen_leave(key,false));
    CHECK(v->vga.crtc[0x0C]==0x12 && v->vga.crtc[0x0D]==0x34 && v->vga.crtc_index==0x0D);
    t30_finish(key);
    fs_port_in=0; fs_port_out=0;
    puts("PASS fx-t30-dosvga CRTC lock: 3B4h/3B5h/3D4h/3D5h trapped under direct ownership, CR38h/CR39h/CR40h/CR31h never written, standard CRTC forwarded and captured");
}
/* 10. Review 2: the S3 sequencer extensions a direct owner can unlock are
 * snapshotted at the grant and restored at the revocation, the lock last;
 * another chipset's sequencer is never touched. */
static void test_t30_sr_guard(void)
{
    window_fixtures();
    struct dosvm_key key; struct dosvm *v=t30_vm("VGA SR guard",&key);
    dosvga_bus_reset(6);
    dosvga_bus.seq[0x08]=0x00; dosvga_bus.seq[0x12]=0x3A; dosvga_bus.seq[0x13]=0x51;
    dosvga_bus.seq[0x54]=0x11; dosvga_bus.seq[0x5B]=0x10; dosvga_bus.seq[0x15]=0x22;
    fs_driver_id="s3savage";
    t30_enter(v,key);
    CHECK(strstr(last_ports_log,"sr_guard=s3") && fs_sr_armed && fs_sr08==0x00);
    CHECK(dosvga_bus.seq[0x08]==0x00 && dosvga_bus.si==v->vga.seq_index); /* the snapshot left the lock and the index */
    t30_exits=0;
    t30_out(v,0x3C4,2,0x0608u);                                /* SR08h unlock */
    t30_out(v,0x3C4,2,0x5512u); t30_out(v,0x3C4,2,0x6613u);    /* DCLK PLL */
    t30_out(v,0x3C4,2,0x3354u); t30_out(v,0x3C4,2,0xFF5Bu);    /* panel expansion, status/control */
    t30_out(v,0x3C4,2,0x0F02u);                                /* a standard write, kept */
    CHECK(!t30_exits && dosvga_bus.seq[0x12]==0x55 && dosvga_bus.seq[0x54]==0x33 && dosvga_bus.seq[0x08]==0x06);
    unsigned logs=sr_logs;
    CHECK(!dosvm_fullscreen_leave(key,false));
    CHECK(sr_logs==logs+1 && strstr(last_sr_log,"guard=s3 diff=5 rows=") && strstr(last_sr_log,"lock=06->00"));
    CHECK(strstr(last_sr_log,"rows=8830")); /* SR12h (4), SR13h (5), SR54h (11), SR5Bh (15) */
    CHECK(dosvga_bus.seq[0x12]==0x3A && dosvga_bus.seq[0x13]==0x51 && dosvga_bus.seq[0x54]==0x11);
    CHECK(dosvga_bus.seq[0x5B]==0xFE && dosvga_bus.seq[0x15]==0x22 && dosvga_bus.seq[0x08]==0x00);
    CHECK(dosvga_bus.seq[2]==0x0F && v->vga.seq[2]==0x0F);
    /* Nothing changed: diff=0, the lock untouched. */
    t30_enter(v,key); logs=sr_logs;
    CHECK(!dosvm_fullscreen_leave(key,false));
    CHECK(sr_logs==logs+1 && strstr(last_sr_log,"diff=0 rows=0000 lock=00->00"));
    /* Not S3: no guard, no sequencer extension cycle, the record says so. */
    fs_driver_id="trident"; dosvga_bus_reset(6); dosvga_bus.seq[0x12]=0x3A;
    t30_enter(v,key);
    CHECK(strstr(last_ports_log,"sr_guard=none") && !fs_sr_armed);
    t30_out(v,0x3C4,2,0x0608u); t30_out(v,0x3C4,2,0x5512u);
    logs=sr_logs;
    CHECK(!dosvm_fullscreen_leave(key,false));
    CHECK(sr_logs==logs && dosvga_bus.seq[0x12]==0x55);
    fs_driver_id=0;
    t30_finish(key);
    fs_port_in=0; fs_port_out=0;
    puts("PASS fx-t30-dosvga SR guard: S3 clock/panel sequencer extensions and the SR08h lock restored at the revocation with a record; no-change and non-S3 cases");
}
/* fx-dosblack (T23 upd12p boot 66): the active flat panel (CR6Bh bit 1) is
 * switched on whenever the service holds the adapter (grant, revocation,
 * return), SR31h and the other panel rows are guarded, SR08h is locked while
 * the guest owns the sequencer, and the scanout records name what the
 * screen shows. */
static void dosblack_dark_end(void) { dosvga_bus.seq[0x31]&=(uint8_t)~0x10u; }
static void test_dosblack_panel(void)
{
    window_fixtures();
    struct dosvm_key key; struct dosvm *v=t30_vm("VGA panel guard",&key);
    dosvga_bus_reset(6); dosvga_bus.s3_lock=true;
    dosvga_bus.misc=1; dosvga_bus.crtc[0x6B]=0x02; dosvga_bus.crtc[0x38]=0x00; dosvga_bus.crtc[0x39]=0x5A;
    dosvga_bus.seq[0x08]=0x06; dosvga_bus.seq[0x31]=0x0C; dosvga_bus.seq[0x0D]=0x50; dosvga_bus.seq[0x30]=0x01;
    fs_driver_id="s3savage";
    unsigned panels=panel_logs, scanouts=scanout_logs;
    t30_enter(v,key);
    /* The BIOS's mode set left the panel dark: switched on before the guest
     * runs, the other SR31h bits kept, every lock and index given back. */
    CHECK(panel_logs==panels+1 && strstr(last_panel_log,"phase=grant cr6b=02 sr31=0c->1c sr0d=50 sr30=01 sr08=06 action=enabled"));
    CHECK(dosvga_bus.seq[0x31]==0x1C && dosvga_bus.crtc[0x38]==0x00 && dosvga_bus.crtc[0x39]==0x5A);
    CHECK(fs_sr_armed && fs_sr08==0x06 && dosvga_bus.seq[0x08]==FS_SR_GUEST_LOCK && dosvga_bus.si==v->vga.seq_index);
    CHECK(scanout_logs==scanouts+1 && strstr(last_scanout_log,"phase=grant source=loaded") && strstr(last_scanout_log," dark=0"));
    CHECK(!strstr(last_scanout_log,"dac_nonzero=0 "));
    /* Locked: a sequencer write to SR31h without the S3 unlock does nothing. */
    t30_exits=0;
    t30_out(v,0x3C4,2,0x0C31u);
    CHECK(!t30_exits && dosvga_bus.seq[0x31]==0x1C);
    /* An S3-aware guest unlocks and darkens the panel and blanks the DAC
     * mask: the revocation records what it left and restores the panel. */
    t30_out(v,0x3C4,2,0x0608u); t30_out(v,0x3C4,2,0x0C31u); t30_out(v,0x3C4,2,0x400Du);
    t30_out(v,0x3C6,1,0x00);
    CHECK(!t30_exits && dosvga_bus.seq[0x31]==0x0C && dosvga_bus.seq[0x0D]==0x40 && !dosvga_bus.mask);
    unsigned logs=sr_logs; panels=panel_logs; scanouts=scanout_logs;
    CHECK(!dosvm_fullscreen_leave(key,false));
    CHECK(sr_logs==logs+1 && strstr(last_sr_log,"guard=s3 diff=3 rows=30000 lock=06->06"));
    CHECK(scanout_logs==scanouts+1 && strstr(last_scanout_log,"phase=revoke source=adapter") && strstr(last_scanout_log,"pel=00"));
    CHECK(strstr(last_scanout_log," dark=2"));
    CHECK(panel_logs==panels+2 && strstr(last_panel_log,"phase=return") && strstr(last_panel_log,"action=on"));
    CHECK(dosvga_bus.seq[0x31]==0x1C && dosvga_bus.seq[0x0D]==0x50 && dosvga_bus.seq[0x08]==0x06);
    CHECK(dosvga_bus.crtc[0x38]==0x00 && dosvga_bus.crtc[0x39]==0x5A);
    /* The provider's restore (4F02h of the desktop mode) leaves it dark: the
     * return switches it on and says so. */
    t30_enter(v,key); fs_end_hook=dosblack_dark_end; panels=panel_logs;
    CHECK(!dosvm_fullscreen_leave(key,false));
    fs_end_hook=0;
    CHECK(panel_logs==panels+2 && strstr(last_panel_log,"phase=return cr6b=02 sr31=0c->1c") && strstr(last_panel_log,"action=enabled"));
    CHECK(dosvga_bus.seq[0x31]==0x1C && dosvga_bus.seq[0x08]==0x06);
    /* CRT only (ActiveLCD clear): reported, never written. */
    dosvga_bus.crtc[0x6B]=0x01; dosvga_bus.seq[0x31]=0x0C;
    t30_enter(v,key);
    CHECK(strstr(last_panel_log,"phase=grant cr6b=01 sr31=0c->0c") && strstr(last_panel_log,"action=inactive") && dosvga_bus.seq[0x31]==0x0C);
    CHECK(!dosvm_fullscreen_leave(key,false));
    CHECK(dosvga_bus.seq[0x31]==0x0C);
    /* Another chipset: no panel cycle at all. */
    fs_driver_id="trident"; dosvga_bus_reset(6); dosvga_bus.misc=1; dosvga_bus.crtc[0x6B]=0x02; panels=panel_logs;
    t30_enter(v,key);
    CHECK(!dosvm_fullscreen_leave(key,false));
    CHECK(panel_logs==panels && !dosvga_bus.seq[0x31] && !dosvga_bus.crtc[0x38]);
    fs_driver_id=0;
    t30_finish(key);
    fs_port_in=0; fs_port_out=0;
    puts("PASS fx-dosblack panel guard: active panel switched on at grant/revocation/return with records, SR31h/SR0Dh guarded and restored, SR08h locked for the guest, scanout records name a blank DAC mask; CRT-only and non-S3 untouched");
}
/* 11. Review 3: a full-screen INT 10h reads the DAC back only for the
 * services that return it. */
static void test_t30_service_dac(void)
{
    window_fixtures();
    struct dosvm_key key; struct dosvm *v=t30_vm("VGA service DAC",&key);
    dosvga_bus_reset(6);
    t30_enter(v,key);
    dosvga_bus_dac_reads=0;
    int10(v,0x0F00,0,0,0);                 /* get mode */
    CHECK(dosvga_bus_dac_reads==0);
    int10(v,0x1000,0x0107,0,0);            /* set palette register 07h */
    CHECK(dosvga_bus_dac_reads==0);
    /* Set DAC register 5 (DH red, CH green, CL blue). fx-egavideo: only the
     * entry it sets is read back first (3 reads, never the 768 of a full
     * capture): the direct owner may have loaded it through its own ports. */
    int10(v,0x1010,0x0005,0x1122,0x3300);
    CHECK(dosvga_bus_dac_reads==3 && dosvga_bus.clut[5][0]==0x33<<2 && dosvga_bus.clut[5][1]==0x11<<2 && dosvga_bus.clut[5][2]==0x22<<2);
    int10(v,0x1015,0x0005,0,0);            /* read DAC register: the model needs the adapter's */
    CHECK(dosvga_bus_dac_reads==3+768);
    CHECK(!dosvm_fullscreen_leave(key,false));
    CHECK(dosvga_bus_dac_reads==3+768*2);  /* the leave-time capture */
    t30_finish(key);
    fs_port_in=0; fs_port_out=0;
    puts("PASS fx-t30-dosvga service DAC: no 768-read DAC capture on AH=0Fh/10h setting services, one on AX=1015h and one at the switch away");
}
/* 12. Review 4: a park timeout still reads the registers and the DAC
 * back (the ports and the aperture are revoked), not the planes. */
static void test_t30_park_timeout(void)
{
    window_fixtures();
    struct dosvm_key key; struct dosvm *v=t30_vm("VGA park timeout",&key);
    dosvga_bus_reset(6);
    t30_enter(v,key);
    t30_out(v,0x3C4,2,0x0902u); t30_out(v,0x3C8,1,9); t30_out(v,0x3C9,1,1); t30_out(v,0x3C9,1,2); t30_out(v,0x3C9,1,3);
    v->fullscreen_parked=false; /* the guest never reaches its checkpoint */
    uint64_t began=g_ticks;
    CHECK(!dosvm_fullscreen_leave(key,false));
    CHECK(g_ticks-began>=FS_PARK_MS && v->fullscreen_suspended && v->fullscreen_error==-ETIMEDOUT);
    CHECK(strstr(last_return_log,"park=timeout") && strstr(last_return_log,"capture=registers"));
    CHECK(v->vga.seq[2]==9 && v->vga.dac[9][0]==1 && v->vga.dac[9][2]==3);
    v->fullscreen_suspended=false; v->fullscreen_error=0;
    t30_finish(key);
    fs_port_in=0; fs_port_out=0;
    puts("PASS fx-t30-dosvga park timeout: registers and DAC read back after the park's bound");
}
/* fx-cxrevsr08: the independent S3 bus observes both sides of a real VBE
 * query; the firmware may change its lock/index or fail after doing so. */
static unsigned sr08_firmware_calls;
static int sr08_firmware_error;
static int sr08_query_firmware(struct biosvm_regs *r)
{
    CHECK((uint16_t)r->eax==0x4F01 && dosvga_bus.seq[8]==0x06);
    CHECK(fullscreen_busy && fs_sr_armed && !fs_ports);
    CHECK(dosvm_fullscreen_leave(fs_expected_owner->info.key,false)==-EBUSY);
    int nested=dosvm_fullscreen_vbe_begin(fs_expected_owner);
    CHECK(!nested);
    dosvm_fullscreen_vbe_end(fs_expected_owner,nested);
    CHECK(dosvga_bus.seq[8]==0x06);
    task_sleep_ms(1); /* the outer pin also covers a sleeping firmware call */
    dosvga_bus_out(0x3C4,0x12); dosvga_bus_out(0x3C5,0x7B);
    CHECK(dosvga_bus.seq[0x12]==0x7B); /* extended access is really unlocked */
    dosvga_bus_out(0x3C4,8); dosvga_bus_out(0x3C5,0x09);
    dosvga_bus_out(0x3C4,0x31);
    sr08_firmware_calls++;
    return sr08_firmware_error;
}
static void test_sr08_firmware(void)
{
    window_fixtures();
    struct dosvm_key key; struct dosvm *v=t30_vm("S3 firmware lock",&key);
    dosvga_bus_reset(6); dosvga_bus.s3_lock=true;
    dosvga_bus.seq[8]=0x06; dosvga_bus.seq[0x12]=0x3A;
    fs_driver_id="s3savage"; fs_expected_owner=v; fs_vbe_passthrough=true; fs_vbe_available=true;
    t30_enter(v,key);
    uint8_t saved[FS_SR_ROWS]; memcpy(saved,fs_sr_saved,sizeof(saved));
    const uint8_t locks[]={0x00,0x06,0x0A};
    fs_bios_hook=sr08_query_firmware; sr08_firmware_calls=0;
    for (unsigned i=0;i<sizeof(locks);i++) for (unsigned failure=0;failure<3;failure++) {
        dosvga_bus.seq[8]=locks[i]; dosvga_bus.si=0x54;
        fs_bios_fail=failure==1 ? 0x4F01 : 0;
        sr08_firmware_error=failure==2 ? -EIO : 0;
        struct v86_frame f=vf(0x4F01,0,0x101,0);
        f.es=0x1000; f.tf.edi=0x500;
        g_current=v->task;
        CHECK(!dosvm_vga_bios(v,&f));
        CHECK((uint16_t)f.tf.eax==(failure ? 0x014F : 0x004F));
        CHECK(dosvga_bus.seq[8]==locks[i] && dosvga_bus.si==0x54);
        CHECK(fs_sr_armed && !fs_sr_firmware && !memcmp(saved,fs_sr_saved,sizeof(saved)) && fs_sr08==0x06);
        CHECK(!fullscreen_busy && !v->fullscreen_hold && fs_ports);
        g_current=&caller;
    }
    CHECK(sr08_firmware_calls==9);
    fs_bios_hook=0; fs_bios_fail=0; sr08_firmware_error=0;
    CHECK(!dosvm_fullscreen_leave(key,false));
    CHECK(dosvga_bus.seq[8]==0x06 && dosvga_bus.seq[0x12]==0x3A && !fs_sr_armed);
    /* A windowed VM, another chipset and a native S3 owner get no handoff. */
    CHECK(!dosvm_fullscreen_vbe_begin(v) && !fs_sr_firmware);
    for (unsigned native=0;native<2;native++) {
        fs_native=native; fs_driver_id=native ? "s3savage" : "trident";
        dosvga_bus.seq[8]=0x0A; dosvga_bus.si=0x54;
        t30_enter(v,key);
        CHECK(!fs_sr_armed);
        uint8_t index=dosvga_bus.si;
        g_current=v->task;
        int acquired=dosvm_fullscreen_vbe_begin(v); CHECK(acquired==1);
        CHECK(dosvga_bus.seq[8]==0x0A && dosvga_bus.si==index && !fs_sr_firmware);
        dosvm_fullscreen_vbe_end(v,acquired);
        CHECK(dosvga_bus.seq[8]==0x0A && dosvga_bus.si==index);
        g_current=&caller;
        CHECK(!dosvm_fullscreen_leave(key,false));
    }
    fs_native=false; fs_driver_id=0; fs_expected_owner=0; fs_vbe_passthrough=false; fs_vbe_available=false;
    t30_finish(key); fs_port_in=0; fs_port_out=0;
    puts("PASS fx-cxrevsr08 firmware: 4F01h sees SR08=06, exact guest lock/index restored on success, BIOS failure and transport failure; nested/sleeping pins, snapshot retained, non-S3/native/windowed untouched");
}
static unsigned sr08_rollback_case, sr08_restore_calls;
static uint32_t sr08_saved_pde;
static uint32_t sr08_expected_ptes[32];
static uint8_t sr08_blank_in(uint16_t port)
{
    uint8_t byte=dosvga_bus_in(port);
    return port==0x3C5 && dosvga_bus.si==1 ? byte|0x20 : byte;
}
static void sr08_entry_checkpoint(const char *step)
{
    /* dosvm_vga_sync may remap the windowed aperture before the physical
     * grant. These are the PTEs the transaction must give back. */
    if (!strcmp(step,"vga-load"))
        for (unsigned i=0;i<32;i++) as_lookup(&fs_expected_owner->as,0xA0000+i*PAGE_SIZE,&sr08_expected_ptes[i]);
    if (sr08_rollback_case==3 && !strcmp(step,"vga-load")) fs_port_in=sr08_blank_in;
    bool grant=!strcmp(step,"guest-grant"), watch=!strcmp(step,"watchdog-armed");
    if (grant) {
        CHECK(fs_sr_armed && dosvga_bus.seq[8]==0x00);
        dosvga_bus.seq[0x12]=0xA5; dosvga_bus.seq[0x31]=0x0C;
    }
    if ((sr08_rollback_case==5 && grant) || (sr08_rollback_case==8 && watch)) fullscreen_power=true;
    if (sr08_rollback_case==6 && grant) {
        uint32_t *pd=P2V(fs_expected_owner->as.pd_phys);
        sr08_saved_pde=pd[0]; pd[0]=0; /* map_aperture must refuse */
    }
}
static void sr08_entry_restore(void)
{
    CHECK(!fs_sr_armed && dosvga_bus.seq[8]==0x06);
    CHECK(dosvga_bus.seq[0x12]==0x3A && dosvga_bus.seq[0x31]==0x1C);
    CHECK(!fs_expected_owner->fullscreen && fs_expected_owner->fullscreen_hold && !fs_ports);
    if (sr08_rollback_case==6) {
        uint32_t *pd=P2V(fs_expected_owner->as.pd_phys);
        pd[0]=sr08_saved_pde;
    }
    sr08_restore_calls++;
}
static void test_sr08_rollback(void)
{
    window_fixtures();
    struct dosvm_key key; struct dosvm *v=t30_vm("S3 entry rollback",&key);
    static const char *const failed[]={"vm-park","vga-save","vga-load",0,"guest-grant",0,0,"watchdog-armed",0,"guest-grant"};
    fs_expected_owner=v; fs_driver_id="s3savage";
    fs_checkpoint_hook=sr08_entry_checkpoint; fs_end_hook=sr08_entry_restore;
    for (sr08_rollback_case=0;sr08_rollback_case<sizeof(failed)/sizeof(failed[0]);sr08_rollback_case++) {
        dosvga_bus_reset(6); dosvga_bus.s3_lock=true;
        dosvga_bus.misc=1; dosvga_bus.crtc[0x6B]=2;
        dosvga_bus.seq[8]=0x06; dosvga_bus.seq[0x12]=0x3A; dosvga_bus.seq[0x31]=0x1C;
        for (unsigned i=0;i<32;i++) as_lookup(&v->as,0xA0000+i*PAGE_SIZE,&sr08_expected_ptes[i]);
        fs_fail_checkpoint=failed[sr08_rollback_case]; sr08_restore_calls=0;
        fs_end_result=sr08_rollback_case==9 ? -EIO : 0;
        v->fullscreen_parked=true;
        int e=dosvm_fullscreen_enter(key);
        CHECK(e==(sr08_rollback_case==9 ? -EIO :
                  (sr08_rollback_case==5 || sr08_rollback_case==8) ? -EBUSY : DISPLAY_FULLSCREEN_WINDOWED));
        CHECK(sr08_restore_calls==(sr08_rollback_case>=2 ? 1u : 0u));
        CHECK(!fs_sr_armed && !fs_sr_firmware && !fs_display && !fullscreen_owner && !fullscreen_busy);
        CHECK(!v->fullscreen && !v->fullscreen_hold && !fs_ports && v->fullscreen_error==fs_end_result);
        for (unsigned i=0;i<32;i++) {
            uint32_t pte; as_lookup(&v->as,0xA0000+i*PAGE_SIZE,&pte);
            CHECK((pte&~0x60u)==(sr08_expected_ptes[i]&~0x60u));
        }
        fullscreen_power=false;
    }
    fs_fail_checkpoint=0; fs_checkpoint_hook=0; fs_end_hook=0; fs_end_result=0;
    dosvga_bus_reset(6); dosvga_bus.seq[8]=6;
    t30_enter(v,key); CHECK(!dosvm_fullscreen_leave(key,false)); /* retry still works */
    fs_expected_owner=0; fs_driver_id=0;
    t30_finish(key); fs_port_in=0; fs_port_out=0;
    puts("PASS fx-cxrevsr08 rollback: vm-park/vga-save/vga-load/readback/guest-grant/watchdog failures, grant/watchdog power inhibition and aperture failure; S3 state restored before provider, no owner/guard/PTE leak, retry works");
}
static void test_t30dosvga(void)
{
    test_t30_audit();
    test_t30_replay();
    test_t30_roundtrip();
    test_t30_planes();
    test_t30_paths();
    test_t30_background();
    test_t30_exceptions();
    test_t30_hold();
    test_t30_crtc_lock();
    test_t30_sr_guard();
    test_dosblack_panel();
    test_sr08_firmware();
    test_sr08_rollback();
    test_t30_service_dac();
    test_t30_park_timeout();
}
