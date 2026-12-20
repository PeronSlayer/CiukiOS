/* fx-ndis round 32 (teams, round 31 lead decision 1): two physical
 * adapters of one miniport driver in one host (NdisMRegisterMiniport once,
 * MiniportInitialize per adapter, each its own block, MAC, interrupt and
 * engine adapter), a model teaming IM driver binding both below one virtual
 * miniport that sends through either, Disable/Enable of one member, the
 * members halted before the host stops, and a member fault stopping the
 * group. Included by miniport_test.c after the round 30 model.
 * SPDX-License-Identifier: GPL-2.0-only */
enum { T_BIND=0x900,T_UNBIND=0x910,T_PNP=0x920,T_CLOSE_COMPLETE=0x930,T_SEND_COMPLETE=0x940,T_TRANSFER_COMPLETE=0x950,
       T_RESET_COMPLETE=0x960,T_REQUEST_COMPLETE=0x970,T_RECEIVE=0x980,T_RECEIVE_COMPLETE=0x990,T_STATUS=0x9a0,
       T_STATUS_COMPLETE=0x9b0,T_RECEIVE_PACKET=0x9c0,T_OPEN_COMPLETE=0x9d0,
       W_INIT=0xa00,W_HALT=0xa10,W_QUERY=0xa20,W_SET=0xa30,W_RESET=0xa40,W_SEND=0xa50,W_RETURN=0xa60 };
