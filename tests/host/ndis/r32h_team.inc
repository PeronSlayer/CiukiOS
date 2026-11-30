/* fx-ndis round 32 (agent H): follow-ups of the teams item in the model
 * host. (1) Each team member reads and writes its own driver key, as Windows
 * gives every adapter instance its own Class\{4D36E972-...}\NNNN key: the
 * package's "adapter/" values are its defaults, its writes are kept as
 * "@<bus>:<dev>.<fn>/adapter/<path>" (ndis_services.c view 5) and never seen
 * by the first adapter, whose keys are unchanged. Included by
 * miniport_test.c after r32_team.inc. SPDX-License-Identifier: GPL-2.0-only */
static void r32h_instance(void *ctx,char out[16])
{
    (void)ctx;const struct ndis_miniport *m=ndis_services_adapter(&ns);
    strcpy(out,m && m->team_member?"@00:0c.0":"");
}
static uint32_t r32h_open(uint32_t buf,uint32_t config)
{
    uint32_t a[3]={buf,buf+4,config},handle;
    assert(!svc(NDIS_OP_NdisOpenConfiguration,a,3) && config_status(buf)==NDIS_SUCCESS && rd(0,buf+4,&handle,4));
    return handle;
}
static void round32h_member_keys(void)
{
    r32_team_setup();r30_settle();
    struct ndis_miniport *m=ndis_upper_member(&r30u,0);assert(m && m->team_member && m->state==NDIS_MP_RUNNING);
    configuration.parameter_count=2;
    struct ndp_parameter *p=ndp_parameter_mut(&configuration,0);
    strcpy(p->key,"adapter/");strcpy(p->name,"Speed");p->type=NDP_STRING;p->bytes=3;strcpy((char *)p->data,"10");
    p=ndp_parameter_mut(&configuration,1);
    strcpy(p->key,"adapter/Ndi");strcpy(p->name,"Mode");p->type=NDP_STRING;p->bytes=2;strcpy((char *)p->data,"1");
    written_reset();ns.ops.config_write=test_config_write;ns.ops.config_value=test_config_value;ns.ops.instance=r32h_instance;
    uint32_t buf=ndis_nt_pool(&r,0,512,1),v[3];assert(buf);
    /* The member's key: the INF's defaults first. */
    uint32_t member=r32h_open(buf,m->config),first=r32h_open(buf,mp.config);
    assert(config_read_as(buf,member,"Speed",0,v)==NDIS_SUCCESS && v[1]==10);
    /* Its write goes to its own key and is read back there only. */
    assert(config_write_call(buf,member,"Speed",0,100,0,0)==NDIS_SUCCESS && written_count==1 &&
           !strcmp(written[0].key,"@00:0c.0/adapter/"));
    assert(config_read_as(buf,member,"Speed",0,v)==NDIS_SUCCESS && v[1]==100);
    assert(config_read_as(buf,first,"Speed",0,v)==NDIS_SUCCESS && v[1]==10);
    /* The first adapter's writes keep their round-20 key, unseen by the member. */
    assert(config_write_call(buf,first,"Speed",0,5,0,0)==NDIS_SUCCESS && !strcmp(written[1].key,"adapter/"));
    assert(config_read_as(buf,member,"Speed",0,v)==NDIS_SUCCESS && v[1]==100);
    assert(config_read_as(buf,first,"Speed",0,v)==NDIS_SUCCESS && v[1]==5);
    /* A subkey of the member's key stays in its key. */
    uint32_t ndi=config_child(buf,member,"Ndi",NDIS_SUCCESS);
    assert(config_read_as(buf,ndi,"Mode",0,v)==NDIS_SUCCESS && v[1]==1);
    assert(config_write_call(buf,ndi,"Mode",0,2,0,0)==NDIS_SUCCESS && !strcmp(written[2].key,"@00:0c.0/adapter/Ndi"));
    uint32_t first_ndi=config_child(buf,first,"Ndi",NDIS_SUCCESS);
    assert(config_read_as(buf,first_ndi,"Mode",0,v)==NDIS_SUCCESS && v[1]==1);
    /* Without the operation (host fixtures), the round-20 view. */
    ns.ops.instance=0;uint32_t plain=r32h_open(buf,m->config);
    assert(config_read_as(buf,plain,"Speed",0,v)==NDIS_SUCCESS && v[1]==5);
    uint32_t close[1];
    for(unsigned i=0;i<6;i++) {
        close[0]=i==0?member:i==1?first:i==2?ndi:i==3?first_ndi:i==4?plain:0;
        if(close[0]) assert(!svc(NDIS_OP_NdisCloseConfiguration,close,1));
    }
    assert(ndis_nt_free(&r,buf));written_reset();ns.ops.config_write=0;ns.ops.config_value=0;
    configuration.parameter_count=0;
    assert(!ndis_upper_members_halt(&r30u));r30_settle();assert(ndis_upper_members_halt(&r30u));
    ndis_upper_release(&r30u);assert(r30_models==0);r32_member_mp=0;r32_member_context=0;
    puts("PASS NDIS round 32 member driver keys: a team member reads the INF defaults and its own writes under its "
         "instance key (subkeys included), the first adapter's key unchanged and separate");
}
/* (2) Disable of the team's first adapter halts that adapter alone, as
 * Windows removes one device's stack: its protocol unbound, MiniportHalt,
 * the engine adapter gone; the member, the virtual miniport and the host
 * keep running and the team sends through the member; a member restarts
 * from the driver's registration meanwhile; Enable runs MiniportInitialize
 * again on the first adapter's block and it binds again; a failed restart
 * is its own problem (E's decision 2). */
