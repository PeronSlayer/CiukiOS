/* fx-ndis round 32: the devnode tree (bus.c, bus.h "Round 32"), included by
 * miniport_test.c after the round 25-28 bus models. A model function bus
 * driver A (the PCI function's bus package) reports C0 and C1; C0 is itself
 * a bus whose function driver is a second bus package B (its own
 * DRIVER_OBJECT, DriverEntry once, AddDevice on C0's PDO); B reports the
 * grandchildren G0 (a network device: the NDIS child package's ID) and G1
 * (no driver installed). Every routine is the emulated drivers' (r32_run),
 * through the same host services and queue as the round 25 model.
 * SPDX-License-Identifier: GPL-2.0-only */
#define R32_UNLOAD (0x100000u+DPC+0x20u)
#define R32_NET "R32\\NET_0001"
static struct {
    uint32_t a,b,bpath,afdo,bfdo,c0,c1,g[3];
    bool a_in,b_in,b_entry_fail,b_add_fail,report_self,report_fdo,drop_g1,add_g2,g0_start_fail,b_report_c1;
    unsigned b_entries,b_adds,a_unloads,b_unloads,a_relations,b_relations;
    char veto;                       /* the devnode whose stack vetoes QUERY_REMOVE ('c', 'g'...; 0 none) */
    /* fx-ndis round 33 (agent B): a removal relation ('r', a device object
     * of A's that is no devnode) reported by devnode rel_from; rel_devnode:
     * report that devnode's PDO instead ('d' C1); a second child-bus driver
     * B2 (its own DRIVER_OBJECT b2, FDO b2fdo) that reports grandchild J;
     * C0 with a second hardware ID ("R32\GENERIC"). */
    uint32_t rel,b2,b2fdo,j;
    char rel_from,rel_devnode;
    bool b2_in,c0_two_ids,j_net;                 /* j_net: J is the network device (R32_NET) */
    unsigned b2_entries,b2_adds,b2_relations,b2_unloads;
    char seq[96];unsigned seqn;      /* removal IRPs: op ('q' query, 'x' cancel, 's' surprise, 'r' remove), devnode */
    char ids[16];unsigned idn;       /* the devnodes whose device ID was queried, in order */
} m32;
static uint8_t r32_boot[52];
static void r32_seq(char op,char dev) { if(m32.seqn+2<sizeof(m32.seq)) { m32.seq[m32.seqn++]=op;m32.seq[m32.seqn++]=dev;m32.seq[m32.seqn]=0; } }
/* The devnode a stack belongs to ('a' the function, 'c' C0 through B's FDO too). */
static char r32_name(uint32_t d)
{
    return d==m32.afdo?'a':d==m32.bfdo || d==m32.c0 || (m32.b2fdo && d==m32.b2fdo)?'c':d==m32.c1?'d':d==m32.g[0]?'g':d==m32.g[1]?'h':
           d==m32.g[2]?'i':m32.rel && d==m32.rel?'r':m32.j && d==m32.j?'j':'?';
}
static uint32_t r32_pdo(uint32_t driver)
{
    uint32_t p=r23_device(driver,0x10,0,0x17,0),f;
    assert(rd(0,p+0x1c,&f,4));f&=~0x80u;assert(wr(0,p+0x1c,&f,4));return p;
}
static uint32_t r32_fdo(uint32_t driver,uint32_t pdo)
{
    uint32_t fdo=r23_device(driver,0x40,0,0x2a,0),a2[2]={fdo,pdo},f;assert(nt_op(R23_ATTACH,a2,2)==pdo);
    assert(rd(0,fdo+0x1c,&f,4));f&=~0x80u;assert(wr(0,fdo+0x1c,&f,4));return fdo;
}
/* A DEVICE_RELATIONS in pool; each object referenced for the PnP manager. */
static uint32_t r32_relations(const uint32_t *list,unsigned n)
{
    uint32_t body[8]={n};assert(n<8);
    for(unsigned i=0;i<n;i++) { body[1+i]=list[i];assert(nt_op(45,&body[1+i],1)>=1); }
    uint32_t rel=ndis_nt_pool(&r,0,4+4*n,0x53);assert(rel && wr(0,rel,body,4+4*n));return rel;
}
static void r32_entry(uint32_t object)
{
    uint32_t dispatch=R25_ROUTINE,extension,add=R25_ROUTINE,unload=R32_UNLOAD;
    assert(wr(0,object+0x38+0x1b*4,&dispatch,4) && rd(0,object+0x18,&extension,4) && wr(0,extension+4,&add,4) &&
           wr(0,object+0x34,&unload,4));
}
static void r32_run(void)
{
    if(!bq.queued || bq.done) return;
    uint32_t status=0;
    if(!m32.b && host.bus.driver_count) m32.b=host.bus.drivers[0].object;   /* B's DRIVER_OBJECT, made by the PnP manager */
    if(!m32.b2 && host.bus.driver_count>1) m32.b2=host.bus.drivers[1].object; /* round 33: B2's */
    if(bq.routine==R32_UNLOAD) {
        if(bq.args[0]==m32.a) m32.a_unloads++;else if(m32.b2 && bq.args[0]==m32.b2) m32.b2_unloads++;
        else { assert(bq.args[0]==m32.b);m32.b_unloads++; }
        bq.status=0;bq.done=true;return;
    }
    if(m32.b2 && bq.args[0]==m32.b2) {                                   /* round 33: B2's DriverEntry, then AddDevice */
        if(!m32.b2_in) { m32.b2_in=true;m32.b2_entries++;r32_entry(m32.b2); }
        else { m32.b2_adds++;assert(bq.args[1]==m32.c0);m32.b2fdo=r32_fdo(m32.b2,m32.c0); }
        bq.status=0;bq.done=true;return;
    }
    if(bq.routine==ndis_nt_invalid_request(&services)) { r25_complete(bq.args[1],0xc0000010u,0);bq.status=0xc0000010u;bq.done=true;return; }
    const uint32_t x=bq.args[0],y=bq.args[1];
    if((x==m32.a && !m32.a_in) || (m32.b && x==m32.b && !m32.b_in)) {   /* DriverEntry(DriverObject, RegistryPath) */
        if(x==m32.b) {
            m32.b_entries++;m32.bpath=y;
            if(m32.b_entry_fail) { bq.status=0xc0000001u;bq.done=true;return; }
            m32.b_in=true;
        } else m32.a_in=true;
        r32_entry(x);
    } else if(x==m32.a) { assert(y==r21_pdo);m32.afdo=r32_fdo(m32.a,r21_pdo); }      /* AddDevice */
    else if(m32.b && x==m32.b) {
        m32.b_adds++;assert(y==m32.c0);
        if(m32.b_add_fail) status=0xc0000001u;else m32.bfdo=r32_fdo(m32.b,m32.c0);
    } else {
        const uint32_t device=x,irp=y;uint32_t cur,preset,info;uint8_t st[0x24];
        assert(rd(0,irp+0x60,&cur,4) && rd(0,cur,st,0x24) && st[0]==0x1b && pe_u32(st+0x14)==device);
        assert(rd(0,irp+0x18,&preset,4) && rd(0,irp+0x1c,&info,4));
        const uint8_t minor=st[1];const uint32_t p0=pe_u32(st+4);const char n=r32_name(device);
        assert(n!='?');
        if(minor==0x01) { r32_seq('q',n);status=n==m32.veto?0xc0000001u:0;r25_complete(irp,status,0); }
        else if(minor==0x03) { r32_seq('x',n);r25_complete(irp,0,0); }
        else if(minor==0x17) { r32_seq('s',n);r25_complete(irp,0,0); }
        else if(minor==0x02) {                                          /* REMOVE: an FDO detaches and goes; a PDO stays */
            r32_seq('r',n);
            if(device==m32.afdo) { assert(nt_op(R23_DETACH,&r21_pdo,1)==0);r25_complete(irp,0,0);assert(nt_op(R23_DELETE_DEVICE,&m32.afdo,1)==0); }
            else if(device==m32.bfdo) { assert(nt_op(R23_DETACH,&m32.c0,1)==0);r25_complete(irp,0,0);assert(nt_op(R23_DELETE_DEVICE,&m32.bfdo,1)==0);m32.bfdo=0; }
            else if(m32.b2fdo && device==m32.b2fdo) {
                assert(nt_op(R23_DETACH,&m32.c0,1)==0);r25_complete(irp,0,0);assert(nt_op(R23_DELETE_DEVICE,&m32.b2fdo,1)==0);m32.b2fdo=0;
            } else r25_complete(irp,0,0);
        } else if(minor==0x13) {                                        /* QUERY_ID: device, hardware, instance */
            const char *id=device==m32.c0?"R32\\CHILDBUS":device==m32.c1?"R32\\LEAF":device==m32.g[0] || (m32.j_net && device==m32.j)?R32_NET:
                           device==m32.g[1]?"R32\\NODRIVER":"R32\\NEWDEV";
            const char *instance=device==m32.c0 || device==m32.g[0]?"0":device==m32.c1 || device==m32.g[1]?"1":"2";
            uint32_t text=p0==0 || p0==1?r25_multi(id,p0==1 && device==m32.c0 && m32.c0_two_ids?"R32\\GENERIC":0):
                          p0==3?r25_multi(instance,0):0;
            if(p0==0 && m32.idn+1<sizeof(m32.ids)) { m32.ids[m32.idn++]=n;m32.ids[m32.idn]=0; }
            if(text) { status=0;r25_complete(irp,0,text); } else { status=preset;r25_complete(irp,preset,0); }
        } else if(minor==0x0a && device==m32.g[0]) {                    /* G0's boot configuration */
            uint32_t at=ndis_nt_pool(&r,0,sizeof(r32_boot),0x59);assert(at && wr(0,at,r32_boot,sizeof(r32_boot)));status=0;r25_complete(irp,0,at);
        } else if(minor==0x0d) { status=preset;r25_complete(irp,preset,info); }   /* FILTER: the list as it is */
        else if(minor==0x00) {
            status=device==m32.g[0] && m32.g0_start_fail?0xc0000182u:0;r25_complete(irp,status,0);
        } else if(minor==0x07 && p0==3 && n==m32.rel_from) {             /* round 33: RemovalRelations */
            uint32_t list[1];
            if(m32.rel_devnode=='d') list[0]=m32.c1;
            else { if(!m32.rel) m32.rel=r32_pdo(m32.a);list[0]=m32.rel; }
            status=0;r25_complete(irp,0,r32_relations(list,1));
        } else if(minor==0x07 && p0==0 && m32.b2fdo && device==m32.b2fdo) {   /* round 33: B2's BusRelations: J */
            m32.b2_relations++;if(!m32.j) m32.j=r32_pdo(m32.b2);
            uint32_t list[1]={m32.j};status=0;r25_complete(irp,0,r32_relations(list,1));
        } else if(minor==0x07 && p0==0 && (device==m32.afdo || device==m32.bfdo)) {   /* BusRelations */
            uint32_t list[6];unsigned k=0;
            if(device==m32.afdo) {
                m32.a_relations++;
                if(!m32.c0) { m32.c0=r32_pdo(m32.a);m32.c1=r32_pdo(m32.a); }
                list[k++]=m32.c0;list[k++]=m32.c1;
            } else {
                m32.b_relations++;
                if(!m32.g[0]) { m32.g[0]=r32_pdo(m32.b);m32.g[1]=r32_pdo(m32.b); }
                list[k++]=m32.g[0];
                if(!m32.drop_g1) list[k++]=m32.g[1];
                if(m32.add_g2) { if(!m32.g[2]) m32.g[2]=r32_pdo(m32.b);list[k++]=m32.g[2]; }
                if(m32.report_self) list[k++]=m32.c0;                   /* its own PDO: already a devnode */
                if(m32.b_report_c1) list[k++]=m32.c1;                   /* another branch's devnode */
                if(m32.report_fdo) list[k++]=m32.bfdo;                  /* an FDO: not a PDO */
            }
            status=0;r25_complete(irp,0,r32_relations(list,k));
        } else { status=preset;r25_complete(irp,preset,0); }            /* not handled: the status stays */
    }
    bq.status=status;bq.done=true;
}
static int r32_drive(const char *id)
{
    for(unsigned i=0;i<1024;i++) { int v=ndis_bus_host_poll(&host,0,id);if(v!=-EAGAIN) return v;if(!bq.queued) return v;r32_run(); }
    return -EAGAIN;
}
static int r32_up(const char *id)
{
    int v=r32_drive(id);
    if(v || host.state!=NDIS_BUS_HOST_ENUMERATED || host.child==NDIS_BUS_NO_CHILD) return v;
    assert(ndis_bus_host_attach(&host) && ndis_bus_host_child_start(&host));
    return r32_drive(id);
}
static int r32_service(void)
{
    for(unsigned i=0;i<1024;i++) { int v=ndis_bus_host_service(&host,0);if(v!=-EAGAIN) return v;if(!bq.queued) return v;r32_run(); }
    return -EAGAIN;
}
static int r32_remove(void)
{
    for(unsigned i=0;i<1024;i++) { int v=ndis_bus_host_remove_poll(&host,0);if(v!=-EAGAIN) return v;if(!bq.queued || bq.done) return v;r32_run(); }
    return -EAGAIN;
}
static void r32_setup(bool child_bus)
{
    r21_setup();r.device_pdo=r.device_fdo=0;memset(&bq,0,sizeof(bq));memset(&dv,0,sizeof(dv));memset(&m32,0,sizeof(m32));rb=&host.bus;
    uint8_t partial[64];unsigned n=irp_resources(0,partial,sizeof(partial));
    assert(ndis_bus_host_begin(&host,&services,&ns,&r25_ops,0x100000,0x10000,R25_ROUTINE,"abus",partial,n,0));
    m32.a=host.driver;r21_pdo=host.pdo;
    if(child_bus) assert(ndis_bus_add_driver(&host.bus,"R32\\CHILDBUS",0x100000,0x10000,R25_ROUTINE,"cbus","Model Child Bus")==0);
}
/* The devnode table index of a model PDO. */
static unsigned r32_at(uint32_t pdo)
{ for(unsigned k=0;k<host.bus.children;k++) if(host.bus.child[k].pdo==pdo && !host.bus.child[k].removed) return k;return NDIS_BUS_NO_CHILD; }
static void round32_bus_tree(unsigned *faults)
{
    memset(r32_boot,0,sizeof(r32_boot));
    r26_le32(r32_boot,1);r26_le32(r32_boot+4,5);r26_le16(r32_boot+12,1);r26_le16(r32_boot+14,1);r26_le32(r32_boot+16,2);
    r32_boot[20]=1;r32_boot[21]=1;r26_le16(r32_boot+22,1);r26_le32(r32_boot+24,0x3000);r26_le32(r32_boot+32,0x20);
    r32_boot[36]=2;r32_boot[37]=3;r26_le32(r32_boot+40,11);r26_le32(r32_boot+44,11);r26_le32(r32_boot+48,0xffffffffu);
    ndis_bus_release(&host.bus);const unsigned blocks=r30_bus_blocks;   /* what earlier cases left in the record */
    /* 1. The tree: A's children C0 and C1 initialized, then the walk: B's
     * DriverEntry (RegistryPath its service key), AddDevice on C0, START,
     * BusRelations; G0 and G1 initialized before the walk goes into them;
     * then C1 (no bus package). The network child is G0, a grandchild. */
    r32_setup(true);
    assert(r32_drive(R32_NET)==0 && host.state==NDIS_BUS_HOST_ENUMERATED && host.bus.phase==NDIS_BUS_ENUMERATED);
    assert(m32.b_entries==1 && m32.b_adds==1 && m32.a_relations==1 && m32.b_relations==1 && !strcmp(m32.ids,"cdgh"));
    struct ndis_nt_string path;
    assert(rd(0,m32.bpath,&path,8) && r23_wide_at(path.buffer,"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\cbus"));
    const unsigned c0=r32_at(m32.c0),c1=r32_at(m32.c1),g0=r32_at(m32.g[0]),g1=r32_at(m32.g[1]);
    assert(c0==0 && c1==1 && g0==2 && g1==3 && host.bus.children==4);
    const struct ndis_bus_child *k=host.bus.child;
    assert(!k[c0].parent && !k[c1].parent && k[g0].parent==c0+1 && k[g1].parent==c0+1 && k[c0].depth==1 && k[g0].depth==2);
    assert(k[c0].driver==1 && k[c0].added && k[c0].started && k[c0].enumerated && k[c0].grandchildren==2 && !k[c0].problem);
    assert(!k[c1].driver && !k[c1].started && !k[g0].driver && !k[g1].driver && host.bus.drivers[0].state==NDIS_BUS_DRIVER_ENTERED &&
           host.bus.drivers[0].devices==1 && host.bus.drivers[0].object==m32.b);
    /* The PnP manager's order: C0, its children G0 and G1, then C1. */
    unsigned walk[5],w=0;
    for(unsigned i=ndis_bus_preorder_next(&host.bus,NDIS_BUS_NO_CHILD);i!=NDIS_BUS_NO_CHILD && w<5;i=ndis_bus_preorder_next(&host.bus,i)) walk[w++]=i;
    assert(w==4 && walk[0]==c0 && walk[1]==g0 && walk[2]==g1 && walk[3]==c1);
    assert(host.child==g0 && host.child_problem==0);
    /* 2. NDIS on the grandchild: AddDevice on G0's PDO, its START from its
     * boot configuration, the miniport bound to it, the bus host ready. */
    assert(ndis_bus_host_attach(&host) && ndis_bus_host_child_start(&host) && r32_drive(R32_NET)==0 && host.state==NDIS_BUS_HOST_READY);
    assert(r.device_child==m32.g[0] && services.child.pdo==m32.g[0] && !strcmp(services.child.device_id,R32_NET) &&
           host.bus.child[g0].started && host.bus.child[g0].resource_bytes==sizeof(r32_boot));
    /* 3. Re-enumeration (IoInvalidateDeviceRelations): every started bus is
     * queried, the function's first; G1 departs (surprise removal), G2
     * arrives below C0 and is initialized; the bound G0 and the buses stay. */
    m32.drop_g1=true;m32.add_g2=true;services.relations|=1u;m32.seqn=0;m32.seq[0]=0;m32.idn=0;m32.ids[0]=0;
    assert(r32_service()==0 && !host.child_gone && host.state==NDIS_BUS_HOST_READY && m32.a_relations==2 && m32.b_relations==2);
    const unsigned g2=r32_at(m32.g[2]);
    assert(!strcmp(m32.seq,"shrh") && host.bus.child[g1].removed && host.bus.child[g1].problem==NDIS_PNP_PROBLEM_DEVICE_NOT_THERE);
    assert(g2==4 && host.bus.child[g2].parent==c0+1 && host.bus.child[g2].device_ok && !strcmp(m32.ids,"i") && host.bus.child[g0].started);
    assert(services.child.pdo==m32.g[0] && services.child.device_id==host.bus.child[g0].device_id);   /* the view follows the table */
    /* G2 arriving and G1 leaving again: G1's devnode stays removed; G2 keeps its record. */
    m32.add_g2=true;services.relations|=1u;m32.seqn=0;m32.seq[0]=0;
    assert(r32_service()==0 && !m32.seq[0] && host.bus.children==5);
    /* Agent H (C's item 5): IoInvalidateDeviceRelations names a bus: only
     * that bus is queried again (its PDO, or its FDO stacked on it). */
    unsigned a_before=m32.a_relations,b_before=m32.b_relations;
    m32.add_g2=true;uint32_t iv[2]={m32.c0,0};assert(nt_op(R23_INVALIDATE,iv,2)==0 && services.relations_devices==1);
    assert(r32_service()==0 && m32.a_relations==a_before && m32.b_relations==b_before+1 && !services.relations_devices);
    iv[0]=m32.bfdo;assert(nt_op(R23_INVALIDATE,iv,2)==0);
    assert(r32_service()==0 && m32.a_relations==a_before && m32.b_relations==b_before+2);
    iv[0]=r21_pdo;assert(nt_op(R23_INVALIDATE,iv,2)==0 && nt_op(R23_INVALIDATE,iv,2)==0 && services.relations_devices==1);
    assert(r32_service()==0 && m32.a_relations==a_before+1 && m32.b_relations==b_before+2 && host.bus.children==5);
    puts("PASS NT round 32 invalidated bus requeried alone (agent H)");
    /* 4. The removal: NDIS leaves G0; every devnode after its descendants,
     * the function's bus last (G0, G2, C0, C1, A), each queried then
     * removed in that order; B's DriverUnload, then A's. */
    m32.seqn=0;m32.seq[0]=0;
    assert(ndis_bus_host_remove(&host) && r32_remove()==0 && host.state==NDIS_BUS_HOST_REMOVED);
    assert(!strcmp(m32.seq,"qgqiqcqdqargrircrdra") && m32.b_unloads==1 && m32.a_unloads==1);
    assert(host.bus.drivers[0].state==NDIS_BUS_DRIVER_UNLOADED && !host.bus.drivers[0].devices);
    /* 5. A veto in the subtree: QUERY_REMOVE stops at C0 (its descendants
     * were queried first), every device queried gets CANCEL_REMOVE.
     * Round 33 (decision 3a): in the reverse of the query order, the
     * vetoing device first (bus.h ndis_bus_remove). */
    r32_setup(true);assert(r32_up(R32_NET)==0 && host.state==NDIS_BUS_HOST_READY);
    m32.veto='c';m32.seqn=0;m32.seq[0]=0;
    assert(ndis_bus_host_remove(&host) && r32_remove()==-EBUSY && !strcmp(m32.seq,"qgqhqcxcxhxg") && !m32.b_unloads);
    /* 6. A grandchild's problem keeps the child bus and the function's bus
     * running: G0's START fails; the host shows the child's problem. */
    r32_setup(true);m32.g0_start_fail=true;
    assert(r32_up(R32_NET)==-ENODEV && host.state==NDIS_BUS_HOST_CHILD_PROBLEM && host.child_problem==NDIS_PNP_PROBLEM_FAILED_START);
    assert(host.bus.phase==NDIS_BUS_ENUMERATED && host.bus.child[0].started && ndis_host_live(&h) && !r.device_child);
    /* G1 has no driver: no network package names it (Device Manager: code 28, installed.c). */
    assert(!host.bus.child[3].started && !host.bus.child[3].driver && !host.bus.child[3].problem);
    /* 7. B's DriverEntry fails: C0's problem (code 37), no grandchildren,
     * the function's bus and C1 untouched; no network child to bind. */
    r32_setup(true);m32.b_entry_fail=true;
    assert(r32_drive(R32_NET)==0 && host.state==NDIS_BUS_HOST_ENUMERATED && host.child==NDIS_BUS_NO_CHILD);
    assert(host.bus.child[0].problem==NDIS_PNP_PROBLEM_FAILED_DRIVER_ENTRY && !host.bus.child[0].added && host.bus.children==2 &&
           host.bus.drivers[0].state==NDIS_BUS_DRIVER_FAILED && host.bus.drivers[0].failure==0xc0000001u && m32.b_entries==1 && !m32.b_adds);
    /* 8. B's AddDevice fails: code 31 and the stack's queued removal
     * (QUERY_REMOVE and REMOVE to C0's PDO), the rest running. */
    r32_setup(true);m32.b_add_fail=true;
    assert(r32_drive(R32_NET)==0 && host.bus.child[0].problem==NDIS_PNP_PROBLEM_FAILED_ADD && host.bus.child[0].stack_removed &&
           !strcmp(m32.seq,"qcrc") && host.bus.phase==NDIS_BUS_ENUMERATED && !host.bus.drivers[0].devices);
    /* 9. A bus reporting its own PDO, or another branch's devnode: no
     * second devnode (ReactOS PiEnumerateDevice), the reference dropped. */
    r32_setup(true);m32.report_self=true;m32.b_report_c1=true;
    assert(r32_drive(R32_NET)==0 && host.bus.children==4 && host.bus.foreign==2 && host.child==2 && ndis_host_live(&h));
    /* 10. A bus reporting an FDO (its own) as a child: Windows' fatal PnP
     * error, a contained fault here (the host stops). */
    r32_setup(true);m32.report_fdo=true;
    assert(r32_drive(R32_NET)==-EIO && !ndis_host_live(&h) && host.bus.reason && !strcmp(host.bus.reason,"bus-relations-not-pdo"));(*faults)++;
    /* 11. The network package matching C0 as well as B's package does.
     * Round 33 (decision 3b): Windows' selection, not code 28 for both:
     * equal rank and no DriverVer on either (a full tie): the network
     * package, the devnode's first candidate, keeps it (r33b_bus.inc has
     * the tie-breakers). */
    r32_setup(true);
    host.bus.drivers[0].net_precedes=true; /* the network INF was enumerated first */
    assert(r32_drive("R32\\CHILDBUS")==0 && !host.bus.child[0].problem && !m32.b_entries && !host.bus.child[0].driver &&
           host.child==0 && !host.child_problem);
    /* 12. Without a child bus package nothing changes: C0 is a leaf. */
    r32_setup(false);
    assert(r32_drive(R32_NET)==0 && host.bus.children==2 && host.child==NDIS_BUS_NO_CHILD && !m32.b && !host.bus.child[0].driver);
    ndis_bus_release(&host.bus);assert(r30_bus_blocks==blocks && !host.bus.drivers && !host.bus.order);
    printf("PASS NT round 32 bus devnode tree: a child bus's driver (DriverEntry once, AddDevice on the child PDO, START, "
           "BusRelations) with its grandchildren initialized and walked depth first, the network child on a grandchild, "
           "re-enumeration of every bus (a grandchild leaving and arriving), removal bottom-up and its veto, DriverUnload "
           "of both drivers, problems (DriverEntry 37, AddDevice 31 with the queued removal, START) kept in their subtree, "
           "self/foreign reports ignored and an FDO report contained, contradictory packages\n");
}
/* fx-ndis round 32 (agent H, F's decision 1): a bus package registered for
 * a devnode of a running bus (its image loaded into the running host by
 * installed.c child_buses_hot) drives that devnode at once: the tree walk
 * from ENUMERATED runs its DriverEntry, AddDevice on the devnode, START and
 * BusRelations; the devnodes already there stay as they are. */
