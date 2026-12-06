/* SPDX-License-Identifier: GPL-2.0-only
 * fx-bciwc: the word-order qualification of the write-combining BCI path on
 * the production 2D owner (owner.c savage2d_bciwc_qualify, fifo_send_budget,
 * render3d_stream), with the frozen 2D model for the registers and a small
 * parser for the Mesa stream of the test: the write mask, the six-word
 * clear to an explicit destination (Linux v6.1.100 savage_state.c
 * savage_dispatch_clear), the WAIT and the event tag.
 *
 * The transport here delivers the words in order unless a case injects a
 * fault: the reordering bus that the store's own rules are proven against
 * is savage_bciwc_test.c. What is checked here is what the owner decides:
 * the mapping choice (PAT, MTRR, none, an unknown buffer line), pass, a
 * wrong pixel, a control that does not hold, a burst that never completes,
 * the forced-uncached switch, work in flight, and that client words take
 * the write-combining store only on a machine that passed, while the alias
 * is mapped. Model behaviour is the test's reading of upstream's command
 * formats, not a measurement of the chip. */
#include "savage2d_fixture.inc"

#define TARGET_BASE 0x00200000u
#define TARGET_BD 0x10200400u
static struct chip {
    uint32_t row[1024], packet[32];
    unsigned have, pending;
    bool wait;
    unsigned clears, masks, events, triangles, garbage, words, restores;
    uint32_t restored[4], mask;
    bool ignore_fills, hang;
    /* the transport */
    int method; unsigned line; int map_error;
    unsigned maps, unmaps, wc_calls, uc_calls, wc_words, uc_words, releases;
    bool mapped;
    /* injections into the write-combined path */
    bool swap;            /* the next WC call of four lines or more delivers its lines 0 and 3 exchanged */
    unsigned hang_call;   /* from this WC call on the engine never completes */
} chip;
static void bci_word(uint32_t v)
{
    chip.words++;
    if (chip.pending) {
        chip.packet[chip.have++]=v;
        if (chip.have<chip.pending) return;
        chip.pending=0;
        if (chip.packet[0]==0x960100d7u) { chip.masks++; chip.mask=chip.packet[1]; return; }
        if (chip.packet[0]==0x960400e2u) { chip.restores++; memcpy(chip.restored,chip.packet+1,sizeof(chip.restored)); return; }
        if ((chip.packet[0]&0xf8000000u)==0x80000000u) { chip.triangles++; return; }
        chip.clears++;
        if (chip.ignore_fills) return;
        const uint32_t *p=chip.packet;
        unsigned x=p[4]&0xfffu,y=(p[4]>>16)&0xfffu,w=p[5]&0xfffu,h=(p[5]>>16)&0xfffu;
        if (p[1]!=TARGET_BASE || p[2]!=TARGET_BD || y || h!=1 || x+w>1024u) { chip.garbage++; return; }
        for (unsigned i=0;i<w;i++) chip.row[x+i]=p[3];
        return;
    }
    if (v==0x960100d7u) { chip.packet[0]=v; chip.have=1; chip.pending=2; return; }
    if (v==0x4bcc8c00u) { chip.packet[0]=v; chip.have=1; chip.pending=6; return; }
    if (v==0x960400e2u) { chip.packet[0]=v; chip.have=1; chip.pending=5; return; }
    if (v==0x800300c8u) { chip.packet[0]=v; chip.have=1; chip.pending=22; return; }
    if (v==0xc0030000u) { chip.wait=true; return; }
    if ((v&0xffff0000u)==0x98000000u) {
        assert(chip.wait); chip.wait=false; chip.events++;
        if (!chip.hang) m.reg[SAVAGE_EVENT_STATUS/4]=v&0xffffu;
        return;
    }
    chip.garbage++;
}
static void chip_write(void *ctx,uint32_t offset,uint32_t value)
{
    if (m.ddx_reprogramming || offset<SAVAGE_BCI || offset>=SAVAGE_BCI+BCI_WC_WINDOW_BYTES) { model_write(ctx,offset,value); return; }
    chip.uc_words++; bci_word(value);
}
static void chip_bulk(void *ctx,const uint32_t *p,unsigned n)
{ (void)ctx; chip.uc_calls++; chip.uc_words+=n; for (unsigned i=0;i<n;i++) bci_word(p[i]); }
static int chip_map(void *ctx,bool on,unsigned *line)
{
    (void)ctx;
    if (!on) { chip.unmaps+=chip.mapped; chip.mapped=false; return 0; }
    chip.maps++;
    if (line) *line=chip.line;
    if (chip.map_error) return chip.map_error;
    chip.mapped=chip.method>0;
    return chip.method;
}
/* Round 2 (review F6): what map(on) took beyond the page tables goes back. */
static void chip_release(void *ctx) { (void)ctx; chip.releases++; chip.unmaps+=chip.mapped; chip.mapped=false; }
static unsigned chip_wc(void *ctx,const uint32_t *p,unsigned n)
{
    (void)ctx;
    assert(chip.mapped && chip.line && n<=DMA_PAGE_WORDS);
    chip.wc_calls++;
    const unsigned combined=n-n%chip.line;
    if (chip.hang_call && chip.wc_calls>=chip.hang_call && combined) { chip.hang=true; m.stuck=true; }
    if (chip.swap && n>=32) {
        chip.swap=false;
        /* Buffer lines 0 and 3 leave in the other order (the same position
         * inside a six-word command, 24 words apart with 8-word lines). */
        assert(chip.line==8);
        for (unsigned l=0;l<4;l++) { unsigned from=l==0 ? 3 : l==3 ? 0 : l; for (unsigned i=0;i<8;i++) bci_word(p[from*8+i]); }
        for (unsigned i=32;i<n;i++) bci_word(p[i]);
    } else for (unsigned i=0;i<n;i++) bci_word(p[i]);
    chip.wc_words+=combined; chip.uc_words+=n-combined;
    return combined;
}
static uint32_t row_read(void *ctx,uint32_t x) { assert(ctx==&chip && x<1024); return chip.row[x]; }
static struct savage2d *start(int method,unsigned line,bool cob)
{
    prepare(32);
    struct savage2d *s=&test_engine;
    memset(&chip,0,sizeof(chip)); chip.method=method; chip.line=line;
    memset(g_boot.options,0,sizeof(g_boot.options));
    s->io.write32=chip_write; s->io.write_bci=chip_bulk;
    s->bciwc.map=chip_map; s->bciwc.write=chip_wc; s->bciwc.release=chip_release;
    s->render3d_qualified=true;
    /* the shared 2D state the test must give back: the write mask and PBD/SBD (MM8128, MM8170-817C) */
    m.reg[0x8128/4]=0x00abcdefu;
    for (unsigned i=0;i<4;i++) m.reg[(0x8170+i*4)/4]=0x10100000u+i;
    if (cob) s->cob_entries=SAVAGE_COB_BYTES/4u;   /* faked-DMA pages of 1024 words */
    return s;
}
static const struct savage_bciwc_target target={TARGET_BASE,TARGET_BD,1024,row_read,&chip};
static void triangle(struct savage2d *s,unsigned *wc,unsigned *uc)
{
    uint32_t words[22]={0x800300c8u};
    unsigned done=0,wc0=chip.wc_words,uc0=chip.uc_words;
    assert(!savage2d_render3d_stream(s,words,22,&done) && done==22);
    *wc=chip.wc_words-wc0; *uc=chip.uc_words-uc0;
}
int main(void)
{
    unsigned wc,uc;
    /* Pass: both mappings, both buffer lines, with and without the COB. */
    for (unsigned v=0;v<4;v++) {
        const int method=v&1 ? BCI_WC_MTRR : BCI_WC_PAT; const unsigned line=v&2 ? 16 : 8;
        struct savage2d *s=start(method,line,v==1 || v==2);
        assert(!savage2d_bciwc_qualify(s,&target));
        assert(s->bciwc.state==1 && !strcmp(s->bciwc.reason,"pass") && s->bciwc.mapped && !s->bciwc.testing);
        assert(s->bciwc.method==method && s->bciwc.line_words==line);
        assert(s->bciwc.control_bursts==8 && s->bciwc.bursts==8*BCIWC_ROUNDS && !s->bciwc.mismatches);
        assert(s->bciwc.test_words==BCIWC_ROUNDS*6u*(4+12+20+44+84+170+171+255));
        assert(chip.maps==1 && !chip.unmaps && !chip.garbage && !chip.triangles && !chip.releases);
        assert(!s->bciwc.fault && s->bciwc.wc_total==chip.wc_words);
        /* the engine as the test found it: the jobs' give-back packet, once, after the last burst */
        assert(chip.restores==1 && chip.mask==0x00abcdefu);
        for (unsigned i=0;i<4;i++) assert(chip.restored[i]==0x10100000u+i);
        assert(chip.clears==(1+BCIWC_ROUNDS)*(4+12+20+44+84+170+171+255) && chip.events==8*(1+BCIWC_ROUNDS)+1);   /* + the give-back packet's */
        /* the control round combined nothing; the rounds after it did */
        assert(chip.wc_words && chip.wc_words==s->bciwc.wc_words && chip.wc_words<s->bciwc.test_words);
        assert(s->cpu_safe || !s->event_pending);
        /* decided for the boot */
        unsigned clears=chip.clears;
        assert(!savage2d_bciwc_qualify(s,&target) && chip.clears==clears && chip.maps==1);
        /* a client's triangle: its whole lines combined, its tail uncached */
        triangle(s,&wc,&uc);
        assert(wc==22-22%line && uc==22%line+2);   /* the tail and the fence's two words */
        /* a stop takes the alias with the registers: uncached until the next activation maps it again */
        bciwc_registers(s,false);
        assert(!s->bciwc.mapped && chip.unmaps==1 && s->bciwc.state==1);
        triangle(s,&wc,&uc); assert(!wc && uc==24);
        bciwc_registers(s,true);
        assert(s->bciwc.mapped && chip.maps==2);
        triangle(s,&wc,&uc); assert(wc==22-22%line);
        /* an activation that finds another mapping than the qualified one leaves the path uncached */
        bciwc_registers(s,false); chip.method=method==BCI_WC_PAT ? BCI_WC_MTRR : BCI_WC_PAT;
        bciwc_registers(s,true); assert(!s->bciwc.mapped && !chip.mapped);
        triangle(s,&wc,&uc); assert(!wc);
        finish();
    }
    /* A row narrower than the largest bursts: the sizes that fit. */
    {
        struct savage2d *s=start(BCI_WC_PAT,8,false);
        struct savage_bciwc_target narrow=target; narrow.width=96;
        assert(!savage2d_bciwc_qualify(s,&narrow) && s->bciwc.state==1);
        assert(s->bciwc.control_bursts==6 && s->bciwc.bursts==6*BCIWC_ROUNDS);   /* 4 12 20 44 84 96 */
        finish();
    }
    /* No write-combining mapping on this machine, a failed mapping, an
     * unknown buffer line (mapped anyway: the owner's own refusal; and,
     * round 2, review F6, the mapping's refusal before it maps anything). */
    for (unsigned v=0;v<4;v++) {
        struct savage2d *s=start(v==2 ? BCI_WC_PAT : BCI_WC_NONE,v>=2 ? 0 : 8,false);
        if (v==1) chip.map_error=-ENOMEM;
        assert(!savage2d_bciwc_qualify(s,&target));
        assert(s->bciwc.state==-1 && !s->bciwc.mapped && !chip.mapped && !chip.clears && !chip.wc_calls);
        assert(!strcmp(s->bciwc.reason,v==0 ? "no_wc_mapping" : v==1 ? "map_failed" : "wc_line"));
        assert(chip.unmaps==(v==2 ? 1u : 0u) && chip.maps==1 && chip.releases==1);
        triangle(s,&wc,&uc); assert(!wc && uc==24 && !chip.wc_calls);
        finish();
    }
    /* The boot switch: bciwc=0 forces the uncached path, before any mapping. */
    {
        struct savage2d *s=start(BCI_WC_PAT,8,false);
        strcpy(g_boot.options,"3d=probe bciwc=0");
        assert(savage2d_bciwc_switch()==-1);
        assert(!savage2d_bciwc_qualify(s,&target) && s->bciwc.state==-1 && !strcmp(s->bciwc.reason,"switch_off"));
        assert(!chip.maps && !chip.clears && chip.releases==1);
        triangle(s,&wc,&uc); assert(!wc && !chip.wc_calls);
        strcpy(g_boot.options,"bciwc=1"); assert(savage2d_bciwc_switch()==1);
        strcpy(g_boot.options,"xbciwc=0 bciwc=01 bciwc="); assert(!savage2d_bciwc_switch());
        memset(g_boot.options,0,sizeof(g_boot.options));
        finish();
    }
    /* No transport at all (a host engine, a build without the alias). */
    {
        struct savage2d *s=start(BCI_WC_PAT,8,false);
        s->bciwc.map=0;
        assert(!savage2d_bciwc_qualify(s,&target) && s->bciwc.state==-1 && !strcmp(s->bciwc.reason,"no_transport"));
        finish();
    }
    /* A wrong pixel: two buffer lines of the first write-combined burst that
     * spans four lines reach the chip exchanged. Stopped at that burst,
     * the alias revoked, uncached for the boot. */
    {
        struct savage2d *s=start(BCI_WC_PAT,8,false);
        /* round 1: the 24 words of the first burst are three lines; the second burst (72 words) has the first call of four */
        chip.swap=true;
        assert(!savage2d_bciwc_qualify(s,&target));
        assert(s->bciwc.state==-1 && !strcmp(s->bciwc.reason,"word_order"));
        assert(s->bciwc.mismatches && s->bciwc.bursts==2 && s->bciwc.control_bursts==8);
        assert(!s->bciwc.mapped && chip.unmaps==1 && !chip.garbage && chip.releases==1);
        assert(s->active && !s->quarantined);                 /* the engine is fine: only the path is refused */
        assert(chip.restores==1 && chip.mask==0x00abcdefu && chip.restored[3]==0x10100003u);   /* and has its state back */
        unsigned calls=chip.wc_calls;
        triangle(s,&wc,&uc); assert(!wc && uc==24 && chip.wc_calls==calls);
        assert(!savage2d_bciwc_qualify(s,&target) && chip.wc_calls==calls);   /* not tested again this boot */
        finish();
    }
    /* The control round does not hold on this chip (the fills do not reach
     * the row): refused before any word is combined. */
    {
        struct savage2d *s=start(BCI_WC_PAT,8,false);
        chip.ignore_fills=true;
        assert(!savage2d_bciwc_qualify(s,&target));
        assert(s->bciwc.state==-1 && !strcmp(s->bciwc.reason,"control") && s->bciwc.control_bursts==1 && !s->bciwc.bursts);
        assert(!chip.wc_words && chip.unmaps==1 && s->active && !s->quarantined && chip.releases==1);
        finish();
    }
    /* A write-combined burst that never completes: the stream's hang path
     * contains it, the error is the caller's to act on, the path is off. */
    {
        struct savage2d *s=start(BCI_WC_PAT,8,false);
        m.clear_on_reset=true;
        chip.hang_call=2;                                     /* the first burst's 24 words */
        int e=savage2d_bciwc_qualify(s,&target);
        assert(e && e!=-EBUSY);
        assert(s->bciwc.state==-1 && !strcmp(s->bciwc.reason,"timeout") && !s->bciwc.mapped && chip.unmaps==1);
        assert(s->render3d_hang && s->render3d_fault && !s->event_pending && chip.releases==1);
        assert(!s->bciwc.fault);   /* the qualification's own hang is not a runtime containment */
        finish();
    }
    /* The same in the control round is not the write-combining path's doing. */
    {
        struct savage2d *s=start(BCI_WC_PAT,8,false);
        m.clear_on_reset=true; chip.hang=true; m.stuck=true;
        int e=savage2d_bciwc_qualify(s,&target);
        assert(e && s->bciwc.state==-1 && !strcmp(s->bciwc.reason,"control_engine") && !chip.wc_words);
        assert(chip.releases==1 && !s->bciwc.fault);
        finish();
    }
    /* Round 2 (review F3): a hang on a qualified machine during play. The
     * stream's hang path switches the feed to the uncached path before the
     * reset (alias revoked, state -1, fault named for the 3D owner's
     * attempt); the device pair is not reprogrammed from the hang path. */
    {
        struct savage2d *s=start(BCI_WC_PAT,8,false);
        m.clear_on_reset=true;
        assert(!savage2d_bciwc_qualify(s,&target) && s->bciwc.state==1 && s->bciwc.wc_total);
        triangle(s,&wc,&uc); assert(wc==16);
        chip.hang_call=chip.wc_calls+1;                        /* the next client burst never completes */
        uint32_t words[22]={0x800300c8u}; unsigned done=0;
        assert(savage2d_render3d_stream(s,words,22,&done));
        assert(s->bciwc.state==-1 && !strcmp(s->bciwc.reason,"runtime_hang") && !strcmp(s->bciwc.fault,"runtime_hang"));
        assert(!s->bciwc.mapped && !chip.mapped && chip.unmaps==1 && !chip.releases);
        assert(s->render3d_hang && s->quarantined);
        bciwc_registers(s,true); assert(!s->bciwc.mapped && chip.maps==1);   /* never mapped again this boot */
        finish();
    }
    /* ... and an engine fault outside a 3D stream (a 2D wait that timed
     * out): the same containment, reason runtime_fault. */
    {
        struct savage2d *s=start(BCI_WC_MTRR,16,false);
        assert(!savage2d_bciwc_qualify(s,&target) && s->bciwc.state==1);
        (void)fail(s,"test_timeout");
        assert(s->bciwc.state==-1 && !strcmp(s->bciwc.fault,"runtime_fault") && !s->bciwc.mapped && !chip.releases);
        finish();
    }
    /* A fault on a machine that never qualified, or before any word was
     * combined, changes nothing about the path. */
    {
        struct savage2d *s=start(BCI_WC_NONE,8,false);
        assert(!savage2d_bciwc_qualify(s,&target) && s->bciwc.state==-1);
        (void)fail(s,"test_timeout");
        assert(!s->bciwc.fault && !strcmp(s->bciwc.reason,"no_wc_mapping"));
        finish();
        s=start(BCI_WC_PAT,8,false);
        s->bciwc.state=1; s->bciwc.mapped=true; chip.mapped=true;   /* qualified, but no word combined yet */
        (void)fail(s,"test_timeout");
        assert(!s->bciwc.fault && s->bciwc.state==1);
        finish();
    }
    /* Work in flight: nothing decided, nothing mapped; refused shapes. */
    {
        struct savage2d *s=start(BCI_WC_PAT,8,false);
        s->event_pending=true;
        assert(savage2d_bciwc_qualify(s,&target)==-EBUSY && !s->bciwc.state && !chip.maps);
        s->event_pending=false; s->render3d_qualified=false;
        assert(savage2d_bciwc_qualify(s,&target)==-EOPNOTSUPP && !s->bciwc.state && !chip.maps);
        s->render3d_qualified=true;
        struct savage_bciwc_target bad=target; bad.width=8;
        assert(savage2d_bciwc_qualify(s,&bad)==-EINVAL);
        bad=target; bad.bd=0x10100400u; assert(savage2d_bciwc_qualify(s,&bad)==-EINVAL);
        bad=target; bad.read=0; assert(savage2d_bciwc_qualify(s,&bad)==-EINVAL && !chip.maps);
        assert(!savage2d_bciwc_qualify(s,&target) && s->bciwc.state==1);
        finish();
    }
    if (failures) { printf("fx-bciwc owner: %u fixture checks failed\n",failures); return 1; }
    puts("fx-bciwc Savage owner: PAT/MTRR/none/unknown-line mapping, pass (8- and 16-word lines, COB pages), wrong pixel, "
         "failing control, hung burst, bciwc=0, busy; client words combined only after a pass and while mapped; "
         "round 2: device pair released on every refusal, runtime hang/fault contained PASS");
    return 0;
}
