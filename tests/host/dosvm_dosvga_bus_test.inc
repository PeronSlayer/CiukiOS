/* Independent port oracle, S3 RE046-B sections 2.5/2.6 (pp. 31, 36-38).
 * No cvga port/readback/restore functions implement this bus. Keep its
 * CLUT in physical eight-bit form, including the zero low bits in six-bit
 * mode. Undefined opposite-direction DAC data cycles are rejected. */
static struct {
    uint8_t seq[256],gc[256],crtc[256],attr[32],clut[256][3];
    uint8_t si,gi,ci,ai,misc,feature,enable,mask;
    uint8_t ri,wi,rc,wc,pending[3],bits;
    bool ac_data,reading;
    bool s3_lock; /* fx-dosblack: SR09h+ writes need SR08h=06h (S3 RE046-B), off by default */
} dosvga_bus;
static unsigned dosvga_bus_dac_reads; /* fx-t30-dosvga: 3C9h reads (768 per full DAC capture) */
static uint8_t dosvga_bus_in(uint16_t p)
{
    switch (p) {
    case 0x3C0: return dosvga_bus.ai; /* reads never toggle AFF */
    case 0x3C1: return dosvga_bus.attr[dosvga_bus.ai&31];
    case 0x3C3: return dosvga_bus.enable;
    case 0x3C4: return dosvga_bus.si;
    case 0x3C5: return dosvga_bus.seq[dosvga_bus.si];
    case 0x3C6: return dosvga_bus.mask;
    case 0x3C7: return dosvga_bus.reading ? 3 : 0;
    case 0x3C8: return dosvga_bus.wi;
    case 0x3C9: {
        CHECK(dosvga_bus.reading); dosvga_bus_dac_reads++;
        uint8_t v=dosvga_bus.clut[dosvga_bus.ri][dosvga_bus.rc];
        if (++dosvga_bus.rc==3) { dosvga_bus.rc=0; dosvga_bus.ri++; }
        return dosvga_bus.bits==8 ? v : v>>2;
    }
    case 0x3CA: return dosvga_bus.feature;
    case 0x3CC: return dosvga_bus.misc;
    case 0x3CE: return dosvga_bus.gi;
    case 0x3CF: return dosvga_bus.gc[dosvga_bus.gi];
    case 0x3B4: case 0x3D4: return dosvga_bus.ci;
    case 0x3B5: case 0x3D5: return dosvga_bus.crtc[dosvga_bus.ci];
    case 0x3BA: case 0x3DA: dosvga_bus.ac_data=false; return 0;
    default: return 0xFF;
    }
}
static void dosvga_bus_out(uint16_t p,uint8_t v)
{
    switch (p) {
    case 0x3C0:
        if (dosvga_bus.ac_data) dosvga_bus.attr[dosvga_bus.ai&31]=v;
        else dosvga_bus.ai=v&63;
        dosvga_bus.ac_data=!dosvga_bus.ac_data;
        break;
    case 0x3C2: dosvga_bus.misc=v; break;
    case 0x3C3: dosvga_bus.enable=v; break;
    case 0x3C4: dosvga_bus.si=v; break;
    case 0x3C5:
        if (dosvga_bus.s3_lock && dosvga_bus.si>8 && dosvga_bus.seq[8]!=6) break;
        dosvga_bus.seq[dosvga_bus.si]=v; break;
    case 0x3C6: dosvga_bus.mask=v; break;
    case 0x3C7: dosvga_bus.ri=v; dosvga_bus.rc=0; dosvga_bus.reading=true; break;
    case 0x3C8: dosvga_bus.wi=v; dosvga_bus.wc=0; dosvga_bus.reading=false; break;
    case 0x3C9:
        CHECK(!dosvga_bus.reading);
        dosvga_bus.pending[dosvga_bus.wc]=dosvga_bus.bits==8 ? v : (v&63)<<2;
        if (++dosvga_bus.wc==3) {
            for (unsigned k=0;k<3;k++) dosvga_bus.clut[dosvga_bus.wi][k]=dosvga_bus.pending[k];
            dosvga_bus.wc=0; dosvga_bus.wi++;
        }
        break;
    case 0x3CE: dosvga_bus.gi=v; break;
    case 0x3CF: dosvga_bus.gc[dosvga_bus.gi]=v; break;
    case 0x3B4: case 0x3D4: dosvga_bus.ci=v; break;
    case 0x3B5: case 0x3D5:
        if (dosvga_bus.ci>7 || !(dosvga_bus.crtc[0x11]&0x80)) dosvga_bus.crtc[dosvga_bus.ci]=v;
        else if (dosvga_bus.ci==7) dosvga_bus.crtc[7]=(dosvga_bus.crtc[7]&~0x10)|(v&0x10);
        break;
    case 0x3BA: case 0x3DA: dosvga_bus.feature=v; break;
    default: break;
    }
}
static void dosvga_bus_reset(unsigned bits)
{
    memset(&dosvga_bus,0,sizeof(dosvga_bus)); dosvga_bus.bits=bits;
    fs_port_in=dosvga_bus_in; fs_port_out=dosvga_bus_out;
}
static uint8_t dosvga_bus_color(uint8_t c,bool native)
{
    /* The native provider's eight-bit conversion preserves full intensity;
     * the VGA DAC's six-bit mode stores the value in its high six bits. */
    return dosvga_bus.bits==8 && native ? (c<<2)|(c>>4) : c<<2;
}
static void dosvga_bus_palette(const cvga_state *v,bool native)
{
    for (unsigned i=0;i<256;i++) for (unsigned k=0;k<3;k++)
        CHECK(dosvga_bus.clut[i][k]==dosvga_bus_color(v->dac[i][k],native));
}
static void dosvga_bus_cursor(const cvga_state *v)
{
    CHECK(dosvga_bus.ai==v->attr_index && dosvga_bus.ac_data==v->attr_data_phase);
    CHECK(dosvga_bus.si==v->seq_index && dosvga_bus.gi==v->gc_index && dosvga_bus.ci==v->crtc_index);
    CHECK(dosvga_bus.reading==!!v->dac_read_mode && dosvga_bus.wi==v->dac_write_index);
    CHECK((dosvga_bus.reading ? dosvga_bus.ri : dosvga_bus.wi)==v->dac_index);
    CHECK((dosvga_bus.reading ? dosvga_bus.rc : dosvga_bus.wc)==v->dac_component);
    if (!dosvga_bus.reading) for (unsigned k=0;k<v->dac_component;k++)
        CHECK(dosvga_bus.pending[k]==(v->dac_pending[k]<<2));
}
static void test_dosvga_bus(void)
{
    /* fx-t30-dosvga: the exact shadow cursors belong to the filtered
     * profile (a native provider's lease); the direct profile's round trip
     * is dosvm_t30dosvga_test.inc. */
    window_fixtures(); fs_native=true;
    struct ciuki_dosvm_command w; CHECK(!create_window(0,"VGA independent bus",&w));
    struct dosvm_key key={w.id,w.generation}; struct dosvm *v=dosvm_lookup(key);
    CHECK(dosvm_input_focus(key,true)); int10(v,0x13,0,0,0);
    for (unsigned phase=0;phase<2;phase++) for (unsigned read=0;read<2;read++)
    for (unsigned component=0;component<3;component++) for (unsigned wrap=0;wrap<2;wrap++) {
        dosvga_bus_reset(6); v->fullscreen_parked=true;
        CHECK(!dosvm_fullscreen_enter(key));
        dosvga_bus_palette(&v->vga,false);
        port_out(v,0x3C4,1,2); port_out(v,0x3CE,1,4); port_out(v,0x3D4,1,13);
        (void)port_in(v,0x3DA,1); port_out(v,0x3C0,1,0x32);
        if (!phase) (void)port_in(v,0x3DA,1);
        unsigned index=wrap ? 255 : 37;
        port_out(v,0x3C8,1,73);
        port_out(v,read ? 0x3C7 : 0x3C8,1,index);
        for (unsigned k=0;k<component;k++) {
            if (read) CHECK(port_in(v,0x3C9,1)==v->vga.dac[index][k]);
            else port_out(v,0x3C9,1,18+9*k);
        }
        dosvga_bus_cursor(&v->vga); dosvga_bus_palette(&v->vga,false);
        fs_saved=v->vga;
        /* Leave performs real hardware readback and cursor replay. A fresh
         * bus then forces the next real entry to restore every register. */
        CHECK(!dosvm_fullscreen_leave(key,false));
        dosvga_cursor_equal(&v->vga,&fs_saved);
        dosvga_bus_cursor(&v->vga); dosvga_bus_palette(&v->vga,false);
        dosvga_bus_reset(6); v->fullscreen_parked=true;
        CHECK(!dosvm_fullscreen_enter(key));
        dosvga_bus_cursor(&fs_saved); dosvga_bus_palette(&fs_saved,false);
        port_out(v,0x3C0,1,0x13);
        CHECK(phase ? dosvga_bus.attr[18]==0x13 : dosvga_bus.ai==0x13);
        port_out(v,0x3C5,1,7); port_out(v,0x3CF,1,2); port_out(v,0x3D5,1,0x59);
        CHECK(dosvga_bus.seq[2]==7 && dosvga_bus.gc[4]==2 && dosvga_bus.crtc[13]==0x59);
        for (unsigned k=component;k<3;k++) {
            if (read) CHECK(port_in(v,0x3C9,1)==fs_saved.dac[index][k]);
            else port_out(v,0x3C9,1,53-k);
        }
        CHECK(v->vga.dac_index==(uint8_t)(index+1) && !v->vga.dac_component);
        dosvga_bus_cursor(&v->vga); dosvga_bus_palette(&v->vga,false);
        CHECK(!dosvm_fullscreen_leave(key,false));
    }
    fs_port_in=0; fs_port_out=0; fs_native=false;
    w=command_for(key.id,key.generation); CHECK(!finish_test_vm(&w,sizeof(w))); empty();
    bool available=fs_vbe_available; fs_vbe_available=true;
    for (unsigned bits=6;bits<=8;bits+=2) for (unsigned component=0;component<3;component++) {
        dosvga_bus_reset(bits); fs_dac_bits=bits;
        v=dosvga_native_vm(true); key=dosvm_key(v);
        dosvga_bus_palette(&v->vga,true);
        port_out(v,0x3C8,1,255);
        for (unsigned k=0;k<component;k++) port_out(v,0x3C9,1,18+9*k);
        dosvga_bus_palette(&v->vga,true); /* no CLUT commit before blue */
        CHECK(!dosvm_fullscreen_leave(key,false));
        dosvga_bus_reset(bits); v->fullscreen_parked=true;
        CHECK(!dosvm_fullscreen_enter(key)); dosvga_bus_palette(&v->vga,true);
        /* The first fast write must replay any pending prefix after the
         * provider's complete palette upload reset the hardware cursor. */
        for (unsigned k=component;k<3;k++) port_out(v,0x3C9,1,53-k);
        for (unsigned k=0;k<3;k++) {
            unsigned c=k<component ? 18+9*k : 53-k;
            CHECK(dosvga_bus.clut[255][k]==dosvga_bus_color(c,true));
        }
        CHECK(!dosvga_bus.wi && !dosvga_bus.wc);
        dosvga_bus_palette(&v->vga,true);
        CHECK(!dosvm_fullscreen_leave(key,false)); destroy(v,true); empty();
        fs_expected_owner=0;
    }
    fs_port_in=0; fs_port_out=0; fs_dac_bits=8; fs_vbe_available=available;
    puts("PASS fx-dosvga independent S3 bus: 24 VGA fullscreen capture/restore lifecycles, both AC phases, DAC read/write components and wrap, indexed interruption");
    puts("PASS fx-dosvga independent S3 bus: six native VBE lifecycles, six/eight-bit physical CLUTs, pending RGB commit and replay after provider reset");
}
/* fx-claude-dosperf: the sequencer and graphics controller DATA ports are
 * the VGA full-screen owner's direct ports while its shadow index selects
 * a standard register (DOOM's OUT DX,AL to 3C5h per column). The index
 * ports stay trapped, so an S3 extension index re-traps the data port and
 * its data never reaches the adapter (Codex review P1: the native restore
 * list does not cover SR09h/SR0Dh/SR14h), and the shadow index is retained
 * across every display-loss path (review P1: extension state). The guest's
 * own direct data cycles leave no trace in the shadow: every capture reads
 * the standard registers back (Microsoft Q75008). */
