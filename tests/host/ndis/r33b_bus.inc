/* fx-ndis round 33 (agent B, decision 3): the removal order with removal
 * relations and its cancel order (3a), Windows' driver selection between a
 * network package and bus packages on one devnode (3b), and a child bus's
 * driver replaced or removed in place while the rest of the tree runs (3c).
 * Included by miniport_test.c after r32_bus_tree.inc; the r32 model (A the
 * function's bus driver with children C0 and C1, B the child bus package
 * on C0 with grandchildren G0 and G1) plus round 33's relation object R,
 * second child-bus driver B2 and its grandchild J.
 * SPDX-License-Identifier: GPL-2.0-only */
static void r33_seq_reset(void) { m32.seqn=0;m32.seq[0]=0; }
static uint32_t r33_refs(uint32_t object) { uint32_t refs=0;assert(rd(0,object+4,&refs,4));return refs; }
static unsigned r34_notify_wait,r34_notify_query,r34_notify_cancel;
static bool r34_notify_veto;
static int r34_net_notify(void *ctx,uint32_t device,bool cancel,uint32_t *status)
{
    (void)ctx;*status=0;if(device!=m32.g[0]) return 1;
    if(cancel) { r34_notify_cancel++;return 1; }
    assert(!strstr(m32.seq,"qg")); /* no lower QUERY_REMOVE before the protocol finishes */
    if(r34_notify_wait) { r34_notify_wait--;return -EAGAIN; }
    r34_notify_query++;if(r34_notify_veto) *status=0xc0000001u;return 1;
}
static void round34_net_notify(void)
{
    for(unsigned vetoed=0;vetoed<2;vetoed++) {
        r32_setup(true);assert(r32_up(R32_NET)==0);r33_seq_reset();
        host.bus.ops.net_pnp=r34_net_notify;r34_notify_wait=2;r34_notify_query=r34_notify_cancel=0;r34_notify_veto=vetoed!=0;
        assert(ndis_bus_host_remove(&host));
        assert(r32_remove()==-EAGAIN && !r34_notify_query && !m32.seq[0]);
        assert(r32_remove()==-EAGAIN && !r34_notify_query && !m32.seq[0]);
        assert(r32_remove()==(vetoed?-EBUSY:0) && r34_notify_query==1 && r34_notify_cancel==vetoed);
        assert(vetoed?!strcmp(m32.seq,"xg"):!strncmp(m32.seq,"qg",2));
    }
    puts("PASS NT round 34 protocol notification before lower query-remove, pending notification, veto and cancel");
}
/* 3a: the orderly removal of the whole tree with a removal relation. */
static void round33b_removal_order(void)
{
    /* R (a device object of A, no devnode) is C0's removal relation:
     * queried right after C0, removed right before it; descendants first,
     * the function's bus device last. */
    r32_setup(true);assert(r32_up(R32_NET)==0 && host.state==NDIS_BUS_HOST_READY);
    m32.rel_from='c';r33_seq_reset();
    assert(ndis_bus_host_remove(&host) && r32_remove()==0 && host.state==NDIS_BUS_HOST_REMOVED);
    assert(!strcmp(m32.seq,"qgqhqcqrqdqargrhrrrcrdra") && !host.bus.target_count && m32.b_unloads==1 && m32.a_unloads==1);
    /* R vetoes: CANCEL_REMOVE to every device queried, the vetoing one
     * first, in the reverse of the query order; nothing removed. */
    r32_setup(true);assert(r32_up(R32_NET)==0);
    m32.rel_from='c';m32.veto='r';r33_seq_reset();
    assert(ndis_bus_host_remove(&host) && r32_remove()==-EBUSY && !strcmp(m32.seq,"qgqhqcqrxrxcxhxg") && !host.bus.target_count);
    const unsigned refs_vetoed=r33_refs(m32.rel);
    /* A relation naming a devnode of the removal (C1) keeps that devnode's
     * one entry: the same IRPs as without it, its extra reference dropped. */
    r32_setup(true);assert(r32_up(R32_NET)==0);r33_seq_reset();
    assert(ndis_bus_host_remove(&host) && r32_remove()==0 && !strcmp(m32.seq,"qgqhqcqdqargrhrcrdra"));
    const unsigned refs_plain=r33_refs(m32.c1);
    r32_setup(true);assert(r32_up(R32_NET)==0);m32.rel_from='c';m32.rel_devnode='d';r33_seq_reset();
    assert(ndis_bus_host_remove(&host) && r32_remove()==0 && !strcmp(m32.seq,"qgqhqcqdqargrhrcrdra") && r33_refs(m32.c1)==refs_plain);
    (void)refs_vetoed;
    puts("PASS NT round 33 removal order: QUERY_REMOVE descendants first, RemovalRelations after each device's query, "
         "relations removed just before their device, CANCEL_REMOVE in the reverse of the query order (agent B)");
}
/* 3b: Windows' driver selection on one devnode. */
static void round33b_selection(void)
{
    uint32_t date=1;uint64_t version=1;
    assert(ndis_bus_driver_ver("06/21/2001,5.1.2600.0",&date,&version) && date==20010621u &&
           version==((5ull<<48)|(1ull<<32)|(2600ull<<16)));
    assert(ndis_bus_driver_ver("  06-21-2001 , 5.10 ",&date,&version) && date==20010621u && version==((5ull<<48)|(10ull<<32)));
    assert(ndis_bus_driver_ver("06/21/2001",&date,&version) && date==20010621u && !version);
    assert(!ndis_bus_driver_ver("13/01/2001,1.0",&date,&version) && !date && !version);
    assert(!ndis_bus_driver_ver("06/21-2001",&date,&version) && !ndis_bus_driver_ver("",&date,&version) &&
           !ndis_bus_driver_ver(0,&date,&version));
    assert(ndis_bus_better(0,0,0,0,0,0)==0 && ndis_bus_better(0,0,0,1,20030101,9)==1 && ndis_bus_better(1,20030101,0,1,20020101,9)==1 &&
           ndis_bus_better(1,20020101,5,1,20020101,4)==1 && ndis_bus_better(1,20020101,4,1,20020101,5)==-1 &&
           ndis_bus_better(1,0,9,1,19990101,0)==-1);
    /* Equal rank (both name "R32\CHILDBUS"), the bus package newer: B
     * drives C0; the network package has no devnode left. */
    r32_setup(true);ndis_bus_driver_dated(&host.bus,0,"06/01/2003,1.0.0.0");ndis_bus_net_dated(&host.bus,"01/01/2002,9.0.0.0");
    assert(r32_drive("R32\\CHILDBUS")==0 && m32.b_entries==1 && host.bus.child[0].driver==1 && !host.bus.child[0].problem &&
           host.child==NDIS_BUS_NO_CHILD && !strcmp(host.child_reason,"no-matching-child"));
    /* Equal rank and date: the higher version (the bus package's). */
    r32_setup(true);ndis_bus_driver_dated(&host.bus,0,"06/01/2003,5.1.0.0");ndis_bus_net_dated(&host.bus,"06/01/2003,5.0.9.9");
    assert(r32_drive("R32\\CHILDBUS")==0 && m32.b_entries==1 && host.bus.child[0].driver==1);
    /* The network package's higher version, or its newer date: it keeps C0. */
    r32_setup(true);ndis_bus_driver_dated(&host.bus,0,"06/01/2003,5.0.0.0");ndis_bus_net_dated(&host.bus,"06/01/2003,5.0.0.1");
    assert(r32_drive("R32\\CHILDBUS")==0 && !m32.b_entries && !host.bus.child[0].driver && host.child==0 && !host.bus.child[0].problem);
    r32_setup(true);ndis_bus_driver_dated(&host.bus,0,"06/01/2003,9.0.0.0");ndis_bus_net_dated(&host.bus,"06/02/2003");
    assert(r32_drive("R32\\CHILDBUS")==0 && !m32.b_entries && host.child==0);
    /* The rank decides before any date: C0 also reports "R32\GENERIC"; the
     * network package matching only that (rank 1) loses to B (rank 0)
     * however new it is, and wins against a bus package matching only it. */
    r32_setup(true);m32.c0_two_ids=true;ndis_bus_driver_dated(&host.bus,0,"01/01/1999");ndis_bus_net_dated(&host.bus,"01/01/2004,9.9");
    assert(r32_drive("R32\\GENERIC")==0 && m32.b_entries==1 && host.bus.child[0].driver==1 && host.child==NDIS_BUS_NO_CHILD);
    r32_setup(false);m32.c0_two_ids=true;
    assert(ndis_bus_add_driver(&host.bus,"R32\\GENERIC",0x100000,0x10000,R25_ROUTINE,"cbus","Model Child Bus")==0);
    ndis_bus_driver_dated(&host.bus,0,"01/01/2004,9.9");ndis_bus_net_dated(&host.bus,"01/01/1999");
    assert(r32_drive("R32\\CHILDBUS")==0 && !m32.b_entries && host.child==0);
    /* Round 34: either class can win a full tie; INF enumeration decides. */
    r32_setup(true);host.bus.drivers[0].net_precedes=true;
    assert(r32_drive("R32\\CHILDBUS")==0 && !m32.b_entries && host.child==0);
    r32_setup(true);host.bus.drivers[0].net_precedes=false;
    assert(r32_drive("R32\\CHILDBUS")==0 && m32.b_entries && host.child==NDIS_BUS_NO_CHILD);
    /* Two bus packages for C0: the first registered on a full tie, the
     * newer one otherwise. */
    r32_setup(true);
    assert(ndis_bus_add_driver(&host.bus,"R32\\CHILDBUS",0x100000,0x10000,R25_ROUTINE,"cbus2","Model Child Bus 2")==1);
    assert(r32_drive(R32_NET)==0 && m32.b_entries==1 && !m32.b2_entries && host.bus.child[0].driver==1);
    r32_setup(true);
    assert(ndis_bus_add_driver(&host.bus,"R32\\CHILDBUS",0x100000,0x10000,R25_ROUTINE,"cbus2","Model Child Bus 2")==1);
    assert(ndis_bus_driver_dated(&host.bus,1,"03/03/2003") && !ndis_bus_driver_dated(&host.bus,2,"03/03/2003"));
    assert(r32_drive(R32_NET)==0 && !m32.b_entries && m32.b2_entries==1 && m32.b2_adds==1 && host.bus.child[0].driver==2 &&
           r32_at(m32.j)!=NDIS_BUS_NO_CHILD && host.bus.child[r32_at(m32.j)].parent==1 && host.child==NDIS_BUS_NO_CHILD);
    puts("PASS NT round 33 driver selection: rank, then DriverVer date, then version; INF enumeration order breaks a full tie; "
         "never code 28 for both (agent B)");
}
/* 3c: a child bus's driver replaced and removed in place. */
static void round33b_in_place(void)
{
    /* The network child is C1 (outside C0's subtree): B leaves C0 in place
     * (G0, G1, C0 queried and removed, nothing else); C0 keeps its devnode
     * without a driver; the bus and C1 run on. */
    r32_setup(true);assert(r32_up("R32\\LEAF")==0 && host.state==NDIS_BUS_HOST_READY && host.child==1);
    const unsigned c0=r32_at(m32.c0),g0=r32_at(m32.g[0]),g1=r32_at(m32.g[1]);r33_seq_reset();
    assert(!ndis_bus_host_driver_remove(&host,5) && ndis_bus_host_driver_remove(&host,0) && host.replacing==1 &&
           !ndis_bus_host_driver_remove(&host,0) && !ndis_bus_host_walk(&host));
    assert(r32_service()==0 && host.replace_done && host.replace_result==1 && !host.replacing && !strcmp(m32.seq,"qgqhqcrgrhrc"));
    const struct ndis_bus_child *k=host.bus.child;
    assert(!k[c0].removed && !k[c0].driver && !k[c0].added && !k[c0].started && !k[c0].problem && !k[c0].enumerated && k[g0].removed && k[g1].removed);
    assert(host.bus.drivers[0].state==NDIS_BUS_DRIVER_RETIRED && !host.bus.drivers[0].devices && !m32.b_unloads && !m32.bfdo);
    assert(host.state==NDIS_BUS_HOST_READY && k[1].started && services.child.pdo==m32.c1 && host.bus.phase==NDIS_BUS_ENUMERATED);
    /* The new package's driver B2 takes C0 through a walk: DriverEntry,
     * AddDevice on C0's PDO, START, BusRelations (its grandchild J); the
     * retired B matches nothing. */
    assert(ndis_bus_add_driver(&host.bus,"R32\\CHILDBUS",0x100000,0x10000,R25_ROUTINE,"cbus2","Model Child Bus 2")==1);
    r33_seq_reset();assert(ndis_bus_host_walk(&host) && r32_service()==0);
    k=host.bus.child;const unsigned j=r32_at(m32.j);
    assert(m32.b2_entries==1 && m32.b2_adds==1 && m32.b2_relations==1 && m32.b_entries==1 && k[c0].driver==2 && k[c0].added &&
           k[c0].started && k[c0].enumerated && j!=NDIS_BUS_NO_CHILD && k[j].parent==c0+1u && host.bus.drivers[1].devices==1);
    assert(host.state==NDIS_BUS_HOST_READY && services.child.pdo==m32.c1 && !m32.seq[0]);
    /* The package removed in place: B2 leaves C0 (J, then C0), C0 has no
     * driver (Device Manager: code 28). */
    r33_seq_reset();assert(ndis_bus_host_driver_remove(&host,1) && r32_service()==0 && host.replace_result==1);
    k=host.bus.child;
    assert(!strcmp(m32.seq,"qjqcrjrc") && k[j].removed && !k[c0].driver && !k[c0].removed && host.bus.drivers[1].state==NDIS_BUS_DRIVER_RETIRED);
    /* The host's removal: no DriverUnload of a retired driver (the host's
     * held-image release owns them). */
    r33_seq_reset();assert(ndis_bus_host_remove(&host) && r32_remove()==0 && !m32.b_unloads && !m32.b2_unloads && m32.a_unloads==1);
    assert(!strcmp(m32.seq,"qcqdqarcrdra"));
    /* The running network child (G0) below C0 and a veto (C0): the
     * miniport is never halted (NDIS halts on REMOVE, not on QUERY_REMOVE);
     * everything queried is cancelled; G0 stays bound and the host READY
     * (round33b_net_in_place has the removal going through). */
    r32_setup(true);assert(r32_up(R32_NET)==0 && host.state==NDIS_BUS_HOST_READY);r33_seq_reset();m32.veto='c';
    assert(ndis_bus_host_driver_remove(&host,0) && host.bus.net_child && r32_service()==0 && host.replace_result==-EBUSY);
    assert(!strcmp(m32.seq,"qgqhqcxcxhxg") && !host.bus.net_halt_wanted && !host.bus.net_child && r.device_child==m32.g[0]);
    assert(host.state==NDIS_BUS_HOST_READY && !host.rebind && host.bus.drivers[0].state==NDIS_BUS_DRIVER_ENTERED);
    m32.veto=0;
    /* A veto (G1): CANCEL_REMOVE in reverse; B keeps C0, which needs the
     * restart Windows asks for (code 14). */
    r32_setup(true);assert(r32_up("R32\\LEAF")==0);m32.veto='h';r33_seq_reset();
    assert(ndis_bus_host_driver_remove(&host,0) && r32_service()==0 && host.replace_result==-EBUSY && !strcmp(m32.seq,"qgqhxhxg"));
    k=host.bus.child;
    assert(k[0].driver==1 && k[0].started && k[0].problem==NDIS_PNP_PROBLEM_NEED_RESTART && !k[2].removed && !k[3].removed &&
           host.bus.drivers[0].state==NDIS_BUS_DRIVER_ENTERED && !host.bus.drivers[0].retiring);
    /* A removal relation outside C0's subtree (C1): cancelled, -EXDEV. */
    r32_setup(true);assert(r32_up("R32\\LEAF")==0);m32.rel_from='c';m32.rel_devnode='d';r33_seq_reset();
    const unsigned c1_refs=r33_refs(m32.c1);
    assert(ndis_bus_host_driver_remove(&host,0) && r32_service()==0 && host.replace_result==-EXDEV && !strcmp(m32.seq,"qgqhqcxcxhxg"));
    assert(r33_refs(m32.c1)==c1_refs && host.bus.child[0].driver==1 && !host.bus.child[0].problem && !host.bus.target_count);
    /* G1 not disableable: "Removal not allowed", no IRP to it. */
    r32_setup(true);assert(r32_up("R32\\LEAF")==0);r33_seq_reset();
    host.bus.child[3].state_ok=true;host.bus.child[3].device_state|=NDIS_PNP_DEVICE_NOT_DISABLEABLE;
    assert(ndis_bus_host_driver_remove(&host,0) && r32_service()==0 && host.replace_result==-EBUSY && !strcmp(m32.seq,"qgxg") &&
           host.bus.child[0].problem==NDIS_PNP_PROBLEM_NEED_RESTART);
    /* A driver whose DriverEntry failed holds no stack: retired at once. */
    r32_setup(true);m32.b_entry_fail=true;assert(r32_up("R32\\LEAF")==0 && host.bus.child[0].problem==NDIS_PNP_PROBLEM_FAILED_DRIVER_ENTRY);
    r33_seq_reset();
    assert(ndis_bus_host_driver_remove(&host,0) && r32_service()==0 && host.replace_result==1 && !m32.seq[0] &&
           !host.bus.child[0].driver && !host.bus.child[0].problem && host.bus.drivers[0].state==NDIS_BUS_DRIVER_RETIRED);
    puts("PASS NT round 33 child bus driver replaced in place: its devnodes' subtrees removed alone, the devnode kept for the "
         "new driver's walk, removal in place, the network child kept on a veto, veto (code 14), relation outside (agent B)");
}
/* fx-ndis round 33 (lead, "restart that device alone"): the running network
 * child G0 below C0 when B leaves C0 in place: G0, G1, C0 queried; before
 * G0's REMOVE the removal waits for the host's MiniportHalt
 * (ndis_bus_net_halted), NDIS leaves G0's stack, the REMOVEs go on; the
 * host has no child until B2's walk reports the network device again (J),
 * which rebind selects, attaches and starts; A, C1 untouched. And a child
 * bus devnode whose stack a failed AddDevice took (code 31) keeps its PDO
 * reference and gets the new driver. */
