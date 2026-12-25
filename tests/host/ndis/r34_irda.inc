/* Genuine IrLAP wire bytes through the production medium-10 miniport,
 * descriptor validation, packet OOB and functional admission. GPL-2.0-only */
static void r34_irda_indicate(const uint8_t *frame,unsigned bytes)
{
    uint32_t data=ndis_nt_pool(&r,0,bytes,1),mdl=ndis_nt_mdl(&r,data,bytes),packet=ndis_mp_packet_alloc(&mp,0,16);
    assert(data && mdl && packet && wr(0,data,frame,bytes));
    struct ndis_packet32 p={.head=mdl,.tail=mdl,.oob=72,.packet_flags=0xc0,.status=NDIS_RESOURCES};
    assert(wr(0,packet,&p,sizeof(p)) && ndis_mp_receive(&mp,&packet,1));
    assert(ndis_mp_packet_free(&mp,packet) && ndis_nt_free_mdl(&r,mdl) && ndis_nt_free(&r,data));
}
static void r34_irda_complete(struct ndis_irda *lap)
{
    uint32_t token=lap->tx_token;assert(token);tick();
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) if(mp.tx[i].live && mp.tx[i].token==token) {
        assert(ndis_mp_send_complete(&mp,mp.tx[i].packet,NDIS_SUCCESS));tick();
        ndis_irda_tx_done(lap,token,0);assert(!lap->tx_token);return;
    }
    assert(!"missing IrDA send");
}
static void r34_irda_connected(struct ndis_irda *lap)
{
    lap->miniport=&mp;
    /* A real SNRM with every QoS parameter, peer 87654321 -> 13572468,
     * proposed connection address 22, common rates 9600/115200/4M. */
    uint8_t snrm[]={0xff,0x93,0x21,0x43,0x65,0x87,0x68,0x24,0x57,0x13,0x22,
        1,2,0x22,1,0x82,1,1,0x83,1,63,0x84,1,127,0x85,1,255,0x86,1,255,8,1,1};
    uint32_t ignored;uint64_t time=now/10;
    r34_irda_indicate(snrm,sizeof(snrm));assert(ndis_irda_poll(lap,&channel,0,time,0)==1);
    assert(lap->state==IRDA_UA_TX && lap->speed==4000000 && lap->tx_max==2048 && mp.link_speed==9600);
    assert(lap->scratch[20]==0x84 && lap->scratch[22]==1); /* Advertise one copied RX frame. */
    r34_irda_complete(lap);assert(mp.link_speed==9600);
    assert(!ndis_irda_poll(lap,&channel,0,time,0) && mp.irda_speed_pending);tick();
    assert(!ndis_irda_poll(lap,&channel,0,time,0) && lap->state==IRDA_SECONDARY && mp.link_speed==4000000);
    assert(!lap->turn && !lap->bofs && !lap->turnaround);
    uint8_t payload[]={0x80,0x01,0x02};
    assert(ndis_irda_send(lap,&channel,payload,sizeof(payload),&ignored)==1 && !ignored && lap->tx_queued);
    uint8_t rr[]={0x23,0x11};r34_irda_indicate(rr,2);
    assert(ndis_irda_poll(lap,&channel,0,time,0)==1 && lap->unacked && !lap->tx_queued && lap->vs==1);
    r34_irda_complete(lap);
    rr[1]=0x31;r34_irda_indicate(rr,2);assert(ndis_irda_poll(lap,&channel,0,time,0)==1 && !lap->unacked && lap->va==1);
    r34_irda_complete(lap);
    /* Sequence 0 received once. RNR preserves unread data; the peer's
     * next sequence is accepted only after the consumer releases it. */
    uint8_t information[]={0x23,0x30,0x82,0x11,0x22};r34_irda_indicate(information,sizeof(information));
    assert(ndis_irda_poll(lap,&channel,0,time,0)==1 && lap->vr==1 && lap->data_ready);
    r34_irda_complete(lap);
    information[1]=0x32;information[2]=0xee;r34_irda_indicate(information,sizeof(information));
    assert(ndis_irda_poll(lap,&channel,0,time,0)==1 && lap->vr==1 && lap->data[0]==0x82);
    r34_irda_complete(lap);
    uint8_t out[8];unsigned bytes;
    assert(ndis_irda_receive(lap,out,sizeof(out),&bytes)==1 && bytes==3 && out[0]==0x82);
    r34_irda_indicate(information,sizeof(information));
    assert(ndis_irda_poll(lap,&channel,0,time,0)==1 && lap->vr==2 && lap->data[0]==0xee);
    r34_irda_complete(lap);assert(ndis_irda_receive(lap,out,sizeof(out),&bytes)==1);
    assert(ndis_irda_disconnect(lap,&channel,time)==1 && lap->state==IRDA_CLOSING && !lap->tx_token);
    r34_irda_indicate(rr,2);assert(ndis_irda_poll(lap,&channel,0,time,0)==1 && lap->tx_token);
    assert(lap->retry[0]==0x22 && lap->retry[1]==0x53);r34_irda_complete(lap);
    uint8_t disc[]={0x23,0x53};r34_irda_indicate(disc,2);
    assert(ndis_irda_poll(lap,&channel,0,time,0)==1 && lap->state==IRDA_CLOSING);r34_irda_complete(lap);
    assert(!ndis_irda_poll(lap,&channel,0,time,0));tick();assert(!ndis_irda_poll(lap,&channel,0,time,0));
    assert(lap->state==IRDA_NDM && mp.link_speed==9600 && mp.irda_tx_bofs==48 && mp.irda_tx_turnaround==10000);
    /* Primary setup and reliable retransmission, followed by a peer
     * disappearing: a link disconnect, never an adapter quarantine. */
    assert(ndis_irda_connect(lap,&channel,0x87654321,time)==1);r34_irda_complete(lap);
    uint8_t ua[sizeof(snrm)-1];ua[0]=lap->caddr;ua[1]=0x73;memcpy(ua+2,snrm+2,8);memcpy(ua+10,snrm+11,sizeof(snrm)-11);
    r34_irda_indicate(ua,sizeof(ua));assert(ndis_irda_poll(lap,&channel,0,time,0)==1);ndis_irda_poll(lap,&channel,0,time,0);tick();ndis_irda_poll(lap,&channel,0,time,0);
    assert(lap->state==IRDA_PRIMARY && lap->turn && mp.link_speed==4000000);
    assert(ndis_irda_send(lap,&channel,payload,sizeof(payload),&ignored)==1 && ignored && lap->vs==1);
    r34_irda_complete(lap);
    assert(ndis_irda_poll(lap,&channel,0,lap->deadline+1,0)==0 && lap->tx_token);r34_irda_complete(lap);
    rr[0]=lap->caddr;rr[1]=0x31;r34_irda_indicate(rr,2);
    assert(ndis_irda_poll(lap,&channel,0,time+600000,0)==1 && !lap->unacked && lap->turn);
    if(lap->tx_token) r34_irda_complete(lap);
    uint8_t rd[]={lap->caddr,0x53};r34_irda_indicate(rd,2);
    assert(ndis_irda_poll(lap,&channel,0,time+600000,0)==1 && lap->state==IRDA_CLOSING);
    assert(lap->retry[0]==(lap->caddr|1) && lap->retry[1]==0x53);r34_irda_complete(lap);
    rd[1]=0x73;r34_irda_indicate(rd,2);assert(ndis_irda_poll(lap,&channel,0,time+600000,0)==1);
    ndis_irda_poll(lap,&channel,0,time+600000,0);tick();ndis_irda_poll(lap,&channel,0,time+600000,0);
    assert(lap->state==IRDA_NDM && mp.link_speed==9600);
    assert(ndis_irda_connect(lap,&channel,0x87654321,time+700000)==1);r34_irda_complete(lap);
    ua[0]=lap->caddr;r34_irda_indicate(ua,sizeof(ua));assert(ndis_irda_poll(lap,&channel,0,time+700000,0)==1);
    ndis_irda_poll(lap,&channel,0,time+700000,0);tick();ndis_irda_poll(lap,&channel,0,time+700000,0);
    ndis_irda_poll(lap,&channel,0,time+4000000,0);assert(lap->state==IRDA_SPEED_WAIT && mp.state==NDIS_MP_RUNNING);
    ndis_irda_poll(lap,&channel,0,time+4000000,0);tick();ndis_irda_poll(lap,&channel,0,time+4000000,0);
    assert(lap->state==IRDA_NDM && mp.link_speed==9600 && h.state==NDIS_HOST_LIVE);
    puts("PASS NDIS round 34 connected IrLAP: SNRM/UA QoS, speed change after UA completion, primary and secondary data, RR/RNR flow control, sequence/ack, retransmit, disconnect and 9600 reset");
}
static void round34_irda(void)
{
    r34_irda_model=true;defer_start=true;mp_setup(false);defer_start=false;
    mp.isa_interrupt=mp.isa_latched=true;
    assert(ndis_mp_medium(&mp,NDIS_MEDIUM_IRDA));
    static struct ndis_irda lap,peer;ndis_irda_init(&lap,0x13572468);ndis_irda_init(&peer,0x87654321);
    struct ndis_activation a={0};admission=&a;attempt_marker=false;
    struct ndis_activation_ops ops={0,activation_previous,activation_begin,activation_clear,activation_start,
        activation_initialized,activation_admin,activation_stop};
    assert(ndis_activation_start(&a,&ops,now/10));
    for(unsigned i=0;i<100 && mp.state!=NDIS_MP_RUNNING;i++) tick();
    assert(mp.state==NDIS_MP_RUNNING && mp.medium==10 && !mp.carrier && mp.interface_type==14 && !mp.filter &&
           mp.irda_speed_count==3 && mp.link_speed==9600 && mp.irda_turnaround==1000 && mp.irda_bofs==12);
    ndis_activation_poll(&a,now/10);assert(a.state==NDIS_ACT_TESTING && !attempt_marker);
    uint32_t probe=0;uint8_t frame[NDIS_RING_FRAME];
    now+=1000000000;assert(!ndis_irda_poll(&lap,&channel,&a,now/10,&probe));
    ndis_activation_poll(&a,now/10);assert(a.state==NDIS_ACT_TESTING && !a.attempt); /* no peer: idle */
    unsigned n=ndis_irda_xid(&peer,frame,true,UINT32_MAX,0,0);
    assert(n==14 && frame[0]==0xff && frame[1]==0x3f && ndis_irda_frame_valid(frame,n));
    /* A foreign/corrupt frame never arms an attempt. */
    frame[2]=0;r34_irda_indicate(frame,n);assert(!ndis_irda_poll(&lap,&channel,&a,now/10,&probe) && !a.attempt);frame[2]=1;
    r34_irda_indicate(frame,n);assert(ndis_irda_poll(&lap,&channel,&a,now/10,&probe)==1);
    assert(a.attempt && a.rx && !a.tx && attempt_marker && lap.peer==peer.address && probe);
    assert(shared.tx.descriptor[0].length==23 && shared.tx.frames[0][0]==0xfe && shared.tx.frames[0][1]==0xbf);
    tick();assert(mp.tx[0].live && mp.tx[0].submitted);
    struct ndis_packet32 packet;struct ndis_irda_packet_info info;
    assert(rd(0,mp.tx[0].packet,&packet,sizeof(packet)) && packet.total==23 && packet.header_size==2 &&
           packet.media_size==20 && (packet.packet_flags&0x40) && rd(0,packet.media,&info,sizeof(info)));
    assert(!info.next && info.class_id==2 && info.size==8 && info.extra_bofs==48 && info.min_turnaround==10000);
    ndis_activation_poll(&a,now/10);assert(a.state==NDIS_ACT_TESTING && !a.tx);
    assert(ndis_mp_send_complete(&mp,mp.tx[0].packet,NDIS_SUCCESS));tick();
    ndis_activation_poll(&a,now/10);assert(a.state==NDIS_ACT_READY && a.tested && !attempt_marker);
    admission=0;
    /* A two-octet UI frame and a maximum 2048-byte information field,
     * copied through the real receive and send paths without padding. */
    frame[0]=0xff;frame[1]=0x03;memset(frame+2,0xa7,2048);
    r34_irda_indicate(frame,2050);assert(ndis_irda_poll(&lap,&channel,0,now/10,&probe)==1);
    unsigned bytes=0;assert(ndis_irda_receive(&lap,frame,2047,&bytes)==-1 && bytes==2048);
    assert(ndis_irda_receive(&lap,frame,2048,&bytes)==1 && bytes==2048 && frame[0]==0xa7 && frame[2047]==0xa7);
    assert(ndis_irda_send(&lap,&channel,frame,0,&probe)==1 && shared.tx.descriptor[1].length==2);
    tick();assert(ndis_mp_send_complete(&mp,mp.tx[1].packet,NDIS_SUCCESS));tick();
    r34_irda_connected(&lap);
    /* A fresh slot choice for each six-slot discovery sequence, including
     * a sequence first seen after slot 0. No repeated fixed-address
     * collision, and no response in another station's slot. */
    for(unsigned sequence=0;sequence<2;sequence++) {
        unsigned replies=0;
        for(unsigned slot=sequence;slot<6;slot++) {
            n=ndis_irda_xid(&peer,frame,true,UINT32_MAX,(uint8_t)slot,1);r34_irda_indicate(frame,n);
            int reply=ndis_irda_poll(&lap,&channel,0,now/10+sequence*1000+slot,0);
            assert(reply>=0);
            if(reply) {
                replies++;tick();
                for(unsigned i=0;i<NDIS_RING_SLOTS;i++) if(mp.tx[i].live) {
                    assert(ndis_mp_send_complete(&mp,mp.tx[i].packet,NDIS_SUCCESS));tick();
                }
            }
        }
        assert(replies==1);
        n=ndis_irda_xid(&peer,frame,true,UINT32_MAX,0xff,1);r34_irda_indicate(frame,n);
        assert(!ndis_irda_poll(&lap,&channel,0,now/10,0) && !lap.discovery_source);
    }
    peer.address=lap.address;n=ndis_irda_xid(&peer,frame,true,UINT32_MAX,0,0);r34_irda_indicate(frame,n);
    assert(!ndis_irda_poll(&lap,&channel,0,now/10,0) && lap.address!=peer.address);
    /* Genuine failures keep the existing quarantine instead of publishing
     * an Ethernet adapter with made-up capabilities. */
    for(unsigned bad=0;bad<2;bad++) {
        defer_start=true;mp_setup(false);defer_start=false;mp.isa_interrupt=mp.isa_latched=true;
        assert(ndis_mp_medium(&mp,10));r34_irda_bad_speeds=bad==0;r34_irda_bad_medium=bad==1;
        assert(ndis_mp_start(&mp,0x20d000,0x20d100));
        for(unsigned i=0;i<100 && mp.state!=NDIS_MP_FAILED;i++) tick();
        assert(mp.state==NDIS_MP_FAILED && h.state==NDIS_HOST_QUARANTINED);
    }
    r34_irda_bad_speeds=r34_irda_bad_medium=r34_irda_model=false;
    puts("PASS NDIS round 34 IrDA: medium 10, ISA attributes, IrDA OIDs only, 9600 bps, real XID admission, final TX completion, packet timing metadata, raw UI data, malformed/drop and capability containment");
}
