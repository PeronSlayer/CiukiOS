/* fx-ndis round 33 (lead decision 4) in the production native_ndis.c:
 * (4b) per-device settings records: a team member's written values
 * ("@<bus>:<dev>.<fn>/" keys) are its own package's record, stored without
 * the tag as a host of that device alone stores them and read back with it;
 * the host's own values stay in the host package's record; across a
 * simulated reboot each device keeps its own values, also when the team's
 * first adapter changes; a round-32 record holding a member's tagged values
 * in the host's record moves them; two hosts of one INF (one package per
 * device) keep separate values. (4a) the members' other drivers' unload
 * handlers, each with its own DRIVER_OBJECT, before the host's own.
 * Included by native_test.c. SPDX-License-Identifier: GPL-2.0-only */
static struct ndis_native r33_host,r33_reboot,r33_swapped,r33_legacy,r33_alone_a,r33_alone_b,r33_alone_c,r33_join;
static char r33_keys[8][NDIS_CONFIG_KEY+NDIS_CONFIG_NAME];static unsigned r33_key_count;
static int r33_entry(void *ctx,const struct ndis_config_entry *e)
{ (void)ctx;if(r33_key_count<8) snprintf(r33_keys[r33_key_count],sizeof(r33_keys[0]),"%s|%s",e->key,e->name);r33_key_count++;return 1; }
static int r33_list(void *ctx,unsigned i,struct ndis_config_entry *e)
{ const struct ndis_config_entry *list=ctx;if(!list[i].key) return 0;*e=list[i];return 1; }
static uint32_t r33_dword(struct ndis_native *h,const char *key,const char *name)
{
    struct ndp_value_view v;
    for(unsigned i=0;ndis_native_config_value(h,i,&v);i++) if(!strcmp(v.key,key) && !strcmp(v.name,name)) {
        uint32_t x;assert(v.bytes==4);memcpy(&x,v.data,4);return x;
    }
    return UINT32_MAX;
}
static void r33_shape(struct ndis_native *h,unsigned first,int member)
{
    h->pci=(struct pci_func){.dev=(uint8_t)first};h->member_count=member<0?0:1;
    if(member>=0) h->member[0].pci=(struct pci_func){.dev=(uint8_t)member};
}
/* A record of one part into out (bytes), its entries listed in r33_keys. */
static size_t r33_record(struct ndis_native *h,unsigned part,const uint8_t seal[32],uint8_t *out,size_t cap)
{
    size_t bytes=0;assert(ndis_native_config_record_part(h,part,seal,out,cap,&bytes));
    r33_key_count=0;assert(ndis_config_decode(out,bytes,seal,0,r33_entry,0));return bytes;
}
static void round33_member_records(void)
{
    const uint8_t seal3[32]={0x33},seal4[32]={0x34};
    static uint8_t rec3[2048],rec4[2048];size_t bytes3=0,bytes4=0;
    /* The team: 00:03.0 leads (package e1000-00-03-0), 00:04.0 is its member (e100b-00-04-0). */
    r33_shape(&r33_host,3,4);
    char tag[16];ndis_native_member_tag(&r33_host.member[0].pci,tag);assert(!strcmp(tag,"@00:04.0"));
    assert(!ndis_native_config_write(&r33_host,"adapter/","Speed",NDP_DWORD,4,copy_fill,"d\0\0\0"));          /* the first adapter's */
    assert(!ndis_native_config_write(&r33_host,"@00:04.0/adapter/","Speed",NDP_DWORD,4,copy_fill,"\n\0\0\0"));  /* the member's */
    assert(!ndis_native_config_write(&r33_host,"@00:04.0/adapter/Ndi","Mode",NDP_DWORD,4,copy_fill,"\2\0\0\0"));
    assert(!ndis_native_config_write(&r33_host,"@00:09.0/adapter/","Kept",NDP_DWORD,4,copy_fill,"\7\0\0\0"));  /* not in this host */
    assert(r33_host.config_sequence==2 && r33_host.config_member_sequence[0]==2 && !r33_host.config_bus_sequence);
    assert(ndis_native_config_part_sequence(&r33_host,NDIS_CONFIG_PART_MEMBER(0),false)==2);
    /* Each device's record: the host's own values (and the unknown tag, kept);
     * the member's values without its tag, as its own host would store them. */
    bytes3=r33_record(&r33_host,NDIS_CONFIG_PART_OWN,seal3,rec3,sizeof(rec3));
    assert(r33_key_count==2 && !strcmp(r33_keys[0],"adapter/|Speed") && !strcmp(r33_keys[1],"@00:09.0/adapter/|Kept"));
    bytes4=r33_record(&r33_host,NDIS_CONFIG_PART_MEMBER(0),seal4,rec4,sizeof(rec4));
    assert(r33_key_count==2 && !strcmp(r33_keys[0],"adapter/|Speed") && !strcmp(r33_keys[1],"adapter/Ndi|Mode"));
    assert(!ndis_native_config_record_part(&r33_host,NDIS_CONFIG_PARTS,seal4,rec4,sizeof(rec4),&bytes4) && bytes4);
    /* Simulated reboot, the same team: each record comes back to its own adapter. */
    r33_shape(&r33_reboot,3,4);
    assert(ndis_native_config_restore_part(&r33_reboot,NDIS_CONFIG_PART_MEMBER(0),seal4,rec4,bytes4) &&
           ndis_native_config_restore_part(&r33_reboot,NDIS_CONFIG_PART_OWN,seal3,rec3,bytes3));
    assert(r33_dword(&r33_reboot,"adapter/","Speed")==100 && r33_dword(&r33_reboot,"@00:04.0/adapter/","Speed")==10 &&
           r33_dword(&r33_reboot,"@00:04.0/adapter/Ndi","Mode")==2 && r33_dword(&r33_reboot,"@00:09.0/adapter/","Kept")==7);
    assert(r33_reboot.config_sequence==2 && r33_reboot.config_persisted==2 &&
           r33_reboot.config_member_sequence[0]==2 && r33_reboot.config_member_persisted[0]==2);   /* nothing to store again */
    /* A member record of a host without that member is refused (no part to read it into). */
    assert(!ndis_native_config_restore_part(&r33_alone_a,NDIS_CONFIG_PART_MEMBER(0),seal4,rec4,bytes4));
    /* Reboot with the first adapter changed (00:04.0 leads, 00:03.0 is its
     * member): no inheritance, each device reads its own values. */
    r33_shape(&r33_swapped,4,3);
    assert(ndis_native_config_restore_part(&r33_swapped,NDIS_CONFIG_PART_MEMBER(0),seal3,rec3,bytes3) &&
           ndis_native_config_restore_part(&r33_swapped,NDIS_CONFIG_PART_OWN,seal4,rec4,bytes4));
    assert(r33_dword(&r33_swapped,"adapter/","Speed")==10 && r33_dword(&r33_swapped,"adapter/Ndi","Mode")==2 &&
           r33_dword(&r33_swapped,"@00:03.0/adapter/","Speed")==100 && r33_dword(&r33_swapped,"@00:03.0/@00:09.0/adapter/","Kept")==7);
    /* Its stores give each device the same record as before (the unknown tag kept verbatim). */
    uint8_t again[2048];
    r33_record(&r33_swapped,NDIS_CONFIG_PART_MEMBER(0),seal3,again,sizeof(again));
    assert(r33_key_count==2 && !strcmp(r33_keys[0],"adapter/|Speed") && !strcmp(r33_keys[1],"@00:09.0/adapter/|Kept"));
    r33_record(&r33_swapped,NDIS_CONFIG_PART_OWN,seal4,again,sizeof(again));
    assert(r33_key_count==2 && !strcmp(r33_keys[0],"adapter/|Speed") && !strcmp(r33_keys[1],"adapter/Ndi|Mode"));
    /* The device alone again (no team): its own record, its own values. */
    r33_shape(&r33_alone_a,4,-1);
    assert(ndis_native_config_restore_part(&r33_alone_a,NDIS_CONFIG_PART_OWN,seal4,rec4,bytes4) &&
           r33_dword(&r33_alone_a,"adapter/","Speed")==10 && r33_dword(&r33_alone_a,"adapter/Ndi","Mode")==2);
    /* Two hosts of one INF (two devices, one package each, as the importer
     * names packages per device): separate records, separate values across
     * a reboot; a record of the other device's package is refused (seal). */
    r33_shape(&r33_alone_b,5,-1);
    const uint8_t seal5[32]={0x35};uint8_t rec5[512];size_t bytes5=0;
    assert(!ndis_native_config_write(&r33_alone_b,"adapter/","Speed",NDP_DWORD,4,copy_fill,"\3\0\0\0"));
    assert(ndis_native_config_record_part(&r33_alone_b,NDIS_CONFIG_PART_OWN,seal5,rec5,sizeof(rec5),&bytes5));
    r33_shape(&r33_alone_c,5,-1);                                     /* its reboot */
    assert(!ndis_native_config_restore_part(&r33_alone_c,NDIS_CONFIG_PART_OWN,seal4,rec5,bytes5));
    assert(ndis_native_config_restore_part(&r33_alone_c,NDIS_CONFIG_PART_OWN,seal5,rec5,bytes5) &&
           r33_dword(&r33_alone_c,"adapter/","Speed")==3 && r33_dword(&r33_alone_a,"adapter/","Speed")==10);
    /* Migration: a round-32 team record (the host package's record holding
     * the member's "@<tag>/" values and, after a first-adapter change, the
     * host's own function's tagged values). The member's own record wins
     * when both hold a value; the moved values are stored again in their
     * own records and leave the host's. */
    const struct ndis_config_entry legacy[5]={{"adapter/","Speed",NDP_DWORD,4,(const uint8_t *)"d\0\0\0"},
        {"@00:04.0/adapter/","Speed",NDP_DWORD,4,(const uint8_t *)"\x2a\0\0\0"},
        {"@00:04.0/adapter/","Duplex",NDP_DWORD,4,(const uint8_t *)"\1\0\0\0"},
        {"@00:03.0/adapter/","Wake",NDP_DWORD,4,(const uint8_t *)"\5\0\0\0"}};
    uint8_t old[1024];size_t old_bytes=0;
    assert(ndis_config_encode(old,sizeof(old),9,seal3,r33_list,(void *)legacy,&old_bytes));
    r33_shape(&r33_legacy,3,4);
    assert(ndis_native_config_restore_part(&r33_legacy,NDIS_CONFIG_PART_MEMBER(0),seal4,rec4,bytes4) &&
           ndis_native_config_restore_part(&r33_legacy,NDIS_CONFIG_PART_OWN,seal3,old,old_bytes));
    assert(r33_dword(&r33_legacy,"@00:04.0/adapter/","Speed")==10 && r33_dword(&r33_legacy,"@00:04.0/adapter/","Duplex")==1 &&
           r33_dword(&r33_legacy,"adapter/","Wake")==5 && r33_dword(&r33_legacy,"@00:03.0/adapter/","Wake")==UINT32_MAX);
    assert(r33_legacy.config_sequence!=r33_legacy.config_persisted &&
           r33_legacy.config_member_sequence[0]!=r33_legacy.config_member_persisted[0]);
    r33_record(&r33_legacy,NDIS_CONFIG_PART_OWN,seal3,again,sizeof(again));
    assert(r33_key_count==2 && !strcmp(r33_keys[0],"adapter/|Speed") && !strcmp(r33_keys[1],"adapter/|Wake"));
    r33_record(&r33_legacy,NDIS_CONFIG_PART_MEMBER(0),seal4,again,sizeof(again));
    assert(r33_key_count==3);
    /* A key at the bound a host keeps (127-byte registry path in the service
     * view) reads back whole into a member's part (NDIS_CONFIG_KEY 148). */
    char longest[136];memcpy(longest,"service/",8);memset(longest+8,'k',127);longest[135]=0;
    const struct ndis_config_entry wide[2]={{longest,"Long",NDP_DWORD,4,(const uint8_t *)"\4\0\0\0"}};
    uint8_t wide_record[512];size_t wide_bytes=0;
    assert(ndis_config_encode(wide_record,sizeof(wide_record),1,seal4,r33_list,(void *)wide,&wide_bytes));
    r33_shape(&r33_join,3,4);
    assert(ndis_native_config_restore_part(&r33_join,NDIS_CONFIG_PART_MEMBER(0),seal4,wide_record,wide_bytes));
    r33_record(&r33_join,NDIS_CONFIG_PART_MEMBER(0),seal4,again,sizeof(again));
    assert(r33_key_count==1 && !strncmp(r33_keys[0],longest,135) && !strcmp(r33_keys[0]+135,"|Long"));
    puts("PASS round 33 per-device records: a team member's values in its own package's record (untagged), the host's in "
         "its own, each device's values back after a reboot and after a first-adapter change, two hosts of one INF apart, "
         "a round-32 record's tagged values moved to their own records, keys at the host's bound kept whole");
}
/* (4a) The members' other drivers unload after their adapters, before the host's own driver. */
static void round33_member_driver_unload(void)
{
    struct ndis_miniport saved=n.miniport;static struct ndis_miniport reg2,reg3;
    n.miniport.state=NDIS_MP_STOPPED;n.miniport.halted=true;n.miniport.unload=0x101200;n.miniport.driver_object=0x55000;
    n.ndis.component_count=0;
    reg2=(struct ndis_miniport){.state=NDIS_MP_REGISTERED,.entry_done=true,.unload=0x101700,.driver_object=0x58000};
    reg3=(struct ndis_miniport){.state=NDIS_MP_STOPPED,.entry_failed=true,.unload=0x101800,.driver_object=0x59000};
    const bool upper_live=n.upper.live;const unsigned drivers=n.upper.driver_count;
    n.upper.live=true;n.upper.member_count=0;n.upper.driver_count=2;
    n.upper.driver[0]=(struct ndis_upper_driver){.registration=&reg2,.live=true};
    n.upper.driver[1]=(struct ndis_upper_driver){.registration=&reg3,.live=true};   /* its DriverEntry failed: no unload */
    unload_graph();n.module_unload[0]=n.module_unload[1]=0;now=1000;
    assert(ndis_native_unload(&n,now)==-EAGAIN && unload_answer(0,1)==(0x58000u^0x101700u));
    assert(ndis_native_unload(&n,now)==-EAGAIN && unload_answer(0,1)==(0x55000u^0x101200u));
    assert(!ndis_native_unload(&n,now) && !n.host.count && ndis_host_live(&n.host));
    memset(n.upper.driver,0,sizeof(n.upper.driver));n.upper.driver_count=drivers;n.upper.live=upper_live;
    n.miniport=saved;n.unload_phase=0;
    puts("PASS round 33 member drivers unload: each other driver's unload handler with its own DRIVER_OBJECT after its "
         "adapters and before the host's own driver, none after a failed DriverEntry");
}
/* A team member's function is busy while its group's host runs (its
 * package is that host's): the SYSTEM store's update and removal of the
 * member's package go through the group (round 32 named it; round 33 makes
 * the store see it). */