static void round32h_first_halt(void)
{
    r32_team_setup();r30_settle();r32_team_register();r30_settle();
    struct ndis_miniport *m=ndis_upper_member(&r30u,0),*v=r32_virtual();
    assert(m && v && v->state==NDIS_MP_RUNNING && r32_binding[0] && r32_binding[1] && mp.state==NDIS_MP_RUNNING);
    const uint32_t first_block=mp.adapter,first_config=mp.config,old_context=mp.context;
    unsigned done=completed;send_status=NDIS_PENDING;inline_complete=true;
    assert(!ndis_upper_first_disable(&r30u,false) || mp.state==NDIS_MP_RUNNING);   /* nothing to enable */
    assert(ndis_upper_first_disable(&r30u,true));r30_settle();
    assert(mp.state==NDIS_MP_STOPPED && mp.halted && mp.admin_halted && r32_unbinds[0]==1 && !r32_binding[0]);
    assert(!r30u.published && !r30e.adapter[0].live && mp.engine_adapter<0 && h.state==NDIS_HOST_LIVE);
    assert(m->state==NDIS_MP_RUNNING && r32_binding[1] && v->state==NDIS_MP_RUNNING && ndis_upper_netif(&r30u)==v);
    r32_send_one(&done);r32_send_one(&done);assert(r32_sends[1]>=2 && r32_vhalts==0);
    /* A member disabled and enabled while the first adapter is halted
     * starts again from the driver's registration. */
    assert(ndis_upper_member_disable(&r30u,0,true));r30_settle();
    assert(ndis_upper_member_disable(&r30u,0,false));r30_settle();
    m=ndis_upper_member(&r30u,0);assert(m && m->state==NDIS_MP_RUNNING && r32_binding[1]);
    /* Enable: MiniportInitialize on the same block, published and bound again. */
    assert(ndis_upper_first_disable(&r30u,false));r30_settle();
    assert(mp.state==NDIS_MP_RUNNING && !mp.admin_halted && mp.adapter==first_block && mp.config==first_config);
    assert(r30u.published && r30e.adapter[0].live && r30e.adapter[0].running && mp.engine_adapter==0 && r32_binds[0]==2 && r32_binding[0]);
    (void)old_context;
    unsigned before=r32_sends[0];r32_send_one(&done);r32_send_one(&done);assert(r32_sends[0]>before);
    /* A restart that fails is the first adapter's problem; the group runs. */
    assert(ndis_upper_first_disable(&r30u,true));r30_settle();assert(mp.state==NDIS_MP_STOPPED);
    fail_initialize=true;assert(ndis_upper_first_disable(&r30u,false));r30_settle();fail_initialize=false;
    assert(mp.state==NDIS_MP_STOPPED && mp.init_failed && mp.admin_halted && h.state==NDIS_HOST_LIVE && m->state==NDIS_MP_RUNNING);
    assert(ndis_upper_first_disable(&r30u,false));r30_settle();assert(mp.state==NDIS_MP_RUNNING && r32_binding[0]);
    /* The host's stop: members first, then the first adapter. */
    assert(!ndis_upper_members_halt(&r30u));r30_settle();assert(ndis_upper_members_halt(&r30u));
    ndis_upper_release(&r30u);assert(r30_models==0);r32_member_mp=0;r32_member_context=0;
    puts("PASS NDIS round 32 first adapter halted alone: Disable unbinds and halts the team's first adapter while the "
         "member and the virtual miniport keep sending, a member restarts meanwhile, Enable reinitializes the same block "
         "and binds it again, a failed restart kept to that adapter");
}
/* (3) Each adapter of a team its own map registers (its own DMA adapter
 * object on Windows) and its own PCI PDO: IoGetDeviceProperty on the
 * member's PDO answers for the member's function (location, IDs, its own
 * driver key), the first adapter's PDO unchanged. */
