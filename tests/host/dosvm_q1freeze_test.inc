/* Real PIT and trap paths, with a frozen calibrated clock. No game bytes.
 * SPDX-License-Identifier: GPL-2.0-only */
static uint32_t q1freeze_hot(struct dosvm *v,uint16_t port,bool write,uint32_t value)
{
    int e=99;
    CHECK(dosvm_io_hot(v,port,1,write,&value,&e) && !e);
    return value;
}
static void test_q1freeze(void)
{
    uint64_t rate=g_tsc_per_ms,tsc=fake_tsc;
    g_tsc_per_ms=1130000; fake_tsc=1ull<<42;
    struct dosvm *v=fx27_vm(false);
    dosvm_pit_init(v);
    /* Quake's plain latch/low/high sample. This cost assertion fails with
     * the old hot dispatch even without using the newly admitted commands. */
    q1freeze_hot(v,0x43,true,0);
    uint16_t saved=v->pit.channel[0].latch;
    unsigned long long frozen=fake_tsc_reads[0]+fake_tsc_reads[1];
    CHECK(q1freeze_hot(v,0x40,false,0)==(saved&255));
    CHECK(q1freeze_hot(v,0x40,false,0)==saved>>8);
    CHECK(fake_tsc_reads[0]+fake_tsc_reads[1]==frozen);
    CHECK(q1freeze_hot(v,0x43,false,0)==0xFF);
    CHECK(fake_tsc_reads[0]+fake_tsc_reads[1]==frozen);
    /* Every channel, access format, mode and BCD setting. The byte/status
     * oracle is the programmed 8254 value, independently of the hot reader. */
    for (unsigned ch=0;ch<3;ch++) for (unsigned access=1;access<=3;access++)
    for (unsigned mode=0;mode<6;mode++) for (unsigned bcd=0;bcd<2;bcd++) {
        uint8_t control=(ch<<6)|(access<<4)|(mode<<1)|bcd;
        device_out(v,0x43,control);
        uint16_t raw=access==1 ? 0x34 : access==2 ? 0x1200 : 0x1234;
        if (access!=2) device_out(v,0x40+ch,raw&255);
        if (access!=1) device_out(v,0x40+ch,raw>>8);
        struct dosvm_pit_channel *c=&v->pit.channel[ch];
        pit_gate(c,false); pit_gate(c,true);
        (void)pit_advance_channel(c,1); /* transfer, then freeze before counting */
        CHECK(c->reload==(bcd ? (access==1 ? 34u : access==2 ? 1200u : 1234u) : raw));
        /* Combined read-back: positive channel selection, status first.
         * Re-latching while either saved value is pending must not replace it. */
        q1freeze_hot(v,0x43,true,0xC0|(2u<<ch));
        uint8_t status=(c->out<<7)|(access<<4)|(mode<<1)|bcd;
        (void)pit_advance_channel(c,3);
        q1freeze_hot(v,0x43,true,0xC0|(2u<<ch));
        unsigned long long stamps=fake_tsc_reads[0]+fake_tsc_reads[1];
        CHECK(q1freeze_hot(v,0x40+ch,false,0)==status);
        CHECK(q1freeze_hot(v,0x40+ch,false,0)==(access==2 ? raw>>8 : raw&255));
        CHECK(fake_tsc_reads[0]+fake_tsc_reads[1]==stamps);
        if (access==3) {
            CHECK(c->latched && c->latch_phase==1);
            q1freeze_hot(v,0x43,true,ch<<6);
            stamps=fake_tsc_reads[0]+fake_tsc_reads[1];
            CHECK(q1freeze_hot(v,0x40+ch,false,0)==raw>>8);
        }
        CHECK(!c->status_latched && !c->latched);
        CHECK(fake_tsc_reads[0]+fake_tsc_reads[1]==stamps); /* no oscillator work */
        /* A live read still synchronizes and advances its independent phase. */
        stamps=fake_tsc_reads[0]+fake_tsc_reads[1];
        (void)q1freeze_hot(v,0x40+ch,false,0);
        CHECK(fake_tsc_reads[0]+fake_tsc_reads[1]>stamps);
    }
    /* Width errors, programming writes, invalid read-back and a replaced
     * authoritative handler stay outside the hot path without side effects. */
    int error=99; uint32_t value=0x34;
    struct dosvm_pit before=v->pit;
    CHECK(!dosvm_io_hot(v,0x43,2,true,&value,&error));
    CHECK(!dosvm_io_hot(v,0x43,1,true,&value,&error));
    value=0xC1; CHECK(!dosvm_io_hot(v,0x43,1,true,&value,&error));
    value=0; CHECK(!dosvm_io_hot(v,0x42,1,true,&value,&error));
    CHECK(!memcmp(&before,&v->pit,sizeof(before)) && error==99);
    unsigned hint=v->port_hint[0]; dosvm_port_handler handler=v->ports[hint].handler;
    v->ports[hint].handler=dosvm_audio_port;
    CHECK(!dosvm_io_hot(v,0x40,1,false,&value,&error));
    CHECK(!memcmp(&before,&v->pit,sizeof(before)));
    v->ports[hint].handler=handler;
    destroy(v,true); empty();
    /* At trap entry the post-IN boundary still synchronizes the oscillator
     * and routes a newly due IRQ to the ordinary tail, once. A saved latch
     * byte must survive that wall-time advance and handler delivery. */
    for (unsigned pm=0;pm<2;pm++) {
        v=fx27_vm(pm); dosvm_pit_init(v);
        const uint8_t code[]={0xEC,0x90};
        CHECK(!dosvm_write(v,fx27_linear(pm),code,sizeof(code)));
        cur.tf.eip=fx27_code(pm); cur.tf.edx=0x40; cur.tf.eax=0xABCD0000;
        q1freeze_hot(v,0x43,true,0);
        uint16_t latch=v->pit.channel[0].latch;
        unsigned fast=v->perf.fast_exits;
        CHECK(step_entry(v) && v->perf.fast_exits==fast+1);
        CHECK(cur.tf.eax==(0xABCD0000u|(latch&255)) && v->pit.channel[0].latch_phase==1);
        if (pm) v->dpmi.vec[8]=(struct dpmi_vec){.sel=(uint16_t)cur.tf.cs,.off=fx27_code(pm)+0x100};
        v->monitor.pic[0].imr=0xFE; v->monitor.pic[0].irr=0; v->pit.owed=0;
        fake_tsc+=g_tsc_per_ms*60u;
        cur.tf.eip=fx27_code(pm);
        unsigned delivered=v->monitor.stats.delivered[0];
        bool taken=step_entry(v);
        if (taken || left) fprintf(stderr,"q1freeze IRQ pm=%u fast=%u left=%u clocks=%llu edges=%llu owed=%llu irr=%02x isr=%02x vif=%u state=%u\n",
            pm,taken,left,(unsigned long long)v->pit.clocks,(unsigned long long)v->pit.edges,(unsigned long long)v->pit.owed,
            v->monitor.pic[0].irr,v->monitor.pic[0].isr,v->monitor.vif,v->info.state);
        CHECK(!taken && !left);
        CHECK((cur.tf.eax&255)==latch>>8 && !v->pit.channel[0].latched);
        CHECK(v->monitor.stats.delivered[0]==delivered+1);
        CHECK(v->perf.fast_exits==fast+1 && !v->fast_retired);
        destroy(v,true); empty();
    }
    g_tsc_per_ms=rate; fake_tsc=tsc;
    puts("fx-q1freeze PIT: all channels/modes/access/BCD; frozen count/status reads use zero clock stamps, live reads sync; duplicate latch and status priority preserved; IRQ due after fast IN delivered once; registry/programming refusals PASS");
}