static void round32h_bus_walk(void)
{
    ndis_bus_release(&host.bus);
    r32_setup(false);(void)r32_drive(R32_NET);
    assert(host.bus.phase==NDIS_BUS_ENUMERATED && host.bus.children==2 && !m32.b_entries && !host.bus.driver_count);
    assert(!ndis_bus_host_walk(&host));                                   /* no bus package: nothing to walk */
    assert(ndis_bus_add_driver(&host.bus,"R32\\CHILDBUS",0x100000,0x10000,R25_ROUTINE,"cbus","Model Child Bus")==0);
    assert(ndis_bus_host_walk(&host) && host.reenumerating && !ndis_bus_host_walk(&host));
    assert(r32_service()==0 && !host.reenumerating && host.bus.phase==NDIS_BUS_ENUMERATED);
    const unsigned c0=r32_at(m32.c0);
    assert(m32.b_entries==1 && m32.b_adds==1 && m32.b_relations==1 && host.bus.children==4 && host.bus.child[c0].driver==1 &&
           host.bus.child[c0].started && host.bus.child[r32_at(m32.g[0])].parent==c0+1);
    /* A second walk finds nothing new to drive. */
    assert(ndis_bus_host_walk(&host) && r32_service()==0 && m32.b_entries==1 && m32.b_adds==1);
    assert(ndis_bus_host_remove(&host) && r32_remove()==0 && host.state==NDIS_BUS_HOST_REMOVED && m32.b_unloads==1);
    puts("PASS NT round 32 bus package added to a running bus (agent H)");
}
