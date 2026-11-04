/* Independent port oracle, S3 RE046-B sections 2.5/2.6 (pp. 31, 36-38).
 * No cvga port/readback/restore functions implement this bus. Keep its
 * CLUT in physical eight-bit form, including the zero low bits in six-bit
 * mode. Undefined opposite-direction DAC data cycles are rejected. */
static struct {
    uint8_t seq[256],gc[256],crtc[256],attr[32],clut[256][3];
    uint8_t si,gi,ci,ai,misc,feature,enable,mask;
    uint8_t ri,wi,rc,wc,pending[3],bits;
    bool ac_data,reading;
} dosvga_bus;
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
        CHECK(dosvga_bus.reading);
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
    case 0x3C5: dosvga_bus.seq[dosvga_bus.si]=v; break;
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
    window_fixtures();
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
    fs_port_in=0; fs_port_out=0;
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
