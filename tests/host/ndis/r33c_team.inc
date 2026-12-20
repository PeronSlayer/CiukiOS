/* fx-ndis round 33 (lead decision 4a, agent C): a mixed-driver team in the
 * model host, as Intel ANS teams an e100 with an e1000 on Windows: the
 * host's first adapter runs the host's driver; the members are adapters of
 * a second miniport driver loaded beside it. That driver's DriverEntry runs
 * once, at its first member's turn (after the first adapter runs), with its
 * own DRIVER_OBJECT and RegistryPath; NdisMInitializeWrapper gives it its
 * own wrapper (found by its DRIVER_OBJECT), NdisMRegisterMiniport and
 * NdisMRegisterUnloadHandler record its own characteristics and unload
 * handler; each of its members' MiniportInitialize runs through its
 * characteristics, one adapter at a time. A failed DriverEntry, or one that
 * registers nothing, is its members' problem only; a fault in its
 * DriverEntry stops the group's host. Each member reads its own package's
 * INF defaults (view 5) and answers its own instance name. Included by
 * miniport_test.c after r32h_team.inc. SPDX-License-Identifier: GPL-2.0-only */
enum { D2_ENTRY=0xb00,D2_INIT=0xb10,D2_UNLOAD=0xb20 };
static const char r33c_second_name[]="\\Device\\{00000000-0000-8000-8000-000000000003}";
static unsigned r33c_entries,r33c_inits;static bool r33c_entry_fail,r33c_entry_silent;
static uint32_t r33c_wrapper,r33c_args[2];static char r33c_order[16];static unsigned r33c_order_n;
static int r33c_tag;
static void r33c_note(char c) { if(r33c_order_n+1<sizeof(r33c_order)) { r33c_order[r33c_order_n++]=c;r33c_order[r33c_order_n]=0; } }
static bool r33c_execute(uint32_t fn,uint32_t *a,uint32_t *result)
{
    switch(fn-0x100000u) {
    case D2_ENTRY: {
        /* DriverEntry(DriverObject, RegistryPath) of the second driver. */
        r33c_entries++;r33c_note('E');r33c_args[0]=a[0];r33c_args[1]=a[1];
        if(r33c_entry_fail) { *result=NDIS_FAILURE;return true; }
        uint32_t out=ndis_nt_pool(&r,0,4,1),v[4]={out,a[0],a[1],0};
        assert(!svc(NDIS_OP_NdisInitializeWrapper,v,4));r33c_wrapper=r30_word(out);assert(ndis_nt_free(&r,out));
        assert(r33c_wrapper && r33c_wrapper!=mp.wrapper);
        if(r33c_entry_silent) { *result=NDIS_SUCCESS;return true; }   /* returns without a registration */
        struct ndis_chars32 c=chars;c.initialize=R30(D2_INIT);
        uint32_t ca=ndis_nt_pool(&r,0,sizeof(c),1);assert(ca && wr(0,ca,&c,sizeof(c)));
        uint32_t reg[3]={r33c_wrapper,ca,sizeof(c)};assert(!svc(NDIS_OP_NdisMRegisterMiniport,reg,3));
        uint32_t un[2]={r33c_wrapper,R30(D2_UNLOAD)};assert(!svc(NDIS_OP_NdisMRegisterUnloadHandler,un,2));
        /* The worker polls while DriverEntry still runs (registered, not
         * returned): its members wait, nothing is marked failed. */
        ndis_upper_poll(&r30u);
        assert(!r30u.member[0].driver_failed && !ndis_upper_member(&r30u,0) && r30u.driver[0].registration->state==NDIS_MP_REGISTERED);
        *result=NDIS_SUCCESS;return true;
    }
    case D2_INIT: {
        /* Its MiniportInitialize for one of its adapters (a member block). */
        r33c_inits++;r33c_note('I');
        struct ndis_miniport *im=ndis_upper_member_by_adapter(&r30u,a[4]);
        uint32_t medium;assert(im && im->team_member && a[3]==1 && rd(0,a[2],&medium,4) && medium==0);
        uint32_t selected=0;assert(wr(0,a[1],&selected,4));
        uint32_t context=ndis_nt_pool(&r,0,64,1);r32_member_mp=im;r32_member_context=context;
        uint32_t v[5]={im->adapter,context,3,NDIS_BUS_MASTER|NDIS_DESERIALIZE,5};assert(!svc(NDIS_OP_NdisMSetAttributesEx,v,5));
        uint32_t irq[7]={context,im->adapter,im->raw_irq,im->raw_irq,1,1,0};assert(!svc(NDIS_OP_NdisMRegisterInterrupt,irq,7));
        *result=NDIS_SUCCESS;return true;
    }
    case D2_UNLOAD:return true;
    default:return false;
    }
}
/* The first adapter runs the host's driver; members 0 and 1 are adapters of
 * the second driver (one DriverEntry for both). */
