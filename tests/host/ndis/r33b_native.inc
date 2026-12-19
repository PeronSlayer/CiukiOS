/* fx-ndis round 33 (agent B, lead follow-up 3): the host's stop while a
 * devnode's removal in place runs (native_ndis.c UNLOAD_BUS). The removal
 * ends first: its outstanding IRP keeps the unload at the bus phase
 * (-EAGAIN), then the replacement retires its driver and the bus phase goes
 * on. Included by native_test.c after the round-26 unload cases.
 * SPDX-License-Identifier: GPL-2.0-only */
static void round33b_unload_guard(void)
{
    static struct ndis_bus_host bus;static struct ndis_bus_driver drivers[1];
    memset(&bus,0,sizeof(bus));memset(drivers,0,sizeof(drivers));
    struct ndis_bus_ops ops;ndis_native_bus_ops(&n,&ops);
    struct ndis_miniport saved=n.miniport;
    /* A subtree removal whose QUERY_REMOVE dispatch routine has not returned. */
    uint32_t args[2]={0x55000,0x66000},token=0;
    assert(ops.call(ops.context,0x101200,2,args,&token) && token);
    bus.bus.services=&n.services;bus.bus.ops=ops;bus.state=NDIS_BUS_HOST_FAILED;bus.replacing=1;
    bus.bus.drivers=drivers;bus.bus.driver_count=bus.bus.driver_capacity=1;drivers[0].state=NDIS_BUS_DRIVER_ENTERED;
    bus.bus.phase=NDIS_BUS_QUERY_REMOVE;bus.bus.step=1;bus.bus.calling=true;bus.bus.token=token;bus.bus.routine=0x101200;
    bus.bus.due=now+1000000;
    n.miniport.halted=false;n.miniport.entry_done=false;n.bus_host=&bus;n.unload_phase=0;
    assert(ndis_native_unload(&n,now)==-EAGAIN && n.unload_phase==5 && bus.replacing && !bus.replace_done && ndis_host_live(&n.host));
    assert(ndis_native_unload(&n,now)==-EAGAIN && n.unload_phase==5);                 /* still waiting, within its bound */
    /* The removal ended (its IRPs done): the driver retires, then the bus
     * phase goes on (this bus failed already: nothing more to remove). */
    struct ndis_host_event e;assert(ndis_host_take(&n.host,0,&e) && e.token==token);
    ndis_native_callback_result(&n,&e,0);assert(ndis_host_complete(&n.host,7,e.token,0));
    uint32_t status=1;assert(ops.result(ops.context,token,&status) && !status);          /* the IRP's routine returned */
    bus.bus.calling=false;bus.bus.phase=NDIS_BUS_ENUMERATED;bus.bus.subtree_result=1;
    assert(!ndis_native_unload(&n,now) && n.unload_phase==4 && !bus.replacing && bus.replace_done && bus.replace_result==1);
    assert(drivers[0].state==NDIS_BUS_DRIVER_RETIRED && ndis_host_live(&n.host) && !n.host.count);
    n.bus_host=0;n.unload_phase=0;n.miniport=saved;
    puts("PASS round 33 unload during a devnode removal in place: the bus phase waits for it, then goes on (agent B)");
}