static void dosvga_owner_out(struct dosvm *v,uint16_t port,unsigned width,uint32_t value)
{
    /* The owner's own cycle: its task is current, so the data port's
     * permission follows the index at once. */
    g_current=v->task; port_out(v,port,width,value); g_current=&caller;
}
static bool dosvga_denied_port(unsigned p) { return (fs_bitmap[p/8]&(1u<<(p%8)))!=0; }
static unsigned dosvga_slow_bytes;
static uint8_t dosvga_slow_read(void *arg,unsigned a) /* fx-22 deadline fixture: 10 us a byte */
{ if (!(++dosvga_slow_bytes%100)) g_ticks++; return card_read(arg,a); }
static void test_dosvga_direct(void)
{
    /* fx-t30-dosvga: the filtered profile of a native provider's lease. */
    window_fixtures(); fs_native=true;
    struct ciuki_dosvm_command w; CHECK(!create_window(0,"VGA direct data ports",&w));
    struct dosvm_key key={w.id,w.generation}; struct dosvm *v=dosvm_lookup(key);
    CHECK(dosvm_input_focus(key,true)); int10(v,0x13,0,0,0);
    dosvga_bus_reset(6); v->fullscreen_parked=true;
    CHECK(!dosvm_fullscreen_enter(key));
    dosvm_fullscreen_switch(v->task); CHECK(fs_ports);
    for (unsigned p=0x3B0;p<0x3E0;p++) CHECK(dosvga_denied_port(p)==!arch_vga_direct_port(p));
    uint8_t sr4=dosvga_bus.seq[4];
    /* DOOM: one trapped index cycle, then the guest's own data cycles. */
    dosvga_owner_out(v,0x3C4,1,2); CHECK(dosvga_bus.si==2 && v->vga.seq_index==2 && !dosvga_denied_port(0x3C5));
    dosvga_bus_out(0x3C5,0x0F);
    dosvga_owner_out(v,0x3CE,1,8); CHECK(dosvga_bus.gi==8 && !dosvga_denied_port(0x3CF));
    dosvga_bus_out(0x3CF,0x3C);
    /* An extension index (SR08h unlock, GR 20h) is kept in the shadow, not
     * written to the adapter, and the data port exits again at once; its
     * data (06h: the S3 unlock value) is ignored. The read-only aliases
     * stay open. Duke's OUT DX,AX to 3C4h traps and keeps the same rule. */
    dosvga_owner_out(v,0x3C4,1,8);
    CHECK(v->vga.seq_index==8 && dosvga_bus.si==2 && dosvga_denied_port(0x3C5) && !dosvga_denied_port(0x3CF));
    dosvga_owner_out(v,0x3C5,1,0x06);
    CHECK(!dosvga_bus.seq[8] && dosvga_bus.seq[2]==0x0F && port_in(v,0x3C4,1)==8);
    dosvga_owner_out(v,0x3CE,2,0x5520);
    CHECK(v->vga.gc_index==0x20 && dosvga_bus.gi==8 && !dosvga_bus.gc[0x20] && dosvga_denied_port(0x3CF));
    uint8_t sr0=dosvga_bus.seq[0];
    dosvga_owner_out(v,0x3C4,2,0x0D10); /* extension 10h: no alias of SR00h, no data */
    CHECK(v->vga.seq_index==0x10 && dosvga_bus.si==2 && !dosvga_bus.seq[0x10] && dosvga_bus.seq[0]==sr0 && dosvga_denied_port(0x3C5));
    CHECK(!dosvga_denied_port(0x3CA) && !dosvga_denied_port(0x3CC));
    /* A full-screen BIOS service (AH=0Fh, read-only) transfers through
     * the model: the direct data, the shadow indexes and the data-port
     * permissions survive it. */
    int10(v,0x0F00,0,0,0); dosvm_fullscreen_switch(v->task);
    CHECK(dosvga_bus.seq[2]==0x0F && dosvga_bus.gc[8]==0x3C && v->vga.seq[2]==0x0F && v->vga.gc[8]==0x3C);
    CHECK(v->vga.seq_index==0x10 && v->vga.gc_index==0x20 && dosvga_denied_port(0x3C5) && dosvga_denied_port(0x3CF));
    CHECK(!dosvga_bus.seq[8] && !dosvga_bus.seq[0x10] && !dosvga_bus.gc[0x20]);
    /* Return (the data ports exit again before the display worker
     * captures), re-entry on a fresh adapter: the direct data and the
     * extension index selection are retained, the data ports stay closed
     * until a standard index reopens them. */
    CHECK(!dosvm_fullscreen_leave(key,false)); dosvga_denied();
    CHECK(v->vga.seq_index==0x10 && v->vga.gc_index==0x20 && v->vga.seq[2]==0x0F && v->vga.gc[8]==0x3C);
    dosvga_bus_reset(6); v->fullscreen_parked=true;
    CHECK(!dosvm_fullscreen_enter(key)); dosvm_fullscreen_switch(v->task);
    CHECK(dosvga_bus.seq[2]==0x0F && dosvga_bus.gc[8]==0x3C && !dosvga_bus.seq[8] && !dosvga_bus.seq[0x10] && !dosvga_bus.gc[0x20]);
    CHECK(v->vga.seq_index==0x10 && v->vga.gc_index==0x20 && dosvga_denied_port(0x3C5) && dosvga_denied_port(0x3CF));
    dosvga_owner_out(v,0x3C5,1,0x33); dosvga_owner_out(v,0x3CF,1,0x44);
    CHECK(!dosvga_bus.seq[0x10] && !dosvga_bus.gc[0x20] && dosvga_bus.seq[2]==0x0F && dosvga_bus.gc[8]==0x3C);
    dosvga_owner_out(v,0x3C4,1,4); dosvga_owner_out(v,0x3CE,1,5);
    CHECK(dosvga_bus.si==4 && dosvga_bus.gi==5 && !dosvga_denied_port(0x3C5) && !dosvga_denied_port(0x3CF));
    /* Direct data writes before each display-loss path are captured:
     * stop, power preparation and a partial (timed-out) capture, whose
     * registers are read before the planes. */
    dosvga_bus_out(0x3C5,sr4^1); dosvga_bus_out(0x3CF,0x12);
    dosvm_fullscreen_stopping(v); dosvga_denied();
    CHECK(!dosvm_fullscreen_leave(key,false));
    CHECK(v->vga.seq[4]==(uint8_t)(sr4^1) && v->vga.gc[5]==0x12 && v->vga.seq_index==4 && v->vga.gc_index==5);
    dosvga_bus_reset(6); v->fullscreen_parked=true;
    CHECK(!dosvm_fullscreen_enter(key)); dosvm_fullscreen_switch(v->task);
    CHECK(dosvga_bus.seq[4]==(uint8_t)(sr4^1) && dosvga_bus.gc[5]==0x12 && !dosvga_denied_port(0x3C5));
    dosvga_bus_out(0x3C5,sr4); dosvga_bus_out(0x3CF,0x21);
    CHECK(!dosvm_fullscreen_prepare_power() && !fullscreen_owner && !v->fullscreen);
    CHECK(v->vga.seq[4]==sr4 && v->vga.gc[5]==0x21);
    dosvm_fullscreen_finish_power();
    dosvga_bus_reset(6); v->fullscreen_parked=true;
    CHECK(!dosvm_fullscreen_enter(key)); dosvm_fullscreen_switch(v->task);
    CHECK(dosvga_bus.seq[4]==sr4 && dosvga_bus.gc[5]==0x21);
    /* Partial (timed-out) capture on the stateful card bus (the slow
     * aperture fixture lives there): the registers are read first. */
    fs_port_in=0; fs_port_out=0; hardware=card_bus; vga_hardware_load(&v->vga,&hardware);
    dosvga_owner_out(v,0x3C4,1,2); cvga_write_port(&fs_card,0x3C5,0x05);
    CHECK(fs_card.seq[2]==0x05 && v->vga.seq[2]!=0x05);
    {
        /* fx-22 deadline fixture: every aperture page dirty, 10 us a byte. */
        uint32_t *pd=P2V(v->as.pd_phys),*pt=P2V(pd[0]&~0xFFFu);
        for (unsigned i=0xA0;i<0xC0;i++) pt[i]|=0x40u;
        hardware.read=dosvga_slow_read; dosvga_slow_bytes=0; fs_recovery_ms=160;
    }
    CHECK(!dosvm_fullscreen_leave(key,false));
    hardware=card_bus; fs_recovery_ms=0;
    CHECK(v->fullscreen_suspended && v->fullscreen_error==-ETIMEDOUT);
    CHECK(v->vga.seq[2]==0x05 && v->vga.seq_index==2);
    v->fullscreen_suspended=false; v->fullscreen_error=0;
    w=command_for(key.id,key.generation); CHECK(!finish_test_vm(&w,sizeof(w))); empty();
    fs_native=false;
    puts("PASS fx-claude-dosperf: direct sequencer/GC data ports, extension index re-traps and filters, shadow index and direct data kept across service transfer, return, stop, power and partial capture");
}
