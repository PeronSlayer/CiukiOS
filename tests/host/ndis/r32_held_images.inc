/* fx-ndis round 32 (agent G): a driver image held by its device objects
 * (native.h ndis_native_held_poll), included by native_test.c after
 * round32_unload's helpers. As Windows: IoCreateDevice references the
 * DRIVER_OBJECT and IopDeleteDevice dereferences it; IopUnloadDriver does
 * not call DriverUnload while a device is referenced; IopDeleteDriver calls
 * MmUnloadSystemImage at the driver object's last reference (ReactOS
 * 0.4.15 ntoskrnl/io/iomgr/device.c, driver.c). An image unloaded with an
 * armed timer or a registered callback stops the host (bug checks
 * 0xC7/0xCE, contained). */
static uint32_t held_refs,held_above;
static int held_read(void *c,uint32_t at,void *out,uint32_t bytes)
{
    (void)c;assert(bytes==4);
    if(at==0x57000+0x34) { memcpy(out,&driver_object_unload,4);return 1; }
    if(at==0x70000+4) { memcpy(out,&held_refs,4);return 1; }
    if(at==0x70000+0x10) { memcpy(out,&held_above,4);return 1; }
    return 0;
}
/* r32_graph with the protocol image's range (P at 0x140000) and component
 * 0's driver 0x56000 known to the NT services with one device object. */
