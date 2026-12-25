/* fx-ndis round 33 (agent B, decision 3c): the installed worker's side of a
 * devnode bus package replaced or removed while its driver drives the
 * devnode (installed.c child_buses_hot). The bus calls are scripted here
 * (miniport_test.c r33b_bus.inc runs bus.c's real ones): a replaced package
 * leaves its devnode in place, its DriverUnload and image go to the held
 * release, the new package loads only after that release, then the walk;
 * the network child below the devnode restarts the host; a veto waits for
 * the restart; an image still held marks the devnode code 14. Included by
 * installed_test.c. SPDX-License-Identifier: GPL-2.0-only */
static unsigned r33b_removes,r33b_adds,r33b_walks,r33b_releases;static int r33b_held;static bool r33b_remove_refused;
static char r33b_dated[96];static uint32_t r33b_release_args[3];
int ndis_bus_host_driver_remove(struct ndis_bus_host *h,unsigned d)
{
    assert(h==card.bus_host);r33b_removes++;
    if(r33b_remove_refused) return 0;
    assert(d<h->bus.driver_count);h->replacing=d+1u;h->replace_done=false;h->replace_result=0;return 1;
}
int ndis_bus_add_driver(struct ndis_bus *b,const char *matching_id,uint32_t image_start,uint32_t image_size,uint32_t entry,
                        const char *service,const char *name)
{
    (void)image_size;(void)entry;(void)name;assert(b==&card.bus_host->bus && matching_id && service && b->driver_count<b->driver_capacity);
    r33b_adds++;struct ndis_bus_driver *v=&b->drivers[b->driver_count];memset(v,0,sizeof(*v));
    snprintf(v->matching_id,sizeof(v->matching_id),"%s",matching_id);v->image_start=image_start;return (int)b->driver_count++;
}
int ndis_bus_driver_dated(struct ndis_bus *b,unsigned index,const char *driver_ver)
{ assert(index<b->driver_count);snprintf(r33b_dated,sizeof(r33b_dated),"%s",driver_ver);return 1; }
void ndis_bus_net_dated(struct ndis_bus *b,const char *driver_ver) { (void)b;(void)driver_ver; }
int ndis_bus_host_walk(struct ndis_bus_host *h) { assert(h==card.bus_host);r33b_walks++;return 1; }
int ndis_native_driver_release(struct ndis_native *n,uint32_t driver,uint32_t unload,int module)
{ assert(n==&card.native);r33b_releases++;r33b_release_args[0]=driver;r33b_release_args[1]=unload;r33b_release_args[2]=(uint32_t)module;return 1; }
int ndis_native_driver_held(struct ndis_native *n,uint32_t driver) { assert(n==&card.native && driver==r33b_release_args[0]);return r33b_held; }
static unsigned r33b_restarts;
/* Round 33 (lead follow-up): the network child halted and bound again in place. */
static unsigned r33b_net_halts,r33b_rebinds,r33b_readapts;
int ndis_bus_net_halted(struct ndis_bus *b)
{ assert(b==&card.bus_host->bus && b->net_halt_wanted);r33b_net_halts++;b->net_halted=true;return 1; }
int ndis_bus_host_rebind(struct ndis_bus_host *h)
{
    assert(h==card.bus_host);r33b_rebinds++;
    if(!h->rebind || h->replacing || h->reenumerating) return 0;
    h->rebind=false;h->state=NDIS_BUS_HOST_ENUMERATING;return 1;
}
int ndis_mp_readapt(struct ndis_miniport *m)
{
    assert(m==&card.native.miniport && m->state==NDIS_MP_STOPPED && m->admin_halted);r33b_readapts++;
    m->admin_halted=false;m->state=NDIS_MP_INITIALIZING;return 1;
}
static int r33b_restart(const struct pci_func *p,bool enabled) { (void)p;(void)enabled;r33b_restarts++;return 0; }
static int r33b_read(void *ctx,uint32_t at,void *out,uint32_t bytes)
{ (void)ctx;assert(at==0x5000u+0x34u && bytes==4);const uint32_t unload=0x01901000u;memcpy(out,&unload,4);return 1; }
static void r33b_template(struct ndp_manifest *m,uint8_t seal,const char *version)
{
    memset(m,0,sizeof(*m));m->version=NDP_VERSION;m->size=sizeof(*m);m->tail.kind=NDP_KIND_BUS;m->file_count=1;
    strcpy(m->hardware_id,"R32\\CHILDBUS");strcpy(m->service,"cbus");strcpy(m->package,"cbus-pkg");strcpy(m->name,"Model Child Bus");
    strcpy(m->files[0].name,"cbus.sys");m->files[0].bytes=4096;m->seal[0]=seal;snprintf(m->driver_version,sizeof(m->driver_version),"%s",version);
}
static struct ndp_manifest *r33b_copy(const struct ndp_manifest *t)
{ struct ndp_manifest *m=malloc(sizeof(*m));assert(m);memcpy(m,t,sizeof(*m));return m; }
static void round33b_installed(void)
{
    struct ndis_native *n=&card.native;struct installed *saved=installed[0];
    struct ndis_bus_host *host=calloc(1,sizeof(*host));assert(host);
    static struct ndp_manifest v1,v2,v3;r33b_template(&v1,1,"01/01/2002,1.0");r33b_template(&v2,2,"06/01/2003,2.0");r33b_template(&v3,3,"");
    static struct ndis_native_module old;memset(&old,0,sizeof(old));strcpy(old.name,"CBUS.SYS");old.image.pe.base=0x01900000u;
    /* A running host: C0 driven by the child bus package (driver 0), C1 the network child. */
    installed[0]=&card;card.pci=(struct pci_func){.dev=9};card.bus_host=host;card.bus_only=false;card.control_busy=false;
    card.activation.state=NDIS_ACT_READY;n->host.state=NDIS_HOST_LIVE;n->host.depth=0;n->nt.ops.read=r33b_read;
    n->modules[0]=&old;n->module_count=1;
    host->state=NDIS_BUS_HOST_READY;host->child=1;host->bus.children=host->bus.capacity=2;
    host->bus.child=calloc(2,sizeof(*host->bus.child));host->bus.drivers=calloc(4,sizeof(*host->bus.drivers));
    assert(host->bus.child && host->bus.drivers);host->bus.driver_capacity=4;host->bus.driver_count=1;
    struct ndis_bus_child *c0=&host->bus.child[0];
    strcpy(c0->device_id,"R32\\CHILDBUS");memcpy(c0->hardware_ids,"R32\\CHILDBUS\0",14);c0->device_ok=c0->hardware_ok=true;
    c0->driver=1;c0->added=c0->started=true;
    strcpy(host->bus.drivers[0].matching_id,"R32\\CHILDBUS");host->bus.drivers[0].image_start=0x01900000u;host->bus.drivers[0].object=0x5000u;
    host->bus.drivers[0].state=NDIS_BUS_DRIVER_ENTERED;host->bus.drivers[0].devices=1;
    card.child_bus[0].package=r33b_copy(&v1);card.child_bus_count=1;
    r32_child_bus_ids[0]="R32\\CHILDBUS";r32_child_bus_ids[1]=0;r33b_child_bus[0]=&v1;r32_bytes=4096;r32_deps=0;r32_load_ok=1;
    /* Unchanged: nothing moves; a driven devnode is not busy any more (round 32 refused its package). */
    card.child_buses_dirty=true;child_buses_hot(&card);
    assert(!card.child_buses_dirty && !r33b_removes && !card.child_bus_replace.phase && !ndis_installed_devnode_busy(&card.pci,"R32\\CHILDBUS"));
    /* Replaced (another seal): the old driver leaves its devnode in place first. */
    r33b_child_bus[0]=&v2;card.child_buses_dirty=true;child_buses_hot(&card);
    assert(r33b_removes==1 && host->replacing==1 && card.child_bus_replace.phase==1 && card.child_buses_dirty && !r33b_adds);
    assert(ndis_installed_devnode_busy(&card.pci,"R32\\CHILDBUS") && !ndis_installed_devnode_busy(&card.pci,"R32\\OTHER"));
    child_buses_hot(&card);assert(card.child_bus_replace.phase==1 && r33b_removes==1);      /* the bus still removing */
    /* Removed in place: its DriverUnload (DRIVER_OBJECT+0x34) and image go to the held release. */
    host->replacing=0;host->replace_done=true;host->replace_result=1;host->bus.drivers[0].state=NDIS_BUS_DRIVER_RETIRED;
    c0->driver=0;c0->added=c0->started=false;host->bus.drivers[0].devices=0;
    child_buses_hot(&card);
    assert(card.child_bus_replace.phase==2 && r33b_releases==1 && r33b_release_args[0]==0x5000u && r33b_release_args[1]==0x01901000u &&
           r33b_release_args[2]==0 && !card.child_bus_count && !host->replace_done);
    /* Release in progress: the new package waits (bounded). */
    r33b_held=1;child_buses_hot(&card);assert(card.child_bus_replace.phase==2 && !r33b_adds);
    /* Gone, but the image name still loaded (held by its device objects):
     * the new image cannot load; the devnode needs the restart (code 14). */
    clock_us+=6000000;child_buses_hot(&card);
    assert(!card.child_bus_replace.phase && !r33b_adds && c0->problem==NDIS_PNP_PROBLEM_NEED_RESTART && !strcmp(c0->problem_reason,"restart-needed"));
    /* Released: the new package loads, is dated and walked onto C0. */
    c0->problem=0;c0->problem_reason=0;n->modules[0]=0;r33b_held=0;
    card.child_buses_dirty=true;child_buses_hot(&card);
    assert(r33b_adds==1 && r33b_walks==1 && card.child_bus_count==1 && card.child_bus[0].package->seal[0]==2 &&
           !strcmp(r33b_dated,"06/01/2003,2.0") && host->bus.driver_count==2 && n->modules[0] && !strcmp(n->modules[0]->name,"CBUS.SYS"));
    host->bus.drivers[1].image_start=n->modules[0]->image.pe.base=0x01a00000u;host->bus.drivers[1].object=0x5000u;
    host->bus.drivers[1].state=NDIS_BUS_DRIVER_ENTERED;c0->driver=2;c0->added=c0->started=true;
    /* Replaced again while the network child lies below the devnode: the
     * host restarts (rescan); nothing loads. */
    r33b_child_bus[0]=&v3;card.child_buses_dirty=true;child_buses_hot(&card);assert(r33b_removes==2 && card.child_bus_replace.phase==1);
    host->replacing=0;host->replace_done=true;host->replace_result=-EXDEV;
    child_buses_hot(&card);
    assert(card.child_bus_replace.phase==3 && card.child_buses_restart && !card.child_buses_dirty && card.child_bus_count==1 && r33b_adds==1);
    card.child_buses_dirty=true;child_buses_hot(&card);assert(r33b_removes==2 && card.child_bus_replace.phase==3);   /* until the restart */
    child_buses(&card,0);assert(!card.child_bus_replace.phase && !card.child_bus_count);                   /* the start's lookup */
    card.child_buses_restart=false;card.child_bus[0].package=r33b_copy(&v2);card.child_bus_count=1;
    /* A veto: Windows asks for a restart; nothing more changes until it. */
    card.child_buses_dirty=true;child_buses_hot(&card);assert(r33b_removes==3 && card.child_bus_replace.phase==1);
    host->replacing=0;host->replace_done=true;host->replace_result=-EBUSY;
    child_buses_hot(&card);assert(card.child_bus_replace.phase==3 && !card.child_buses_dirty && card.child_bus_count==1);
    card.child_buses_dirty=true;child_buses_hot(&card);assert(r33b_removes==3 && card.child_bus_replace.phase==3 && r33b_adds==1);
    assert(!ndis_installed_devnode_busy(&card.pci,"R32\\CHILDBUS"));
    /* The bus refusing the removal (busy): retried at the next pass. */
    card.child_bus_replace.phase=0;r33b_remove_refused=true;card.child_buses_dirty=true;child_buses_hot(&card);
    assert(r33b_removes==4 && !card.child_bus_replace.phase && card.child_buses_dirty);r33b_remove_refused=false;
    /* A bus without a running network function changes devnode packages in
     * place too (no restart): the rescan marks it for its service loop. */
    card.activation.state=NDIS_ACT_BUS;card.child_buses_dirty=false;
    child_installed_with(r33b_restart);assert(card.child_buses_dirty && card.activation.state==NDIS_ACT_BUS && !r33b_restarts);
    /* Clean up. */
    for(unsigned k=0;k<card.child_bus_count;k++) ndis_package_release(card.child_bus[k].package);
    memset(card.child_bus,0,sizeof(card.child_bus));card.child_bus_count=0;memset(&card.child_bus_replace,0,sizeof(card.child_bus_replace));
    card.child_buses_dirty=card.child_buses_restart=false;
    for(unsigned i=0;i<NDIS_HOST_MODULES;i++) { free(card.module[i]);card.module[i]=0; }
    memset(n->modules,0,sizeof(n->modules));n->module_count=0;n->nt.ops.read=0;n->host.state=NDIS_HOST_NEW;
    r32_child_bus_ids[0]=0;r33b_child_bus[0]=0;r32_bytes=0;card.bus_host=0;card.activation.state=NDIS_ACT_NEW;installed[0]=saved;
    free(host->bus.child);free(host->bus.drivers);free(host);
    puts("PASS round 33 devnode bus package replaced in place in the installed worker: the old driver leaves its devnode, "
         "its unload and image to the held release, then the new package and the walk; network child below: host restart; "
         "veto: restart; image still held: code 14 (agent B)");
}
/* fx-ndis round 33 (lead follow-up, "restart that device alone"): the
 * network child below the replaced devnode. The bus removal waits before its
 * REMOVE: the worker halts the miniport (protocols first, admin_halted),
 * reports it (ndis_bus_net_halted); after the replacement it selects,
 * attaches and starts the child again and runs MiniportInitialize on the
 * kept registration (ndis_mp_readapt); the netif goes down and up. No
 * matching device is the child's own problem; a halt that never ends stops
 * the host. */