static void round33_member_busy(void)
{
    const struct pci_func member={.bus=0,.dev=9,.fn=0},stranger={.bus=0,.dev=10,.fn=0};
    const unsigned count=n.member_count;const struct ndis_native_member kept=n.member[0];
    assert(adapters[0]==&n && ndis_package_busy(&n.pci) && !ndis_package_busy(&member) && !ndis_package_busy(&stranger));
    n.member_count=1;n.member[0].pci=member;
    assert(ndis_package_busy(&member) && !ndis_package_busy(&stranger));
    n.member[0]=kept;n.member_count=count;
    puts("PASS round 33 member packages busy with their group's host");
}
/* (lead, round 33) A member driver whose DriverEntry returned a failure
 * status is unloaded as Windows unloads it (IopInitializeDriverModule drops
 * the DRIVER_OBJECT, IopDeleteDriver unloads the image at its last
 * reference; no DriverUnload): its image joins the held images, kept while
 * a device object its DriverEntry created exists, released (DllUnload walk,
 * DRIVER_OBJECT forgotten) once none does. A DriverEntry that returned
 * success without registering keeps its image (the driver loaded). */
static void round33_member_driver_release(void)
{
    const enum task_state state=task.state;const bool upper_live=n.upper.live;const unsigned drivers=n.upper.driver_count;
    now=9500;task.state=T_BLOCKED;
    held_reset();held_graph();memset(n.ndis.component,0,sizeof(n.ndis.component));n.ndis.component_count=0;
    static struct ndis_miniport reg;
    reg=(struct ndis_miniport){.state=NDIS_MP_STOPPED,.entry_failed=true,.entry_status=0};
    n.upper.live=true;n.upper.driver_count=1;
    n.upper.driver[0]=(struct ndis_upper_driver){.registration=&reg,.entry=0x140100,.driver_object=0x56000,.live=true};
    ndis_native_member_drivers_poll(&n);assert(!n.held[0].live && !n.upper.driver[0].released && n.modules[2]);
    reg.entry_status=0xc0000001u;reg.lifecycle=7;                       /* its result not taken yet */
    ndis_native_member_drivers_poll(&n);assert(!n.held[0].live && !n.upper.driver[0].released);
    reg.lifecycle=0;ndis_native_member_drivers_poll(&n);
    assert(n.upper.driver[0].released && n.held[0].live && n.held[0].driver==0x56000 && !n.held[0].unload && n.held[0].module==2);
    assert(strstr(last_log,"DriverEntry failed (c0000001)"));
    /* A device object its DriverEntry created keeps the image; no routine is called. */
    assert(!ndis_native_held_poll(&n,now) && n.modules[2] && !n.host.count);
    /* The device goes: MmUnloadSystemImage (the walk unloads A, only it imported), the DRIVER_OBJECT forgotten. */
    n.services.device[0].live=false;
    assert(ndis_native_held_poll(&n,now)==-EAGAIN && unload_answer(0,0)==0x101300);
    task.state=T_READY;assert(ndis_native_held_poll(&n,now)==-EAGAIN && n.modules[2]);         /* between two host calls only */
    task.state=T_BLOCKED;assert(!ndis_native_held_poll(&n,now) && !ndis_native_held_busy(&n));
    assert(!n.modules[2] && !n.modules[1] && n.modules[0] && !n.held[0].live && !n.services.driver[0]);
    assert(strstr(last_log,"held driver image was unloaded"));
    ndis_native_member_drivers_poll(&n);assert(!n.held[0].live);         /* once */
    held_reset();memset(n.upper.driver,0,sizeof(n.upper.driver));n.upper.driver_count=drivers;n.upper.live=upper_live;
    task.state=state;
    puts("PASS round 33 failed member driver unloaded: no DriverUnload, the image held while its device object exists, "
         "then released with the DllUnload walk; kept after a DriverEntry that only registered nothing");
}