static const char r32_member_name[]="\\Device\\{00000000-0000-8000-8000-000000000002}";
static uint32_t r32_protocol,r32_im,r32_vname,r32_vcontext;
/* The IM's bindings: [0] the first adapter, [1] the member (0: unbound). */
static uint32_t r32_binding[2];static unsigned r32_binds[2],r32_unbinds[2],r32_sends[2],r32_vinits,r32_vhalts,r32_send_completes;
static unsigned r32_via;                         /* the binding the virtual miniport sends through next */
static uint32_t r32_sent_packet[2];
static struct ndis_miniport *r32_virtual(void) { return r30u.instance[0]; }
static int r32_member_tag;
static bool r32_team_execute(uint32_t fn,uint32_t *a,uint32_t *result)
{
    switch(fn-0x100000u) {
    case T_BIND: {
        /* ProtocolBindAdapter(Status, BindContext, DeviceName, SS1, SS2). */
        const unsigned k=r30_named(a[2],r30_physical)?0u:r30_named(a[2],r32_member_name)?1u:2u;assert(k<2);
        r32_binds[k]++;
        uint32_t out=ndis_nt_pool(&r,0,16,1);
        uint32_t v[11]={out,out+4,out+8,out+12,r30_media,1,r32_protocol,0xb0+k,a[2],0,0};
        assert(!svc(NDIS_OP_NdisOpenAdapter,v,11) && r30_word(out)==NDIS_SUCCESS && r30_word(out+12)==0);
        r32_binding[k]=r30_word(out+8);assert(ndis_nt_free(&r,out));
        /* The team's virtual miniport is initialized once, at the first binding. */
        if(!r32_virtual() || r32_virtual()->state==NDIS_MP_STOPPED) {
            uint32_t i[3]={r32_im,r32_vname,r32_vcontext};uint32_t st=svc(NDIS_OP_NdisIMInitializeDeviceInstanceEx,i,3);
            assert(st==NDIS_SUCCESS || st==NDIS_BIND_NOT_ACCEPTED);
        }
        r30_put(a[0],NDIS_SUCCESS);return true;
    }
    case T_UNBIND: {
        /* ProtocolUnbindAdapter(Status, ProtocolBindingContext, UnbindContext). */
        const unsigned k=a[1]-0xb0;assert(k<2 && r32_binding[k]);r32_unbinds[k]++;
        const bool last=!r32_binding[k^1u];
        if(last && r32_virtual() && r32_virtual()->state==NDIS_MP_RUNNING) {
            uint32_t v[1]={r32_virtual()->adapter};assert(svc(NDIS_OP_NdisIMDeInitializeDeviceInstance,v,1)==NDIS_SUCCESS);
        }
        uint32_t v[2]={a[0],r32_binding[k]};assert(!svc(NDIS_OP_NdisCloseAdapter,v,2));
        if(r30_word(a[0])==NDIS_PENDING) r30_put(a[0],NDIS_SUCCESS);
        r32_binding[k]=0;return true;
    }
    case T_PNP:*result=NDIS_SUCCESS;return true;
    case T_OPEN_COMPLETE:case T_TRANSFER_COMPLETE:case T_CLOSE_COMPLETE:case T_RESET_COMPLETE:case T_REQUEST_COMPLETE:
    case T_RECEIVE_COMPLETE:case T_STATUS:case T_STATUS_COMPLETE:return true;
    case T_RECEIVE:*result=NDIS_SUCCESS;return true;
    case T_RECEIVE_PACKET:*result=0;return true;
    case T_SEND_COMPLETE: {
        /* ProtocolSendComplete(Context, Packet, Status): the virtual
         * miniport's own packet is complete. */
        r32_send_completes++;
        uint32_t original=r30_unmap(a[1]),v[3]={r32_virtual()->adapter,original,a[2]};
        assert(!svc(NDIS_OP_NdisMSendComplete,v,3));return true;
    }
    case W_INIT: {
        r32_vinits++;
        uint32_t context=ndis_nt_pool(&r,0,16,1);
        uint32_t v[5]={a[4],context,0,0x10u|0x20u|0x1u|0x2u|0x40u,0};
        assert(!svc(NDIS_OP_NdisMSetAttributesEx,v,5));r30_put(a[1],0);*result=NDIS_SUCCESS;return true;
    }
    case W_HALT:r32_vhalts++;return true;
    case W_QUERY:*result=query_oid(a);return true;
    case W_SET:assert(wr(0,a[4],a+3,4));*result=NDIS_SUCCESS;return true;
    case W_RESET:*result=NDIS_SUCCESS;r30_put(a[0],0);return true;
    case W_SEND: {
        /* MiniportSendPackets: each packet below through the next live
         * binding (the team's load balancing). */
        for(unsigned i=0;i<a[2];i++) {
            unsigned k=r32_via%2u;if(!r32_binding[k]) k^=1u;
            assert(r32_binding[k]);r32_via++;r32_sends[k]++;
            uint32_t original=r30_word(a[1]+4*i),mine=r30_repacket(r32_virtual(),original,0,false);
            uint32_t status=ndis_nt_pool(&r,0,4,1),v[3]={status,r32_binding[k],mine};
            assert(!svc(NDIS_OP_NdisSend,v,3));uint32_t st=r30_word(status);assert(ndis_nt_free(&r,status));
            r32_sent_packet[k]=mine;
            if(st!=NDIS_PENDING) { (void)r30_unmap(mine);uint32_t c[3]={r32_virtual()->adapter,original,st};assert(!svc(NDIS_OP_NdisMSendComplete,c,3)); }
        }
        return true;
    }
    case W_RETURN:return true;
    default:return false;
    }
}
static void r32_team_setup(void)
{
    mp_setup(true);pending_oid=false;
    memset(r32_binding,0,sizeof(r32_binding));memset(r32_binds,0,sizeof(r32_binds));memset(r32_unbinds,0,sizeof(r32_unbinds));
    memset(r32_sends,0,sizeof(r32_sends));r32_vinits=r32_vhalts=r32_send_completes=r32_via=0;r32_member_mp=0;r32_member_context=0;
    memset(r30_map,0,sizeof(r30_map));
    memset(&configuration,0,sizeof(configuration));configuration.version=7;strcpy(configuration.service,"ANSP");ns.parameters=CONFIG;
    const uint32_t veneers=0x500000;
    struct ndis_bind_ops b={0,rd,wr,r30_alloc,r30_free,r30_now,r30_exec,mp_queue,mp_result,r30_fault,r30_record,
        r30_send,r30_req,r30_reset,r30_returned,r30_start,r30_halt,
        veneers+NDIS_OP_CiukiOpenSend*32u,veneers+NDIS_OP_CiukiOpenSendPackets*32u,veneers+NDIS_OP_CiukiOpenTransferData*32u,
        veneers+NDIS_OP_CiukiOpenReset*32u,veneers+NDIS_OP_CiukiOpenRequest*32u};
    assert(ndis_bind_init(&r30e,&b));ns.binding=&r30e;
    struct ndis_mp_ops ops={0,mp_queue,mp_result,mp_irq,mp_link,mp_record};
    struct ndis_upper_ops u={0,r30_model_alloc,r30_model_free};
    assert(ndis_upper_init(&r30u,&r30e,&ns,&mp,&ops,&u,r30_physical));
    /* The member: its own hardware context (ops.context) and interrupt line 12. */
    struct ndis_mp_ops member_ops={&r32_member_tag,mp_queue,mp_result,mp_irq,mp_link,mp_record};
    assert(ndis_upper_member_add(&r30u,&member_ops,r32_member_name,12)==0);
    assert(ndis_upper_member_add(&r30u,&member_ops,r32_member_name,12)<0);       /* one name, one member */
    assert(ndis_upper_member_add(&r30u,&member_ops,r30_physical,12)<0);
    r30_media=ndis_nt_pool(&r,0,4,1);r30_put(r30_media,0);
    r32_vcontext=ndis_nt_pool(&r,0,16,1);r32_vname=r30_wide("\\Device\\{TEAM-VIRTUAL}");
}
static void r32_team_register(void)
{
    struct ndis_proto_chars32 pc={.major=5,.open_complete=R30(T_OPEN_COMPLETE),.close_complete=R30(T_CLOSE_COMPLETE),
        .send_complete=R30(T_SEND_COMPLETE),.transfer_complete=R30(T_TRANSFER_COMPLETE),.reset_complete=R30(T_RESET_COMPLETE),
        .request_complete=R30(T_REQUEST_COMPLETE),.receive=R30(T_RECEIVE),.receive_complete=R30(T_RECEIVE_COMPLETE),
        .status=R30(T_STATUS),.status_complete=R30(T_STATUS_COMPLETE),.receive_packet=R30(T_RECEIVE_PACKET),
        .bind=R30(T_BIND),.unbind=R30(T_UNBIND),.pnp=R30(T_PNP)};
    uint32_t name=r30_wide("TEAMP");struct ndis_nt_string ns8;assert(rd(0,name,&ns8,8));
    pc.name_length=ns8.length;pc.name_maximum=ns8.maximum;pc.name_buffer=ns8.buffer;
    uint32_t chars=ndis_nt_pool(&r,0,108,1),out=ndis_nt_pool(&r,0,8,1);assert(chars && out && wr(0,chars,&pc,108));
    struct ndis_chars32 mc={.major=5,.minor=1,.initialize=R30(W_INIT),.halt=R30(W_HALT),.query=R30(W_QUERY),.set=R30(W_SET),
        .reset=R30(W_RESET),.send_packets=R30(W_SEND),.return_packet=R30(W_RETURN)};
    uint32_t mchars=ndis_nt_pool(&r,0,124,1);assert(mchars && wr(0,mchars,&mc,124));
    /* DriverEntry order of an IM driver: the layered miniport, the protocol, the association. */
    uint32_t l[4]={mp.wrapper,mchars,124,out};assert(svc(NDIS_OP_NdisIMRegisterLayeredMiniport,l,4)==NDIS_SUCCESS);
    r32_im=r30_word(out);
    assert(ndis_bind_instance_add(&r30e,"\\Device\\{TEAM-VIRTUAL}",0) && ndis_bind_instance_started(&r30e,"\\Device\\{TEAM-VIRTUAL}",true));
    uint32_t v[4]={out,out+4,chars,108};assert(!svc(NDIS_OP_NdisRegisterProtocol,v,4) && r30_word(out)==NDIS_SUCCESS);
    r32_protocol=r30_word(out+4);uint32_t s2[2]={r32_im,r32_protocol};assert(!svc(NDIS_OP_NdisIMAssociateMiniport,s2,2));
}
static void r32_send_one(unsigned *done)
{
    uint8_t frame[60]={2,0,0,0,0,9};frame[12]=8;uint32_t token;unsigned before=*done;
    assert(ndis_channel_send(&channel,frame,60,&token)==1);r30_settle();assert(completed==before+1);*done=completed;
}
static void round32_team(void)
{
    r32_team_setup();r30_settle();
    /* MiniportInitialize per adapter: the member after the first adapter,
     * its own block, context, interrupt (line 12), MAC and engine adapter. */
    struct ndis_miniport *m=ndis_upper_member(&r30u,0);
    assert(m && m!=&mp && m->team_member && m->state==NDIS_MP_RUNNING && m->adapter!=mp.adapter && m==r32_member_mp);
    assert(m->context==r32_member_context && m->context!=mp.context && m->raw_irq==12 && m->interrupt_object && irqs==2);
    assert(mp.address[5]==7 && m->address[5]==8 && m->chars.initialize==mp.chars.initialize && m->driver_object==mp.driver_object);
    assert(mp.engine_adapter==0 && m->engine_adapter>0 && r30e.adapter[m->engine_adapter].running &&
           !strcmp(r30e.adapter[m->engine_adapter].name,r32_member_name) && r30u.member[0].published);
    assert(!ndis_upper_members_initializing(&r30u) && ndis_upper_netif(&r30u)==&mp && !m->netif);
    /* NdisM calls naming the member reach its block. */
    uint32_t pci_buffer=ndis_nt_pool(&r,0,8,1),pv[5]={m->adapter,0,0,pci_buffer,8};
    assert(svc(NDIS_OP_NdisReadPciSlotInformation,pv,5)==8 && !ns.adapter_call);   /* the call's own context */
    uint32_t list=ndis_nt_pool(&r,0,4,1),lv[3]={m->adapter,0,list};
    assert(svc(NDIS_OP_NdisMPciAssignResources,lv,3)==NDIS_SUCCESS && r30_word(list)==m->member_resource_list && m->member_resource_list &&
           m->member_resource_list!=ns.resource_list);
    uint32_t prop=ndis_nt_pool(&r,0,20,1),dv[6]={m->adapter,prop,prop+4,prop+8,prop+12,prop+16};
    assert(!svc(NDIS_OP_NdisMGetDeviceProperty,dv,6) && r30_word(prop)==m->member_pdo && r30_word(prop+4)==m->member_fdo &&
           r30_word(prop+12)==m->member_raw && m->member_raw!=ns.resources_raw);
    /* The teaming IM binds both physical adapters below its one virtual
     * miniport; the netif moves to the virtual miniport. */
    r32_team_register();r30_settle();
    struct ndis_miniport *v=r32_virtual();
    assert(r32_binds[0]==1 && r32_binds[1]==1 && r32_binding[0] && r32_binding[1] && r32_vinits==1);
    assert(v && v->state==NDIS_MP_RUNNING && ndis_upper_netif(&r30u)==v && v->netif);
    /* Its sends go through either adapter (alternating). */
    unsigned done=completed;send_status=NDIS_PENDING;inline_complete=true;
    r32_send_one(&done);r32_send_one(&done);
    assert(r32_sends[0]==1 && r32_sends[1]==1 && r32_send_completes==2 && !mp.ptx[0].live && !m->ptx[0].live);
    /* Disable the member: its protocol unbound (ProtocolUnbindAdapter),
     * MiniportHalt, the engine adapter gone; the virtual miniport and the
     * first adapter keep running and the sends use the first adapter. */
    assert(ndis_upper_member_disable(&r30u,0,true));r30_settle();
    assert(r32_unbinds[1]==1 && !r32_binding[1] && m->state==NDIS_MP_STOPPED && m->halted && !r30u.member[0].published && m->engine_adapter<0);
    assert(v->state==NDIS_MP_RUNNING && mp.state==NDIS_MP_RUNNING && h.state==NDIS_HOST_LIVE && r32_vhalts==0);
    r32_send_one(&done);r32_send_one(&done);assert(r32_sends[0]==3 && r32_sends[1]==1);
    /* Enable: MiniportInitialize again on a new block, published, bound. */
    assert(ndis_upper_member_disable(&r30u,0,false));r30_settle();
    struct ndis_miniport *again=ndis_upper_member(&r30u,0);
    assert(again && again->state==NDIS_MP_RUNNING && r30u.member[0].published && r32_binds[1]==2 && r32_binding[1]);
    r32_send_one(&done);r32_send_one(&done);assert(r32_sends[1]==2);
    /* A member that fails MiniportInitialize is its own problem; the group
     * keeps running. Enable retries it. */
    assert(ndis_upper_member_disable(&r30u,0,true));r30_settle();
    fail_initialize=true;assert(ndis_upper_member_disable(&r30u,0,false));r30_settle();fail_initialize=false;
    again=ndis_upper_member(&r30u,0);
    assert(again && again->state==NDIS_MP_STOPPED && again->init_failed && h.state==NDIS_HOST_LIVE && mp.state==NDIS_MP_RUNNING);
    assert(ndis_upper_member_disable(&r30u,0,false));r30_settle();
    again=ndis_upper_member(&r30u,0);assert(again && again->state==NDIS_MP_RUNNING && r32_binds[1]==3);
    /* The host's stop: the members halt first. */
    assert(!ndis_upper_members_halt(&r30u));r30_settle();
    assert(ndis_upper_members_halt(&r30u) && again->state==NDIS_MP_STOPPED && mp.state==NDIS_MP_RUNNING && r32_unbinds[1]==3);
    ndis_upper_release(&r30u);assert(r30_models==0);
    /* A member's fault stops the group: the host is the isolation unit. */
    r32_team_setup();r30_settle();r32_team_register();r30_settle();
    m=ndis_upper_member(&r30u,0);assert(m && m->state==NDIS_MP_RUNNING && h.state==NDIS_HOST_LIVE);
    ndis_mp_fault(m,"member-fault");
    assert(h.state==NDIS_HOST_QUARANTINED && m->state==NDIS_MP_FAILED);
    ndis_upper_release(&r30u);assert(r30_models==0);
    r32_member_mp=0;r32_member_context=0;
    puts("PASS NDIS round 32 teams: two adapters of one driver in one host (MiniportInitialize per adapter, own block, MAC, "
         "interrupt, PCI/resource/device-property calls and engine adapter), a teaming IM bound to both below one virtual "
         "miniport sending through either, member Disable/Enable and failed initialization kept to the member, members halted "
         "first at the host's stop, a member fault stopping the group");
}