static void round33b_installed_net(void)
{
    struct ndis_native *n=&card.native;struct installed *saved=installed[0];struct ndp_manifest *own=card.package;
    const bool upper_live=n->upper.live;struct netif *own_netif=n->netif;
    struct ndis_bus_host *host=calloc(1,sizeof(*host));assert(host);
    static struct ndp_manifest child;memset(&child,0,sizeof(child));strcpy(child.hardware_id,"R32\\NET_0001");strcpy(child.name,"Model Network Device");
    static struct netif netif;memset(&netif,0,sizeof(netif));netif.running=true;
    installed[0]=&card;card.pci=(struct pci_func){.dev=9};card.bus_host=host;card.bus_only=false;card.package=&child;card.control_busy=false;
    card.activation.state=NDIS_ACT_READY;n->host.state=NDIS_HOST_LIVE;n->host.depth=0;n->upper.live=false;n->netif=&netif;
    struct ndis_miniport *m=&n->miniport;m->state=NDIS_MP_RUNNING;m->admin_halted=false;m->control.live=false;
    host->state=NDIS_BUS_HOST_READY;host->child=0;host->bus.children=host->bus.capacity=1;
    host->bus.child=calloc(1,sizeof(*host->bus.child));host->bus.drivers=calloc(1,sizeof(*host->bus.drivers));
    assert(host->bus.child && host->bus.drivers);host->bus.driver_count=host->bus.driver_capacity=1;
    r32_child_bus_ids[0]=0;memset(&card.child_net,0,sizeof(card.child_net));
    const unsigned attaches0=r27_attaches,child_starts0=r27_child_starts;   /* round 26's case counts its own */
    /* The removal reached the child's REMOVE: the miniport halts in place. */
    card.child_bus_replace.phase=1;card.child_bus_replace.driver=0;host->replacing=1;host->bus.net_child=1;host->bus.net_halt_wanted=true;
    unsigned halts0=halts,stops0=host_stops;clock_us=0;
    child_buses_hot(&card);
    assert(card.child_net.halting && m->admin_halted && m->state==NDIS_MP_HALTING && halts==halts0+1 && !r33b_net_halts);
    assert(!netif.running && netif.administratively_down && !strcmp(netif.reason,"child_device_restarting") && !strcmp(card.reason,"child_device_restarting"));
    child_buses_hot(&card);assert(!r33b_net_halts);                               /* MiniportHalt still running */
    ndis_native_poll(n);assert(m->state==NDIS_MP_STOPPED);
    child_buses_hot(&card);assert(r33b_net_halts==1 && !card.child_net.halting && host->bus.net_halted);
    /* The replacement ended with the child removed: no package to load; the
     * child is selected again once nothing runs on the bus. */
    host->replacing=0;host->replace_done=true;host->replace_result=1;host->rebind=true;host->state=NDIS_BUS_HOST_ENUMERATED;
    host->child=NDIS_BUS_NO_CHILD;host->bus.drivers[0].state=NDIS_BUS_DRIVER_RETIRED;
    child_buses_hot(&card);
    assert(!card.child_bus_replace.phase && card.child_net.rebind==1 && r33b_rebinds==1 && host->state==NDIS_BUS_HOST_ENUMERATING);
    assert(card.child_buses_dirty && !strcmp(card.reason,"enumerating_child_device"));
    memset(r27_state,0,sizeof(r27_state));r26_polls=0;r26_poll[0]=-EAGAIN;r26_poll[1]=0;r27_state[1]=NDIS_BUS_HOST_ENUMERATED;
    child_buses_hot(&card);assert(card.child_net.rebind==1);                      /* the selection still running */
    host->child=0;unsigned attaches=r27_attaches,starts=r27_child_starts;
    child_buses_hot(&card);
    assert(card.child_net.rebind==2 && r27_attaches==attaches+1 && r27_child_starts==starts+1 && host->state==NDIS_BUS_HOST_STARTING);
    assert(n->services.child.name==child.name && !strcmp(r26_id,"R32\\NET_0001"));
    r26_poll[2]=0;r27_state[2]=NDIS_BUS_HOST_READY;child_buses_hot(&card);
    assert(card.child_net.rebind==3 && r33b_readapts==1 && m->state==NDIS_MP_INITIALIZING && !netif.running);
    child_buses_hot(&card);assert(card.child_net.rebind==3);
    m->state=NDIS_MP_RUNNING;child_buses_hot(&card);
    assert(!card.child_net.rebind && !card.child_buses_dirty && netif.running && !netif.administratively_down && !strcmp(card.reason,"running"));
    assert(host_stops==stops0 && n->host.state==NDIS_HOST_LIVE && card.activation.state==NDIS_ACT_READY);
    /* The new bus driver does not report the network device: the child's
     * own problem (code 28), the bus and the host run on. */
    host->rebind=true;host->state=NDIS_BUS_HOST_ENUMERATED;host->child=NDIS_BUS_NO_CHILD;host->child_problem=28;host->child_reason="no-matching-child";
    r26_polls=0;r26_poll[0]=0;r27_state[0]=NDIS_BUS_HOST_ENUMERATED;
    card.child_buses_dirty=true;child_buses_hot(&card);child_buses_hot(&card);
    assert(!card.child_net.rebind && !strncmp(card.reason,"bus_running_child_problem_28:no-matching-child",46) && n->host.state==NDIS_HOST_LIVE);
    /* A MiniportHalt that never ends stops the host (contained). */
    m->state=NDIS_MP_RUNNING;m->admin_halted=false;halt_hangs=true;memset(&card.child_net,0,sizeof(card.child_net));
    card.child_bus_replace.phase=1;host->replacing=1;host->replace_done=false;host->bus.net_child=1;host->bus.net_halt_wanted=true;host->bus.net_halted=false;
    clock_us=0;child_buses_hot(&card);ndis_native_poll(n);assert(m->state==NDIS_MP_HALTING);
    clock_us=NDIS_BIND_PENDING_US+NDIS_CHILD_HALT_US;child_buses_hot(&card);
    assert(host_stops==stops0+1 && n->host.state==NDIS_HOST_QUARANTINED && !card.child_net.halting);
    halt_hangs=false;
    /* Clean up. */
    memset(&card.child_bus_replace,0,sizeof(card.child_bus_replace));memset(&card.child_net,0,sizeof(card.child_net));
    card.child_buses_dirty=false;m->state=NDIS_MP_NEW;m->admin_halted=false;n->netif=own_netif;n->upper.live=upper_live;
    n->host.state=NDIS_HOST_NEW;card.bus_host=0;card.package=own;card.activation.state=NDIS_ACT_NEW;installed[0]=saved;
    memset(&n->services.child,0,sizeof(n->services.child));r27_attaches=attaches0;r27_child_starts=child_starts0;
    memset(r27_state,0,sizeof(r27_state));r26_polls=0;
    free(host->bus.child);free(host->bus.drivers);free(host);
    puts("PASS round 33 network child restarted alone in the installed worker: MiniportHalt in place before its REMOVE, "
         "the netif down, the child selected, attached and started again, MiniportInitialize on the kept registration; "
         "no matching device is the child's problem; a halt hang stops the host (agent B)");
}
