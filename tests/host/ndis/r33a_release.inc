/* fx-ndis round 33 (lead decisions 2 and 7, agent A): the installed worker's
 * side of a package transaction's release (installed.c
 * ndis_installed_component_release). The transaction's thread marks the
 * leaving component and waits; the worker (here task_sleep_ms's hook, as the
 * service loop) removes it (the native removal scripted as round 32 does);
 * its newer written values come back through keep instead of the store the
 * transaction holds; the comparison with the installed packages waits for
 * the transaction's end; an image still held by device objects answers the
 * restart Windows asks for, and a component that cannot load because its
 * earlier image is held is kept failed with code 14 (phase 6) until it loads
 * again. Included by installed_test.c after the round 32 fakes. */
static unsigned r33_schedules;
bool kmod_worker_queue(void (*fn)(void *),void *arg) { (void)fn;(void)arg;r33_schedules++;return true; }
static unsigned r33_keeps;static size_t r33_kept_bytes;static uint8_t r33_kept_first;static int r33_keep_result;
static int r33_keep(void *ctx,const void *record,size_t bytes)
{ assert(ctx==&r33_keeps && record && bytes);r33_keeps++;r33_kept_bytes=bytes;r33_kept_first=((const uint8_t *)record)[0];return r33_keep_result; }
static bool r33_worker_on,r33_hold;static unsigned r33_worker_steps;
/* The service loop's removal branch; r33_hold: the image stays held by a
 * device object once its component has gone (native_ndis.c HOT_DROP). */