static uint8_t r32h_config[64];
static unsigned r32h_member_pci(void *ctx,unsigned index,bool write,unsigned offset,void *data,unsigned bytes)
{
    (void)ctx;assert(index==0);
    if(write || offset>=sizeof(r32h_config)) return 0;
    if(bytes>sizeof(r32h_config)-offset) bytes=(unsigned)sizeof(r32h_config)-offset;
    memcpy(data,r32h_config+offset,bytes);return bytes;
}
static void r32h_member_pdo(void *ctx,uint32_t pdo) { (void)ctx;assert(ndis_nt_member_pdo(&services,pdo,0,0,12,0)); }
static void round32h_member_dma_pdo(void)
{
    r32_team_setup();r30_settle();
    struct ndis_miniport *m=ndis_upper_member(&r30u,0);assert(m && m->state==NDIS_MP_RUNNING && (m->attributes&NDIS_BUS_MASTER));
    /* Map registers: one set per adapter, indices from 0 in each. */
    uint32_t first[5]={mp.adapter,0,2,8,1514},member[5]={m->adapter,0,2,8,1514};
    assert(svc(NDIS_OP_NdisMAllocateMapRegisters,first,5)==NDIS_SUCCESS && mp.map_base==0 && mp.map_count==8);
    assert(svc(NDIS_OP_NdisMAllocateMapRegisters,member,5)==NDIS_SUCCESS && m->map_base==8 && m->map_count==8 && r.map_registers==16);
    assert(svc(NDIS_OP_NdisMAllocateMapRegisters,member,5)==NDIS_RESOURCES);            /* once per adapter */
    uint32_t free_member[1]={m->adapter},free_first[1]={mp.adapter};
    assert(!svc(NDIS_OP_NdisMFreeMapRegisters,free_member,1) && r.map_registers==8 && !m->map_count);
    assert(svc(NDIS_OP_NdisMAllocateMapRegisters,member,5)==NDIS_SUCCESS && m->map_base==8);
    assert(!svc(NDIS_OP_NdisMFreeMapRegisters,free_first,1) && !svc(NDIS_OP_NdisMFreeMapRegisters,free_member,1) && !r.map_registers);
    /* The member's own PDO. */
    services=(struct ndis_nt_services){.runtime=&r,.veneer_base=0x500000,.pci=irp_pci,.member_pci=r32h_member_pci,.debug=r21_debug,
        .file_type=0x5ff020,.pci_bus=0,.pci_slot=3,.pci_function=1};
    memset(pdo_config,0,sizeof(pdo_config));memset(r32h_config,0,sizeof(r32h_config));
    const uint8_t host_header[0x30]={0xec,0x10,0x39,0x81,7,0,0x90,2,0x10,0,0,2},member_header[0x30]={0x86,0x80,0x0e,0x10,7,0,0x90,2,0x02,0,0,2};
    memcpy(pdo_config,host_header,sizeof(host_header));memcpy(r32h_config,member_header,sizeof(member_header));
    ns.ops.member_pdo=r32h_member_pdo;
    uint32_t out=ndis_nt_pool(&r,0,8,1),pa[6]={m->adapter,out,0,0,0,0},host_pdo=0,member_pdo=0;
    assert(out && !svc(NDIS_OP_NdisMGetDeviceProperty,pa,6) && rd(0,out,&member_pdo,4) && member_pdo==m->member_pdo);
    pa[0]=mp.adapter;assert(!svc(NDIS_OP_NdisMGetDeviceProperty,pa,6) && rd(0,out,&host_pdo,4) && host_pdo!=member_pdo);
    assert(services.member_pdo[0].live && services.member_pdo[0].pdo==member_pdo);
    uint8_t data[1024];uint32_t result=0;
    assert(!r21_property(member_pdo,10,1024,data,&result) && r21_wide_is(data,"PCI bus 0, device 12, function 0"));
    assert(!r21_property(member_pdo,1,1024,data,&result) && r21_wide_is(data,"PCI\\VEN_8086&DEV_100E&SUBSYS_00000000&REV_02"));
    assert(!r21_property(member_pdo,7,1024,data,&result) && r21_wide_is(data,"{4D36E972-E325-11CE-BFC1-08002BE10318}\\0001"));
    assert(!r21_property(member_pdo,16,1024,data,&result) && pe_u32(data)==0xc0000u);
    assert(!r21_property(host_pdo,10,1024,data,&result) && r21_wide_is(data,"PCI bus 0, device 3, function 1"));
    assert(!r21_property(host_pdo,7,1024,data,&result) && r21_wide_is(data,"{4D36E972-E325-11CE-BFC1-08002BE10318}\\0000"));
    ns.ops.member_pdo=0;memset(services.member_pdo,0,sizeof(services.member_pdo));services.member_pci=0;pdo_reads=pdo_writes=0;
    assert(!ndis_upper_members_halt(&r30u));r30_settle();assert(ndis_upper_members_halt(&r30u));
    ndis_upper_release(&r30u);assert(r30_models==0);r32_member_mp=0;r32_member_context=0;
    puts("PASS NDIS round 32 member map registers and PDO: each team adapter its own map-register set and its own "
         "PCI PDO answering IoGetDeviceProperty for its function and driver key");
}
/* (7) NdisIMQueueMiniportCallback (NT 4.0 DDK): NDIS_STATUS_SUCCESS "the
 * function at CallbackRoutine has been run" when the miniport can take it
 * now (inside the caller's call, at DISPATCH_LEVEL, then the caller resumes
 * with SUCCESS); NDIS_STATUS_PENDING when queued (no call to nest in, or an
 * NdisIMSwitchToMiniport in effect); a call from a MiniportXxx code path of
 * the adapter is a fatal error (contained). */