static void round33b_net_in_place(void)
{
    r32_setup(true);assert(r32_up(R32_NET)==0 && host.state==NDIS_BUS_HOST_READY);
    const unsigned c0=r32_at(m32.c0),g0=r32_at(m32.g[0]);
    assert(host.child==g0 && r.device_child==m32.g[0]);r33_seq_reset();
    assert(ndis_bus_host_driver_remove(&host,0) && host.replacing==1 && host.bus.net_child==g0+1u && !host.replace_done);
    assert(!ndis_bus_net_halted(&host.bus));                                  /* nothing waits yet */
    assert(r32_service()==-EAGAIN && host.bus.net_halt_wanted && !strcmp(m32.seq,"qgqhqc") && r.device_child==m32.g[0]);
    assert(r32_service()==-EAGAIN && !strcmp(m32.seq,"qgqhqc"));               /* still waiting for the halt */
    assert(ndis_bus_net_halted(&host.bus) && !ndis_bus_net_halted(&host.bus));
    assert(r32_service()==0 && host.replace_done && host.replace_result==1 && !strcmp(m32.seq,"qgqhqcrgrhrc"));
    assert(host.state==NDIS_BUS_HOST_ENUMERATED && host.child==NDIS_BUS_NO_CHILD && host.rebind && !r.device_child && !services.child.pdo);
    assert(host.bus.child[g0].removed && !host.bus.child[c0].driver && !host.bus.net_child && !host.bus.net_halt_wanted);
    assert(ndis_bus_host_walk(&host) && host.reenumerating && !ndis_bus_host_rebind(&host));   /* nothing reported yet */
    assert(r32_service()==0);
    /* B2 for C0 reports J, the network device. */
    assert(ndis_bus_add_driver(&host.bus,"R32\\CHILDBUS",0x100000,0x10000,R25_ROUTINE,"cbus2","Model Child Bus 2")==1);
    m32.j_net=true;r33_seq_reset();
    assert(ndis_bus_host_walk(&host) && r32_service()==0 && m32.b2_entries==1 && m32.b2_adds==1 && m32.b2_relations==1);
    const unsigned j=r32_at(m32.j);assert(j!=NDIS_BUS_NO_CHILD && host.bus.child[j].parent==c0+1u);
    assert(ndis_bus_host_rebind(&host) && host.state==NDIS_BUS_HOST_ENUMERATING && !ndis_bus_host_rebind(&host));
    assert(r32_drive(R32_NET)==0 && host.state==NDIS_BUS_HOST_ENUMERATED && host.child==j);
    assert(ndis_bus_host_attach(&host) && ndis_bus_host_child_start(&host) && r32_drive(R32_NET)==0 && host.state==NDIS_BUS_HOST_READY);
    assert(r.device_child==m32.j && services.child.pdo==m32.j && host.bus.child[j].started && !m32.seq[0] && m32.a_relations==1);
    assert(ndis_bus_host_remove(&host) && r32_remove()==0 && m32.a_unloads==1);
    /* A child bus devnode whose AddDevice failed (code 31): the queued
     * removal kept its PDO reference; replacing B gives it B2 at once. */
    r32_setup(true);m32.b_add_fail=true;
    assert(r32_drive(R32_NET)==0 && host.bus.child[0].problem==NDIS_PNP_PROBLEM_FAILED_ADD && host.bus.child[0].stack_removed &&
           host.bus.child[0].pdo_held && !strcmp(m32.seq,"qcrc"));
    const unsigned refs=r33_refs(m32.c0);r33_seq_reset();
    assert(ndis_bus_host_driver_remove(&host,0) && r32_service()==0 && host.replace_result==1 && !m32.seq[0]);
    const struct ndis_bus_child *k=&host.bus.child[0];
    assert(!k->stack_removed && !k->pdo_held && !k->driver && !k->problem && !k->removed && r33_refs(m32.c0)==refs);
    assert(ndis_bus_add_driver(&host.bus,"R32\\CHILDBUS",0x100000,0x10000,R25_ROUTINE,"cbus2","Model Child Bus 2")==1);
    assert(ndis_bus_host_walk(&host) && r32_service()==0 && m32.b2_adds==1 && k->driver==2 && k->added && k->started);
    assert(ndis_bus_host_remove(&host) && r32_remove()==0 && host.bus.child[0].removed);
    /* Its held reference goes with the devnode at a removal: B kept failing. */
    r32_setup(true);m32.b_add_fail=true;assert(r32_drive(R32_NET)==0 && host.bus.child[0].pdo_held);
    assert(ndis_bus_host_remove(&host) && r32_remove()==0 && host.bus.child[0].removed && !host.bus.child[0].pdo_held);
    puts("PASS NT round 33 network child restarted alone: halt before its REMOVE, NDIS off its stack, the new bus driver's "
         "device bound again in the same host; a code-31 devnode keeps its PDO and gets the new driver (agent B)");
}
static void round33b_bus(void)
{
    ndis_bus_release(&host.bus);const unsigned blocks=r30_bus_blocks;
    round33b_removal_order();
    round33b_selection();
    round33b_in_place();
    round33b_net_in_place();
    round34_net_notify();
    ndis_bus_release(&host.bus);assert(r30_bus_blocks==blocks && !host.bus.targets);
}