static void r33c_setup(bool second_member)
{
    r32_team_setup();
    r33c_entries=r33c_inits=r33c_order_n=0;r33c_order[0]=0;r33c_wrapper=0;
    if(second_member) {
        struct ndis_mp_ops member_ops={&r33c_tag,mp_queue,mp_result,mp_irq,mp_link,mp_record};
        assert(ndis_upper_member_add(&r30u,&member_ops,r33c_second_name,12)==1);
    }
    struct ndis_mp_ops driver_ops={0,mp_queue,mp_result,mp_irq,mp_link,mp_record};
    const int d=ndis_upper_driver_add(&r30u,&driver_ops,R30(D2_ENTRY),0x20d500,0x20d600);
    assert(d==0 && ndis_upper_driver_add(&r30u,&driver_ops,R30(D2_ENTRY),0x20d500,0x20d600)==0);   /* one entry, one driver */
    assert(ndis_upper_driver_add(&r30u,&driver_ops,R30(D2_ENTRY),0x20d700,0x20d600)<0);             /* not another object */
    assert(ndis_upper_member_driver(&r30u,0,0) && (!second_member || ndis_upper_member_driver(&r30u,1,0)));
    assert(!ndis_upper_member_driver(&r30u,0,1));                                                    /* no such driver */
}
static struct ndp_manifest *r33c_package(const char *key,const char *name,const char *text)
{
    const size_t bytes=strlen(text)+1,pool=ndp_pad4((uint32_t)bytes),total=sizeof(struct ndp_manifest)+sizeof(struct ndp_value)+pool;
    struct ndp_manifest *m=calloc(1,total);assert(m);
    m->version=NDP_VERSION;m->size=(uint32_t)total;m->parameter_count=1;m->tail.value_pool=(uint32_t)pool;
    struct ndp_value *values=(struct ndp_value *)NDP_TAIL_MUT(m);uint8_t *data=(uint8_t *)(values+1);
    strcpy(values[0].key,key);strcpy(values[0].name,name);values[0].type=NDP_STRING;values[0].bytes=(uint32_t)bytes;values[0].offset=0;
    memcpy(data,text,bytes);return m;
}
static const struct ndp_manifest *r33c_member_package;
static const struct ndp_manifest *r33c_package_of(void *ctx)
{ (void)ctx;const struct ndis_miniport *m=ndis_services_adapter(&ns);return m && m->team_member?r33c_member_package:0; }
static void round33c_mixed_team(void)
{
    /* Both members of the second driver: its DriverEntry once, after the
     * first adapter runs, then each member's MiniportInitialize through its
     * own characteristics. */
    r33c_setup(true);
    uint32_t own_name=r30_wide("Intel(R) PRO/100 S Server Adapter");r30u.member[0].instance_string=own_name;
    r30_settle();
    struct ndis_miniport *m0=ndis_upper_member(&r30u,0),*m1=ndis_upper_member(&r30u,1),*reg=r30u.driver[0].registration;
    assert(mp.state==NDIS_MP_RUNNING && mp.chars.initialize==0x100000+INIT && h.state==NDIS_HOST_LIVE);
    assert(r33c_entries==1 && r33c_inits==2 && !strcmp(r33c_order,"EII") && r33c_args[0]==0x20d500 && r33c_args[1]==0x20d600);
    assert(reg && reg->state==NDIS_MP_REGISTERED && reg->entry_done && reg->wrapper==r33c_wrapper && reg->wrapper_open &&
           reg->unload==R30(D2_UNLOAD) && reg->driver_object==0x20d500 && reg->chars.initialize==R30(D2_INIT) && !reg->team_member);
    assert(m0 && m1 && m0->state==NDIS_MP_RUNNING && m1->state==NDIS_MP_RUNNING && m0->team_member && m1->team_member);
    assert(m0->chars.initialize==R30(D2_INIT) && m1->chars.initialize==R30(D2_INIT) && m0->driver_object==0x20d500 &&
           m0->adapter!=m1->adapter && m0->adapter!=reg->adapter && r30u.member[0].published && r30u.member[1].published);
    assert(!ndis_upper_members_initializing(&r30u));
    /* Its registration is made once: NdisMRegisterMiniport after DriverEntry fails. */
    uint32_t ca=ndis_nt_pool(&r,0,sizeof(chars),1),reg_args[3]={r33c_wrapper,ca,sizeof(chars)};assert(wr(0,ca,&chars,sizeof(chars)));
    assert(svc(NDIS_OP_NdisMRegisterMiniport,reg_args,3)==NDIS_FAILURE && h.state==NDIS_HOST_LIVE);
    /* Each member answers its own instance name (its own package's), the
     * first adapter the host's (none in the model). */
    uint32_t out=ndis_nt_pool(&r,0,8,1),qn[2]={out,m0->adapter};
    assert(svc(NDIS_OP_NdisMQueryAdapterInstanceName,qn,2)==NDIS_SUCCESS && r30_named(out,"Intel(R) PRO/100 S Server Adapter"));
    qn[1]=m1->adapter;assert(svc(NDIS_OP_NdisMQueryAdapterInstanceName,qn,2)==NDIS_FAILURE);
    /* A member reads its own package's INF defaults (view 5); the first
     * adapter reads the host's. */
    configuration.parameter_count=1;
    struct ndp_parameter *p=ndp_parameter_mut(&configuration,0);
    strcpy(p->key,"adapter/");strcpy(p->name,"Speed");p->type=NDP_STRING;p->bytes=3;strcpy((char *)p->data,"10");
    struct ndp_manifest *own=r33c_package("adapter/","Speed","100");r33c_member_package=own;
    written_reset();ns.ops.config_write=test_config_write;ns.ops.config_value=test_config_value;
    ns.ops.instance=r32h_instance;ns.ops.instance_package=r33c_package_of;
    uint32_t buf=ndis_nt_pool(&r,0,512,1),v[3];assert(buf);
    uint32_t member=r32h_open(buf,m0->config),first=r32h_open(buf,mp.config);
    assert(config_read_as(buf,member,"Speed",0,v)==NDIS_SUCCESS && v[1]==100);
    assert(config_read_as(buf,first,"Speed",0,v)==NDIS_SUCCESS && v[1]==10);
    assert(config_write_call(buf,member,"Speed",0,1000,0,0)==NDIS_SUCCESS && !strcmp(written[0].key,"@00:0c.0/adapter/"));
    assert(config_read_as(buf,member,"Speed",0,v)==NDIS_SUCCESS && v[1]==1000);
    assert(config_read_as(buf,first,"Speed",0,v)==NDIS_SUCCESS && v[1]==10);
    uint32_t close[1]={member};assert(!svc(NDIS_OP_NdisCloseConfiguration,close,1));
    close[0]=first;assert(!svc(NDIS_OP_NdisCloseConfiguration,close,1));
    written_reset();ns.ops.config_write=0;ns.ops.config_value=0;ns.ops.instance=0;ns.ops.instance_package=0;
    configuration.parameter_count=0;free(own);r33c_member_package=0;
    /* Disable/Enable of a member: MiniportInitialize again through its own
     * driver's characteristics; no second DriverEntry. */
    assert(ndis_upper_member_disable(&r30u,0,true));r30_settle();
    assert(m0->state==NDIS_MP_STOPPED && m0->halted && m1->state==NDIS_MP_RUNNING && mp.state==NDIS_MP_RUNNING);
    assert(ndis_upper_member_disable(&r30u,0,false));r30_settle();
    m0=ndis_upper_member(&r30u,0);
    assert(m0 && m0->state==NDIS_MP_RUNNING && m0->chars.initialize==R30(D2_INIT) && r33c_entries==1 && r33c_inits==3);
    /* The host's stop: the members halt first; the registrations go with the models. */
    assert(!ndis_upper_members_halt(&r30u));r30_settle();assert(ndis_upper_members_halt(&r30u));
    ndis_upper_release(&r30u);assert(r30_models==0);r32_member_mp=0;r32_member_context=0;
    /* A DriverEntry that fails, or that returns without registering a
     * miniport: its members' problem (Windows' code 37); the first adapter
     * and the host keep running and INIT is no longer held for them. */
    for(unsigned c=0;c<2;c++) {
        r33c_entry_fail=c==0;r33c_entry_silent=c==1;
        r33c_setup(false);r30_settle();
        reg=r30u.driver[0].registration;
        assert(r33c_entries==1 && !r33c_inits && reg && reg->state==NDIS_MP_STOPPED && reg->entry_failed);
        assert(r30u.member[0].driver_failed && !ndis_upper_member(&r30u,0) && h.state==NDIS_HOST_LIVE && mp.state==NDIS_MP_RUNNING);
        assert(!ndis_upper_members_initializing(&r30u));
        assert(ndis_upper_member_disable(&r30u,0,false));r30_settle();assert(r33c_entries==1 && !ndis_upper_member(&r30u,0));
        ndis_upper_release(&r30u);assert(r30_models==0);
    }
    r33c_entry_fail=r33c_entry_silent=false;
    /* A fault of the second driver stops the group's host: the host is the
     * isolation unit (its members and the first adapter go with it). */
    r33c_setup(false);r30_settle();
    reg=r30u.driver[0].registration;assert(reg && reg->entry_done && ndis_upper_member(&r30u,0));
    ndis_mp_fault(reg,"second-driver-fault");
    assert(h.state==NDIS_HOST_QUARANTINED && reg->state==NDIS_MP_FAILED);
    ndis_upper_release(&r30u);assert(r30_models==0);r32_member_mp=0;r32_member_context=0;
    puts("PASS NDIS round 33 mixed-driver team: a second miniport driver's DriverEntry once at its first member's turn "
         "(own DRIVER_OBJECT, wrapper, characteristics, unload handler), each member's MiniportInitialize through it, "
         "its own instance name and INF defaults, Disable/Enable without a second DriverEntry, a failed or empty "
         "DriverEntry kept to its members, a fault stopping the group");
}
/* (lead, round 33) A member driver's own service key in the NT registry view:
 * ZwOpenKey on its RegistryPath reaches its package's "service/" values (its
 * INF's), its writes go to "@<tag>/service/" (the first member's own record),
 * read back there; the host's own service view is unchanged beside it. */