static void round32h_queue_callback(void)
{
    mp_setup(false);
    for(unsigned i=0;i<64 && h.count;i++) tick();                          /* nothing queued before ours */
    /* The IM's protocol side at PASSIVE_LEVEL (a ProtocolXxx call). */
    uint32_t active;assert(mp_queue(0,NDIS_HOST_PASSIVE,0x100000+SYNC,0,0,&active));
    struct ndis_host_event e;assert(ndis_host_take(&h,now/10,&e) && e.token==active && h.depth==1 && !h.irql);
    uint32_t qc[3]={mp.adapter,0x100000+HANG,0x4242};
    assert(svc(NDIS_OP_NdisIMQueueMiniportCallback,qc,3)==NDIS_PENDING && mp.call[0].active && mp.call[0].callback && h.irql==2);
    struct trap_frame tf={.cs=0x1b,.eip=0x100050,.eflags=0x202,.user_esp=0x20c000,.eax=NDIS_PENDING};
    assert(ndis_mp_park(&mp,&tf) && ndis_mp_resume(&mp,&tf)==-1);              /* the routine has not returned yet */
    assert(run_callback() && ndis_mp_resume(&mp,&tf)==1 && tf.eax==NDIS_SUCCESS && !h.irql && !mp.call[0].active);
    /* A switch in effect: queued, PENDING. */
    uint32_t sw=ndis_nt_pool(&r,0,8,1),sa[2]={mp.adapter,sw};
    assert(svc(NDIS_OP_NdisIMSwitchToMiniport,sa,2)==1);
    uint32_t handle;assert(rd(0,sw,&handle,4));
    assert(svc(NDIS_OP_NdisIMQueueMiniportCallback,qc,3)==NDIS_PENDING && !mp.call[0].active);
    uint32_t rb[2]={mp.adapter,handle};assert(!svc(NDIS_OP_NdisIMRevertBack,rb,2));
    /* From the adapter's own MiniportXxx path (the running routine its
     * MiniportQueryInformation, as the host records it): fatal. */
    assert(mp.chars.query && h.depth==1);h.active[0].address=mp.chars.query;
    assert(svc(NDIS_OP_NdisIMQueueMiniportCallback,qc,3)==NDIS_FAILURE && h.state==NDIS_HOST_QUARANTINED);
    puts("PASS NDIS round 32 NdisIMQueueMiniportCallback run in place (SUCCESS) or queued (PENDING), fatal from a MiniportXxx path");
}