static void held_graph(void)
{
    r32_graph();
    n.modules[2]->image.pe.base=0x140000;n.modules[2]->image.pe.size=0x2000;
    n.modules[1]->image.pe.base=0x150000;n.modules[1]->image.pe.size=0x2000;
    n.services.runtime=&n.nt;n.nt.ops.read=held_read;
    memset(n.services.device,0,sizeof(n.services.device));memset(n.services.driver,0,sizeof(n.services.driver));
    n.services.driver[0]=0x56000;
    n.services.device[0]=(struct ndis_nt_device){.address=0x70000,.driver=0x56000,.live=true};
    memset(n.held,0,sizeof(n.held));memset(&n.held_release,0,sizeof(n.held_release));
    memset(n.nt.timer,0,sizeof(n.nt.timer));memset(n.nt.dpc,0,sizeof(n.nt.dpc));memset(n.nt.deferred,0,sizeof(n.nt.deferred));
    memset(n.nt.registration,0,sizeof(n.nt.registration));memset(n.services.pnp,0,sizeof(n.services.pnp));
    held_refs=held_above=0;
}
static void held_reset(void)
{
    n.nt.ops.read=0;n.services.runtime=0;memset(n.services.device,0,sizeof(n.services.device));
    memset(n.services.driver,0,sizeof(n.services.driver));memset(n.nt.timer,0,sizeof(n.nt.timer));
    memset(n.nt.registration,0,sizeof(n.nt.registration));
    memset(n.held,0,sizeof(n.held));memset(&n.held_release,0,sizeof(n.held_release));
    memset(&n.binding,0,sizeof(n.binding));memset(n.ndis.component,0,sizeof(n.ndis.component));n.ndis.component_count=0;
    memset(n.modules,0,sizeof(n.modules));n.module_count=0;memset(n.module_unload,0,sizeof(n.module_unload));
    memset(&n.unload_walk,0,sizeof(n.unload_walk));n.unload_phase=0;memset(&n.hot,0,sizeof(n.hot));
}
static void round32_held_images(void)
{
    const enum task_state state=task.state;struct ndis_miniport saved=n.miniport;
    n.miniport.state=NDIS_MP_RUNNING;task.state=T_BLOCKED;now=9000;
    /* Counts kept by the NT services: allocated, and busy (referenced or attached). */
    held_graph();
    assert(ndis_nt_driver_devices(&n.services,0x56000,false)==1 && !ndis_nt_driver_devices(&n.services,0x56000,true));
    held_refs=1;assert(ndis_nt_driver_devices(&n.services,0x56000,true)==1);
    held_refs=0;held_above=0x71000;assert(ndis_nt_driver_devices(&n.services,0x56000,true)==1);held_above=0;
    assert(!ndis_nt_driver_devices(&n.services,0x57000,false) && !ndis_nt_driver_forget(&n.services,0x56000));
    n.services.device[0].delete_pending=true;assert(ndis_nt_driver_devices(&n.services,0x56000,false)==1);  /* IoDeleteDevice with references */
    n.services.device[0].delete_pending=false;
    /* 1. A user handle is open on the driver's device (ReferenceCount 1): the
     * component leaves, its DriverUnload is owed, its image stays. */
    held_refs=1;r32_protocol(0,1,108,0x101700);
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN);
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && unload_answer(0,0)==0x101700);    /* ProtocolUnload */
    assert(!ndis_native_component_remove(&n,0,now) && !n.host.count);   /* no DriverUnload queued */
    assert(n.held[0].live && n.held[0].driver==0x56000 && n.held[0].unload==0x101500 && n.held[0].module==2);
    assert(n.modules[2] && n.modules[1] && n.component_module[0]==-1 && !n.ndis.component[0].driver && !n.hot.phase);
    assert(strstr(last_log,"image stays while 1 device object(s)"));
    /* Held: nothing happens while the handle is open. */
    assert(!ndis_native_held_poll(&n,now) && !n.host.count && n.held[0].unload && !ndis_native_held_busy(&n));
    /* Loading the same image again while it is held: STATUS_IMAGE_ALREADY_LOADED's case, refused. */
    {
        static struct ndis_native_module spare;static const uint8_t bytes[64];unsigned slot=0;
        const struct ndis_native_module_source again={"p.sys",bytes,sizeof(bytes),&spare};
        task.state=T_BLOCKED;                                               /* between two host calls */
        assert(!ndis_native_modules_load(&n,&again,1,1u<<20,&slot) && strstr(last_log,"P.SYS is still loaded"));
    }
    /* The handle closes: the deferred DriverUnload (IopUnloadDevice). A removal
     * and the driver's own unload wait for the release in progress. */
    held_refs=0;
    assert(ndis_native_held_poll(&n,now)==-EAGAIN && ndis_native_held_busy(&n) && n.host.count==1);
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && !n.hot.phase);
    assert(unload_answer(0,1)==(0x56000u^0x101500u));
    /* Its device was not deleted by DriverUnload: the image stays (logged once). */
    assert(!ndis_native_held_poll(&n,now) && !ndis_native_held_busy(&n) && !n.held[0].unload && n.held[0].logged);
    assert(strstr(last_log,"stays loaded while 1 device object(s)") && n.modules[2] && !n.host.count);
    /* The last device object goes (IoDeleteDevice): MmUnloadSystemImage, the
     * DllUnload walk from the image (A only it imported), both images out, the
     * DRIVER_OBJECT leaves the host's drivers (IopDeleteDriver). */
    n.services.device[0].live=false;
    assert(ndis_native_held_poll(&n,now)==-EAGAIN && unload_answer(0,0)==0x101300);
    task.state=T_READY;assert(ndis_native_held_poll(&n,now)==-EAGAIN && n.modules[2]);         /* between two host calls only */
    task.state=T_BLOCKED;assert(!ndis_native_held_poll(&n,now) && !ndis_native_held_busy(&n));
    assert(!n.modules[2] && !n.modules[1] && n.modules[0] && !n.held[0].live && !n.services.driver[0]);
    assert(strstr(last_log,"held driver image was unloaded"));
    /* 2. A device left but not referenced: DriverUnload at once (round 32's
     * order), the image held until the device goes. */
    held_reset();held_graph();r32_protocol(0,1,108,0x101700);n.ndis.component[0]=(struct ndis_component){.entered=true,.unload=0x101500,.driver=0x56000};
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN);
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && unload_answer(0,0)==0x101700);
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && unload_answer(0,1)==(0x56000u^0x101500u));
    assert(!ndis_native_component_remove(&n,0,now) && n.held[0].live && !n.held[0].unload && n.modules[2]);
    /* The image unloads with a callback registration still naming it:
     * DRIVER_UNLOADED_WITHOUT_CANCELLING_PENDING_OPERATIONS, contained. */
    n.nt.registration[0]=(struct ndis_nt_registration){.address=0x160000,.function=0x140010,.live=true};
    n.services.device[0].live=false;r32_snapshot();
    assert(ndis_native_held_poll(&n,now)==-EAGAIN && unload_answer(0,0)==0x101300);
    assert(ndis_native_held_poll(&n,now)==-EIO && !ndis_host_live(&n.host) && strstr(last_log,"reason=driver-unloaded-pending-operations"));
    r32_restore();task.state=T_BLOCKED;                                   /* the stop changed the task */
    /* 3. No device object: the hot removal unloads at once, after Windows'
     * unload-time check: an armed timer in the image is TIMER_OR_DPC_INVALID. */
    held_reset();held_graph();n.services.device[0].live=false;r32_protocol(0,1,108,0x101700);
    n.ndis.component[0]=(struct ndis_component){.entered=true,.unload=0x101500,.driver=0x56000};
    n.nt.timer[0]=(__typeof__(n.nt.timer[0])){.address=0x141000,.dpc=0x141040,.live=true,.armed=true};
    r32_snapshot();
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN);
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && unload_answer(0,0)==0x101700);
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && unload_answer(0,1)==(0x56000u^0x101500u));
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && unload_answer(0,0)==0x101300);
    assert(ndis_native_component_remove(&n,0,now)==-EIO && strstr(last_log,"reason=driver-unloaded-pending-operations"));
    r32_restore();task.state=T_BLOCKED;                                   /* the stop changed the task */
    /* The same without the timer: unloaded, and the DRIVER_OBJECT forgotten. */
    n.nt.timer[0].armed=false;
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN);
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && unload_answer(0,0)==0x101700);
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && unload_answer(0,1)==(0x56000u^0x101500u));
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && unload_answer(0,0)==0x101300);
    task.state=T_BLOCKED;                                                   /* the host task blocked again after the call */
    assert(!ndis_native_component_remove(&n,0,now) && !n.modules[2] && !n.services.driver[0] && !n.held[0].live);
    /* The unload-time check itself (nt_runtime.c ndis_nt_pending_in). */
    const char *what;uint32_t at;
    n.nt.timer[0].armed=true;n.nt.timer[0].address=0x9000;
    n.nt.dpc[0]=(__typeof__(n.nt.dpc[0])){.address=0x141040,.callback=0x9100,.live=true};
    assert(ndis_nt_pending_in(&n.nt,0x140000,0x2000,&what,&at)==1 && at==0x9000);      /* its DPC object in the image */
    n.nt.timer[0].dpc=0x9040;n.nt.dpc[0].address=0x9040;n.nt.dpc[0].callback=0x140400;
    assert(ndis_nt_pending_in(&n.nt,0x140000,0x2000,&what,&at)==1);                   /* its DPC routine in the image */
    n.nt.timer[0].armed=false;assert(!ndis_nt_pending_in(&n.nt,0x140000,0x2000,&what,&at));
    n.nt.dpc[0].queued=true;assert(ndis_nt_pending_in(&n.nt,0x140000,0x2000,&what,&at)==1 && !strcmp(what,"queued DPC"));
    n.nt.dpc[0].queued=false;
    n.nt.deferred[0]=(struct ndis_nt_deferred){.function=0x141100,.kind=NDIS_NT_DEFERRED_WORK,.state=NDIS_NT_DEFERRED_QUEUED};
    assert(ndis_nt_pending_in(&n.nt,0x140000,0x2000,&what,&at)==2 && !strcmp(what,"queued work item"));
    memset(n.nt.deferred,0,sizeof(n.nt.deferred));memset(n.nt.dpc,0,sizeof(n.nt.dpc));memset(n.nt.timer,0,sizeof(n.nt.timer));
    held_reset();n.miniport=saved;task.state=state;
    puts("PASS round 32 held driver images: DriverUnload deferred while a device is referenced, the image kept while its "
         "device objects exist and unloaded at the last one (DllUnload walk, DRIVER_OBJECT forgotten); an armed timer, "
         "DPC, work item or callback in an unloading image stops the host (bug checks 0xC7/0xCE, contained)");
}