#define OP_ZW_SET_VALUE_KEY 171u
static struct ndp_manifest *r33c_dword_package(const char *service,const char *key,const char *name,uint32_t value)
{
    const size_t total=sizeof(struct ndp_manifest)+sizeof(struct ndp_value)+4;
    struct ndp_manifest *m=calloc(1,total);assert(m);
    m->version=NDP_VERSION;m->size=(uint32_t)total;m->parameter_count=1;m->tail.value_pool=4;strcpy(m->service,service);
    struct ndp_value *values=(struct ndp_value *)NDP_TAIL_MUT(m);uint8_t *data=(uint8_t *)(values+1);
    strcpy(values[0].key,key);strcpy(values[0].name,name);values[0].type=NDP_DWORD;values[0].bytes=4;values[0].offset=0;
    memcpy(data,&value,4);return m;
}
static void round33c_member_service(void)
{
    mp_setup(false);memset(&configuration,0,sizeof(configuration));configuration.version=7;
    ns.parameters=CONFIG;config_sync();strcpy(config_record->service,"E1000");
    services=(struct ndis_nt_services){.runtime=&r,.veneer_base=0x500000,.parameters=config_record};
    struct ndp_manifest *e100=r33c_dword_package("E100B","service/Parameters","Mode",5);
    uint32_t buf=ndis_nt_pool(&r,0,1024,1),root,key,missing=0,result,v[8];assert(buf);
    const char *path="\\Registry\\Machine\\System\\CurrentControlSet\\Services\\E100B";
    assert(reg_open(buf,0,path,&missing)==0xc0000034u);                                  /* no member driver yet */
    services.member_service[0].parameters=e100;strcpy(services.member_service[0].prefix,"@00:04.0/service/");
    assert(reg_open(buf,0,"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\e100b",&root)==0 && root);
    assert(reg_open(buf,root,"Parameters",&key)==0 && key && reg_query(buf,key,"Mode",2,64,&result)==0 &&
           rd(0,buf+700,v,16) && v[1]==4 && v[3]==5);
    assert(reg_open(buf,0,"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\E100B\\Parameters",&missing)==0 && missing);
    assert(reg_open(buf,root,"\002",&missing)==0xc0000034u && reg_open(buf,root,"Nope",&missing)==0xc0000034u);
    /* ZwSetValueKey(Key, ValueName, TitleIndex, Type, Data, DataSize): its own record's key. */
    written_reset();services.config_write=test_config_write;services.config_value=test_config_value;
    uint8_t unicode[16];size_t produced,required;
    assert(ciuki_ansi_to_utf16(ciuki_system_ansi_page(),"Speed",5,unicode,sizeof(unicode),&produced,&required)==CIUKI_ANSI_OK);
    struct ndis_nt_string name={(uint16_t)produced,(uint16_t)produced,buf+600};uint32_t nine=9;
    assert(wr(0,buf+592,&name,8) && wr(0,buf+600,unicode,(unsigned)produced) && wr(0,buf+900,&nine,4));
    uint32_t set[6]={key,buf+592,0,4,buf+900,4};
    assert(nt_op(OP_ZW_SET_VALUE_KEY,set,6)==0 && written_count==1 && !strcmp(written[0].key,"@00:04.0/service/Parameters"));
    assert(reg_query(buf,key,"Speed",2,64,&result)==0 && rd(0,buf+700,v,16) && v[3]==9);
    /* The host's own service view beside it: its own keys, not the member driver's. */
    uint32_t own;
    assert(reg_open(buf,0,"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\E1000",&own)==0 &&
           reg_open(buf,own,"Parameters",&missing)==0xc0000034u && reg_query(buf,own,"Speed",2,64,&result)==0xc0000034u);
    assert(ndis_host_live(&h));
    written_reset();services.config_write=0;services.config_value=0;memset(services.member_service,0,sizeof(services.member_service));
    free(e100);configuration.parameter_count=0;
    puts("PASS NDIS round 33 member driver service key: its RegistryPath opens its own package's service values, "
         "its writes kept in its first member's own record and read back, the host's service view unchanged");
}