static void r33_worker(void)
{
    if(!r33_worker_on || !components_removing(&card)) return;
    r33_worker_steps++;component_remove_step(&card);
    struct ndis_native *n=&card.native;
    if(r33_hold && !PROTO.package && !n->held[0].live) {
        n->modules[0]=&module_r30;n->held[0]=(struct ndis_native_held){.driver=0x5000,.module=0,.live=true};
    }
}
/* The host as round 32 left it: one protocol entered, its image module 0. */
static void r33_setup(uint8_t seal)
{
    struct ndis_native *n=&card.native;
    r30_protocol=true;r30_virtual=false;r30_protocols=1;r32_bytes=4096;r32_seal=seal;
    components(&card);parameters(&card);
    n->host.state=NDIS_HOST_LIVE;n->nt.ops.write=write_path;card.control_busy=false;
    strcpy(module_r30.name,"IANSWXP.SYS");n->modules[0]=&module_r30;n->module_count=1;n->component_module[0]=0;
    PROTO.phase=3;n->ndis.component[0].entered=true;installed[1]=&card;
}
static struct ndp_manifest *r33_copy(const struct ndp_manifest *m)
{ struct ndp_manifest *c=malloc(sizeof(*c));assert(c);memcpy(c,m,sizeof(*c));return c; }
static void round33_release(void)
{
    struct ndp_manifest *own=card.package;bool own_bus_only=card.bus_only;struct ndis_native *n=&card.native;
    card.bus_only=false;test_sleep_hook=r33_worker;r33_worker_on=true;
    /* 1. The removal of the running protocol: done before the call returns
     * (one EAGAIN step), its newer values handed to keep, not stored. */
    r33_setup(0);
    struct ndp_manifest *leaving=r33_copy(PROTO.package);
    n->config_component_sequence[0]=2;n->config_component_persisted[0]=1;PROTO.config_blocked=false;
    r32_remove_eagain=1;unsigned removes=r32_removes,clears=r32_clears,logged=r28_logged;r33_keeps=0;
    assert(!release_active());
    assert(ndis_installed_component_release(leaving,NULL,r33_keep,&r33_keeps)==0);
    assert(r32_removes==removes+2 && r32_clears==clears+1 && !PROTO.package && !card.component_count && !card.control_busy);
    assert(r33_keeps==1 && r33_kept_bytes==1 && r33_kept_first==NDIS_CONFIG_PART_COMPONENT(0) && !card.release_record);
    assert(r28_logged==logged);                                          /* nothing went to the locked store */
    assert(release_active() && !ndis_installed_component_restart(image_hash(leaving)));
    /* The comparison waits for the end; the end schedules it once. */
    unsigned schedules=r33_schedules;ndis_installed_release_end();
    assert(!release_active() && r33_schedules==schedules+1);
    ndis_installed_release_end();assert(r33_schedules==schedules+1);
    /* Nothing newer written: keep is not called. */
    r33_setup(0);free(leaving);leaving=r33_copy(PROTO.package);
    n->config_component_sequence[0]=n->config_component_persisted[0]=3;r33_keeps=0;
    assert(ndis_installed_component_release(leaving,NULL,r33_keep,&r33_keeps)==0 && !r33_keeps && !PROTO.package);
    ndis_installed_release_end();
    /* 2. Its image stays held by a device object: released, the restart is
     * owed for the removed package. */
    r33_setup(0);free(leaving);leaving=r33_copy(PROTO.package);r33_hold=true;
    assert(ndis_installed_component_release(leaving,NULL,r33_keep,&r33_keeps)==1);
    assert(!PROTO.package && n->held[0].live && ndis_installed_component_restart(image_hash(leaving)));
    ndis_installed_release_end();
    /* 3. Decision 7: the package installed again (another seal) cannot load
     * while that image is held: kept failed, phase 6 (code 14), the restart
     * query answers, no retry, not busy. */
    r30_protocol=true;r32_seal=3;unsigned loads=r32_loads;card.components_dirty=true;components_refresh(&card);
    assert(PROTO.package && PROTO.phase==6 && n->component_module[0]==-1 && r32_loads==loads && !ndis_installed_components_busy());
    assert(ndis_installed_component_restart(image_hash(PROTO.package)));
    card.components_dirty=true;components_refresh(&card);assert(PROTO.phase==6 && r32_loads==loads && !components_removing(&card));
    /* The arriving package alone (a fresh installation): asked, answered. */
    struct ndp_manifest *arriving=r33_copy(PROTO.package);arriving->seal[0]=0x77;arriving->files[0].hash[0]=0x77;
    assert(ndis_installed_component_release(NULL,arriving,r33_keep,&r33_keeps)==1 && !release_active());
    assert(ndis_installed_component_restart(image_hash(arriving)));
    /* Loaded again (its adapter restarted): no restart owed any more. */
    uint8_t hash[32];memcpy(hash,image_hash(PROTO.package),32);PROTO.phase=3;assert(!ndis_installed_component_restart(hash));
    PROTO.phase=6;
    /* A phase-6 component whose package leaves: removed without a native
     * removal (nothing of it is loaded). */
    struct ndp_manifest *failed=r33_copy(PROTO.package);removes=r32_removes;
    assert(ndis_installed_component_release(failed,NULL,r33_keep,&r33_keeps)==1);   /* the old image is still held */
    assert(!PROTO.package && r32_removes==removes);
    ndis_installed_release_end();free(failed);free(arriving);
    memset(&n->held[0],0,sizeof(n->held[0]));n->modules[0]=0;r33_hold=false;
    /* 4. The removal's host stops (a hang, contained): the wait ends with
     * the stop, nothing is kept, no restart claimed. */
    r33_setup(0);free(leaving);leaving=r33_copy(PROTO.package);
    n->config_component_sequence[0]=4;n->config_component_persisted[0]=3;r32_remove_result=-EIO;r33_keeps=0;
    assert(ndis_installed_component_release(leaving,NULL,r33_keep,&r33_keeps)==0 && n->host.state!=NDIS_HOST_LIVE && !r33_keeps);
    r32_remove_result=0;component_abort(&card);ndis_installed_release_end();
    /* 5. keep fails (the transaction's store): the transaction is refused. */
    r33_setup(0);free(leaving);leaving=r33_copy(PROTO.package);
    n->config_component_sequence[0]=5;n->config_component_persisted[0]=4;r33_keep_result=-EIO;
    assert(ndis_installed_component_release(leaving,NULL,r33_keep,&r33_keeps)==-EIO && !card.release_record);
    r33_keep_result=0;ndis_installed_release_end();
    /* 6. The worker cannot run: past the guard bound the transaction is
     * refused; the removal goes on afterwards and the end reloads what stays installed. */
    r33_setup(0);free(leaving);leaving=r33_copy(PROTO.package);r33_worker_on=false;
    const uint64_t before=clock_us;
    assert(ndis_installed_component_release(leaving,NULL,r33_keep,&r33_keeps)==-ETIMEDOUT);
    assert(clock_us-before>=NDIS_RELEASE_WAIT_US && PROTO.release && PROTO.remove && release_active());
    r33_worker_on=true;r33_worker();assert(!PROTO.package);ndis_installed_release_end();
    /* A package no running component uses: nothing waits. */
    r33_setup(0);leaving->seal[0]^=0xff;removes=r32_removes;
    assert(ndis_installed_component_release(leaving,NULL,r33_keep,&r33_keeps)==0 && PROTO.package && !PROTO.remove && r32_removes==removes);
    ndis_installed_release_end();
    /* Clean up as round 32 does. */
    free(leaving);test_sleep_hook=0;installed[1]=0;
    for(unsigned c=0;c<NDIS_BIND_PROTOCOLS;c++) {
        ndis_package_release(card.component[c].package);ndis_package_release(card.component[c].virtual_package);
        memset(&card.component[c],0,sizeof(card.component[c]));
    }
    card.component_count=0;
    for(unsigned i=0;i<NDIS_HOST_MODULES;i++) { free(card.module[i]);card.module[i]=0; }
    memset(n->modules,0,sizeof(n->modules));n->module_count=0;n->nt.ops.write=0;n->host.state=NDIS_HOST_NEW;
    memset(n->ndis.component,0,sizeof(n->ndis.component));n->ndis.component_count=0;
    memset(n->config_component_sequence,0,sizeof(n->config_component_sequence));
    memset(n->config_component_persisted,0,sizeof(n->config_component_persisted));
    r30_protocol=r30_virtual=false;r30_protocols=1;r32_seal=0;r32_bytes=0;r32_deps=0;card.components_dirty=false;
    components(&card);card.package=own;card.bus_only=own_bus_only;
    puts("PASS round 33 component release before file deletion: removal driven to its end while the transaction waits, newer "
         "values handed back instead of the locked store, comparison held until the end, held image owes a restart, a "
         "component whose earlier image is held kept failed with code 14 until it loads, host stop and keep failure and "
         "guard bound contained");
}
