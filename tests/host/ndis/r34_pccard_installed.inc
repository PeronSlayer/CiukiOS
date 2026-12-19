/* Installed socket fallback with modeled controller and isolated callback
 * transport. The identity/ranking/import/start/stop policy is production. */
struct pcc_dev { uint32_t generation;bool live,removing;unsigned refs;void *client;struct pcc_state state; };
static struct pcc_driver *r15_driver;
static bool r15_allocated,r15_gate;
static bool r15_candidate_withdraw,r15_candidate_nomem;
static unsigned r15_prepares,r15_binds;
int pcc_driver_register(struct pcc_driver *d) { r15_driver=d;return 0; }
uint32_t pcc_generation(struct pcc_dev *d) { return d->generation; }
bool pcc_owned(struct pcc_dev *d,uint32_t g) { return d && d->generation==g && d->live; }
bool pcc_retain(struct pcc_dev *d,uint32_t g) { if(!pcc_owned(d,g)) return false;d->refs++;return true; }
void pcc_release(struct pcc_dev *d) { assert(d->refs);d->refs--; }
void *pcc_client(struct pcc_dev *d) { return d->client; }
void pcc_set_client(struct pcc_dev *d,void *c) { d->client=c; }
int pcc_snapshot(struct pcc_dev *d,uint32_t g,struct pcc_state *s)
{ if(!pcc_owned(d,g)) return -ENODEV;*s=d->state;return 0; }
int pcc_cleanup_snapshot(struct pcc_dev *d,uint32_t g,struct pcc_state *s)
{ if(!d || d->generation!=g || (!d->live && !d->removing)) return -ENODEV;*s=d->state;return 0; }
int pcc_loop_config_owned(struct pcc_dev *d,uint32_t g,struct pcc_state *s,int (*check)(struct pcc_state *,void *),void *ctx)
{ if(!pcc_owned(d,g)) return -ENODEV;s->resource[0]=(struct pcc_resource){0x300,0x31f,0x100};return check(s,ctx); }
int pcc_request_io_owned(struct pcc_dev *d,uint32_t g,struct pcc_state *s)
{ assert(pcc_owned(d,g));d->state=*s;return 0; }
int pcc_enable_device_owned(struct pcc_dev *d,uint32_t g,struct pcc_state *s)
{ assert(pcc_owned(d,g));s->irq=11;d->state=*s;return 0; }
int pcc_release_configuration(struct pcc_dev *d,uint32_t g,struct pcc_state *s)
{ assert(d->generation==g && (d->live || d->removing));(void)s;return 0; }
int pcc_release_io(struct pcc_dev *d,uint32_t g,struct pcc_state *s)
{ assert(d->generation==g && (d->live || d->removing));s->resource[0]=(struct pcc_resource){0};d->state=*s;return 0; }
bool pcc_irq_gate(struct pcc_dev *d,uint32_t g,bool mask)
{ if(!d || d->generation!=g || (!d->live && !d->removing)) return false;r15_gate=mask;return true; }
int pcc_resource_lease(struct pcc_dev *d,uint32_t g,unsigned index,int *claim,uint32_t *generation)
{ if(d->generation!=g || (!d->live && !d->removing) || index || !d->state.resource[0].start) return -ENODEV;*claim=19;*generation=g;return 0; }
static void *r15_pages_alloc(size_t bytes,enum mm_owner owner)
{
    assert(owner==MM_NET);
    if(r15_active && bytes==sizeof(card)) {
        assert(!r15_allocated && cards && cards->starting);
        if(r15_candidate_nomem) return NULL;
        if(r15_candidate_withdraw) cards->present=false;
        r15_allocated=true;memset(&card,0,sizeof(card));return &card;
    }
    return calloc(1,bytes);
}
static void r15_pages_free(void *p,size_t bytes,enum mm_owner owner)
{ (void)bytes;assert(owner==MM_NET);if(p==&card) { assert(r15_allocated);r15_allocated=false; }else free(p); }
int ndis_card_services_native(struct ndis_card_services *s,struct ndis_native *n,struct pcc_dev *d,struct ndis_vxd_card_owner *o)
{ (void)o;assert(n->pccard && n->pccard->device==d);s->native=n;return 1; }
int ndis_vxd_backend_open(struct ndis_vxd_backend *b,uint32_t g,const struct ndis_vxd_vm_owner *vm,const struct ndis_vxd_card_owner *owner)
{ assert(!vm && owner);b->provider.generation=g;return 1; }
bool ndis_native_isa_setup(struct ndis_native *n) { return n->pccard && n->isa.count==2; }
static bool r15_discard_fail;
static unsigned r15_discards;
int ndis_native_discard(struct ndis_native *n)
{
    assert(n==&card.native && n->host.state==NDIS_HOST_NEW && n->pccard && !card.image.entered);
    r15_discards++;if(r15_discard_fail) return 0;
    memset(&n->pccard->backend,0,sizeof(n->pccard->backend));n->memory.vxd_provider=NULL;return 1;
}
static int r15_write(void *ctx,uint32_t at,const void *data,uint32_t bytes)
{ assert(ctx==&card.native && data && at>=0x10000 && at+bytes<=0x10200);return 1; }
int ndis_native_prepare(struct ndis_native *n,struct ntimage *image,const void *file,uint32_t bytes,
    const char *name,uint32_t g,uint32_t budget,uint32_t ib,uint32_t rb,const struct ndis_native_module_source *modules,unsigned count)
{
    (void)modules;assert(r15_active && n==&card.native && file && bytes && name && budget && !count);
    assert(n->pccard && n->memory.vxd_provider==&n->pccard->backend.provider && n->memory.vxd_provider->generation==g);
    r15_prepares++;n->memory.generation=g;n->runtime_base=rb;n->shared_address=rb;
    image->loaded=true;image->pe.base=ib;image->pe.size=4096;
    n->nt.ops.write=r15_write;return 1;
}
int ndis_native_bind(struct ndis_native *n,struct task *task,struct ntimage *image,unsigned index,
    int claim,gen_t cg,const char *owner,uint32_t g,uint32_t dispatcher,uint32_t top,uint32_t stack,
    struct ndis_channel_shared *shared,bool sharing)
{
    (void)task;(void)index;(void)cg;(void)dispatcher;(void)top;(void)stack;(void)shared;
    assert(r15_active && n==&card.native && n->pccard && n->pccard->configured && image==&card.image && claim==-1 && !sharing && owner);
    assert(n->host.port_count==1 && ndis_pccard_claim(n,19,n->pccard->generation));
    n->host.state=NDIS_HOST_LIVE;n->host.generation=g;r15_binds++;return 1;
}
bool kattempt_key_make(struct kattempt_key *key,const char *id,unsigned kind,uint16_t vendor,uint16_t device)
{ (void)vendor;(void)device;assert(key && id && kind==KATTEMPT_ISAPNP);memset(key,0,sizeof(*key));return true; }
int ndis_isa_claim(const struct ndis_cm_assignment *a,const char *owner,struct ndis_isa_claims *c)
{ (void)a;(void)owner;(void)c;assert(!"PC Card must not acquire ISA claims");return -EIO; }
int ndis_isa_activate(unsigned i,const struct ndis_cm_assignment *a,const struct ndis_isa_claims *c)
{ (void)i;(void)a;(void)c;assert(0);return -EIO; }
int ndis_user_grant_window(struct ndis_user_memory *m,unsigned i,int claim,gen_t g,uint32_t physical,uint32_t bytes)
{ (void)m;(void)i;(void)claim;(void)g;(void)physical;(void)bytes;assert(0);return 0; }
int ndis_user_grant_bar(struct ndis_user_memory *m,unsigned i,int claim,gen_t g,uint32_t physical,uint32_t bytes)
{ return ndis_user_grant_window(m,i,claim,g,physical,bytes); }
uint32_t pci_bar_bytes(const struct pci_func *p,unsigned bar) { (void)p;(void)bar;assert(0);return 0; }
const struct resource *registry_get(unsigned h) { (void)h;assert(0);return NULL; }
int registry_claim(enum res_type t,uint32_t s,uint32_t e,const char *o,bool share)
{ (void)t;(void)s;(void)e;(void)o;(void)share;assert(0);return -EIO; }
int registry_activate(int h,gen_t g) { (void)h;(void)g;assert(0);return -EIO; }
int ndis_native_member_join(struct ndis_native *n,const struct pci_func *p,int h,gen_t g)
{ (void)n;(void)p;(void)h;(void)g;assert(0);return 0; }
bool ndis_native_pci_decode(struct ndis_native *n,bool b) { (void)n;(void)b;assert(0);return false; }
bool ndis_native_pci_intx_mask(struct ndis_native *n,bool b) { (void)n;(void)b;assert(0);return false; }
void ndis_native_bus_ops(struct ndis_native *n,struct ndis_bus_ops *o) { (void)n;(void)o;assert(0); }
int ndis_bus_host_begin(struct ndis_bus_host *h,struct ndis_nt_services *nt,struct ndis_services *s,const struct ndis_bus_ops *ops,
    uint32_t base,uint32_t size,uint32_t entry,const char *name,const uint8_t *partial,uint32_t bytes,uint32_t bus)
{ (void)h;(void)nt;(void)s;(void)ops;(void)base;(void)size;(void)entry;(void)name;(void)partial;(void)bytes;(void)bus;assert(0);return 0; }
void ndis_activation_packet(struct ndis_activation *a,bool tx,bool ok)
{ assert(a==&card.activation && ok);if(tx) a->tx=true;else a->rx=true; }
int ndis_activation_probe(struct ndis_activation *a,uint64_t now)
{ (void)now;assert(a==&card.activation && a->state==NDIS_ACT_TESTING);a->attempt=true;return 1; }
int ndis_irda_poll(struct ndis_irda *i,struct ndis_channel *c,struct ndis_activation *a,uint64_t now,uint32_t *token)
{ (void)i;(void)c;(void)a;(void)now;(void)token;assert(0);return -1; }
static void r15_doorbell(void *ctx) { assert(ctx==&card); }
static void r15_traffic(void)
{
    struct ndis_channel_shared *wire=calloc(1,sizeof(*wire));assert(wire);
    uint32_t g=card.native.memory.generation;card.activation.attempt=card.activation.tx=card.activation.rx=false;
    assert(ndis_channel_init(&card.native.channel,wire,g,&card,r15_doorbell,r15_doorbell,tx_done));
    const uint8_t local[6]={2,1,2,3,4,5},peer[6]={2,6,7,8,9,10},ip[4]={192,168,1,1};
    memcpy(card.native.miniport.address,local,6);
    uint8_t frame[60];ndis_arp_probe(frame,peer,ip);memcpy(frame+28,ip,4);
    memcpy(wire->rx.frames[0],frame,sizeof(frame));
    wire->rx.descriptor[0]=(struct ndis_ring_descriptor){g,wire->rx_credit[0],0,offsetof(struct ndis_ring_shared,frames),60};
    wire->rx.published=1;assert(ndis_channel_doorbell(&card.native.channel,g));probe(&card);
    assert(card.activation.rx && !card.activation.tx && card.probe_token && wire->tx.published==1);
    assert(!memcmp(wire->tx.frames[0]+22,local,6) && !memcmp(wire->tx.frames[0]+38,ip,4));
    assert(ndis_channel_tx_complete(&card.native.channel,g,0,card.probe_token,0));
    assert(card.activation.tx && card.activation.rx && !card.probe_token);
    ndis_channel_stop(&card.native.channel,0);free(wire);
}
static const char r15_inf[]=
    "[Version]\nSignature=\"$Chicago$\"\nClass=Net\nProvider=Fixture\nDriverVer=12/03/2001,2.0\n"
    "[Manufacturer]\nFixture=Models\n[Models]\nModel PC Card NIC=Install,PCMCIA\\MEGAHERTZ-CC10BT/2-0128-0103\n"
    "[Install]\nAddReg=Settings\nCopyFiles=Files\nBusType=8\nCharacteristics=4\n"
    "[Settings]\nHKR,,DevLoader,,*ndis\nHKR,,DeviceVxDs,,modelpc.sys\n"
    "HKR,Ndi,Service,,modelpc\n[Files]\nmodelpc.sys\n[DestinationDirs]\nDefaultDestDir=11\n";
static int r15_fetch(void *ctx,const char *name,uint8_t **out,size_t *bytes)
{
    (void)ctx;if(!strcmp(name,"modelpc.inf")) { *bytes=sizeof(r15_inf)-1;*out=malloc(*bytes);assert(*out);memcpy(*out,r15_inf,*bytes);return 0; }
    if(strcmp(name,"modelpc.sys")) return -ENOENT;
    *bytes=64;*out=malloc(*bytes);assert(*out);memset(*out,0x90,*bytes);return 0;
}
static struct ndp_manifest *r15_import(const struct ndis_pccard *c)
{
    struct dp_plan *plan=calloc(1,sizeof(*plan));assert(plan);char why[160];
    int e=dp_parse_nonpci_media(plan,"modelpc.inf",&c->key,c->identity.hardware_ids,c->identity.compatible_ids,2,0x409,NULL,0,r15_fetch,NULL,why);
    if(e) fprintf(stderr,"PC Card importer: %s (%d)\n",why,e);
    assert(!e && !strcmp(plan->manifest.service,"modelpc") && !strcmp(plan->manifest.hardware_id,c->identity.hardware_ids));
    struct ndp_manifest *m=malloc(plan->manifest.size);assert(m);memcpy(m,&plan->manifest,plan->manifest.size);free(plan);
    m->enabled=1;m->files[m->binary].bytes=64;return m;
}
static struct installed *r15_held;
static void r15_candidate_release_sleep(void)
{
    assert(cards && cards->starting && !cards->present && !cards->installed);
    cards->starting=false;test_sleep_hook=NULL;
}
static void r15_release_sleep(void)
{
    assert(r15_held && !r15_held->native.pccard->present && !installed_use(r15_held));
    installed_unuse(&r15_held);r15_held=NULL;test_sleep_hook=NULL;
}
static void round34_pccard_installed(void)
{
    unsigned saved_starts=r26_starts;
    struct installed saved=card;struct installed *saved_installed[NDIS_HOST_MAX];
    memcpy(saved_installed,installed,sizeof(installed));memset(installed,0,sizeof(installed));
    r15_active=true;
    assert(!ndis_pccard_register() && r15_driver);
    struct pcc_dev d={.generation=51,.live=true,.refs=1,.state={.socket=0,.func_id=6,
        .has_func_id=true,.has_manf_id=true,.has_card_id=true,.manf_id=0x128,.card_id=0x103,
        .prod_id={"MEGAHERTZ","CC10BT/2"}}};
    struct pcc_state identity_state=d.state;struct ndis_isa_identity identity;struct ndp_device identity_key;
    identity_state.prod_id[0]=NULL;identity_state.functions=2;
    assert(!ndis_pccard_identity(&identity_state,&identity,&identity_key) &&
        !strcmp(identity.hardware_ids,"PCMCIA\\UNKNOWN_MANUFACTURER-DEV0-0128-0103"));
    char long_product[65];memset(long_product,'A',64);long_product[64]=0;
    identity_state.prod_id[0]=identity_state.prod_id[1]=long_product;
    assert(!ndis_pccard_identity(&identity_state,&identity,&identity_key) && strlen(identity.hardware_ids)==151 && strlen(identity.device_id)==63);
    assert(identity_key.vendor==0x128 && identity_key.device==0x103 && ndp_device_valid(&identity_key));
    assert(!r15_driver->probe(&d,&d.state) && cards && d.refs==2 && r15_schedules==1);
    assert(!strcmp(cards->identity.hardware_ids,"PCMCIA\\MEGAHERTZ-CC10BT/2-0128-0103"));
    assert(cards->key.slot==NDIS_ISA_PCCARD && ndp_device_valid(&cards->key));
    struct kmod_device early,late;
    assert(!ndis_installed_isa_kmod_device(CIUKI_ISA_DEVICE_BASE+NDIS_ISA_DEVICES,&early));
    cards->generation+=0x10000u;d.generation+=0x10000u;
    assert(!ndis_installed_isa_kmod_device(CIUKI_ISA_DEVICE_BASE+NDIS_ISA_DEVICES,&late) && memcmp(&early,&late,sizeof(early)));
    cards->generation-=0x10000u;d.generation-=0x10000u;
    /* Production installed match consumes exactly the best ranked package. */
    struct ndis_nonpci_package list[2]={0};
    for(unsigned i=0;i<2;i++) {
        list[i].package=r15_import(cards);
        struct ndp_manifest *m=list[i].package;
        strcpy(m->driver_version,i?"12/03/2001,2.0":"12/03/2000,1.0");strcpy(list[i].path,"C:/System/Drivers/modelpc");
    }
    assert(ndis_pccard_package(cards,list,2)==1);
    assert(ndis_pccard_admit(0,list[1].package));
    cards->present=false;assert(!ndis_pccard_admit(0,list[1].package));cards->present=true;
    strcpy(list[0].package->driver_version,list[1].package->driver_version);
    assert(ndis_pccard_package(cards,list,2)==0); /* full tie: INF order */
    strcpy(list[0].package->driver_version,"12/03/2000,1.0");
    list[1].package->device.function++;assert(ndis_pccard_package(cards,list,2)==0);list[1].package->device.function--;
    list[1].package->enabled=0;assert(ndis_pccard_package(cards,list,2)==0);list[1].package->enabled=1;
    cards->present=false;assert(ndis_pccard_package(cards,list,2)==-1);cards->present=true;
    struct installed *fresh[NDIS_HOST_MAX];unsigned count=0;
    r15_candidate_nomem=true;pccard_candidates_with(fresh,&count,list,2);r15_candidate_nomem=false;
    assert(!count && !cards->starting && !cards->installed && !r15_allocated && list[1].package);
    r15_candidate_withdraw=true;pccard_candidates_with(fresh,&count,list,2);r15_candidate_withdraw=false;
    assert(!count && !cards->starting && !cards->installed && !r15_allocated && list[1].package);
    cards->starting=true;test_sleep_hook=r15_candidate_release_sleep;
    assert(!ndis_installed_pccard_remove(cards) && !test_sleep_hook);cards->present=true;
    pccard_candidates_with(fresh,&count,list,2);
    assert(count==1 && fresh[0]==&card && cards->installed==&card && !list[1].package);
    free(list[0].package);
    installed_initial_unuse(&fresh[0]);
    assert(!card.users && !cards->starting);
    cards->retained=true;assert(ndis_pccard_configure(cards)==-ENODEV);cards->retained=false;
    assert(ndis_pccard_configure(cards)==0 && cards->configured && r15_gate);
    card.native.memory.generation=7;
    assert(ndis_pccard_grants(&card.native) && card.native.host.port_count==1 && card.native.port_claim[0]==19);
    assert(ndis_pccard_claim(&card.native,19,51) && !ndis_pccard_claim(&card.native,19,50));
    /* The initial start must traverse production start, not a row fabricated
     * as RUNNING. Its prepare/bind/DriverEntry transport is modeled below. */
    assert(ndis_pccard_provider(cards,&card.native,7));card.native.memory.vxd_provider=&cards->backend.provider;
    card.prepared=card.claimed=true;r15_discard_fail=true;
    assert(!pccard_unentered_stop(&card) && card.prepared && card.claimed && cards->configured);
    r15_discard_fail=false;assert(pccard_unentered_stop(&card) && !card.prepared && !card.claimed && !cards->configured && r15_discards==2);
    assert(card.native.host.state==NDIS_HOST_STOPPED && card.native.host.idle_proved);
    r32_bytes=64;r32_deps=0;r30_protocol=false;
    card.native.host.port_count=0;
    assert(start(&card));
    assert(r15_prepares==1 && r15_binds==1 && r15_starts==1);
    struct ndis_native *lease=ndis_installed_native_acquire(0);
    assert(lease==&card.native && card.users==1);
    ndis_installed_native_release(&lease);assert(!lease && !card.users);
    struct ciuki_isa_device row={.index=NDIS_ISA_DEVICES};
    assert(!ndis_installed_isa_query(&row) && row.origin==CIUKI_ISA_ORIGIN_PCCARD && row.total==NDIS_ISA_DEVICES+1 &&
        (row.flags&CIUKI_ISA_DEVICE_RUNNING) && row.device.bus_type==CIUKI_BUS_PCMCIA &&
        row.device.generation==51 &&
        !strcmp(row.device.driver,"modelpc") && !strcmp(row.device.name,"Model PC Card NIC") && row.resource_count==2);
    uint32_t stable_id=row.device.id;
    r34_isa_nodes=3;row.index=NDIS_ISA_DEVICES;
    assert(!ndis_installed_isa_query(&row) && row.device.id==stable_id && row.total==NDIS_ISA_DEVICES+1);
    r34_isa_nodes=0;
    r15_traffic();
    assert(ndis_installed_nonpci_stop(&cards->key)==0 && card.native.host.state==NDIS_HOST_STOPPED);
    assert(start(&card));r15_traffic();
    r15_held=installed_use(&card);assert(r15_held && card.users==1);test_sleep_hook=r15_release_sleep;
    d.live=false;d.removing=true;r15_driver->remove(&d);d.removing=false;
    assert(!r15_held && !test_sleep_hook);
    assert(!cards->present && !cards->installed && !cards->retained && !r15_allocated);
    assert(!installed_use(&card)); /* slot fetched before its retirement */
    assert(!ndis_installed_native_acquire(0));
    struct pcc_dev next=d;next.generation++;next.live=true;next.refs=1;next.client=NULL;
    assert(!r15_driver->probe(&next,&next.state) && ndis_pccard_count()==1 && d.refs==1 && next.refs==2);
    list[0].package=r15_import(cards);count=0;
    pccard_candidates_with(fresh,&count,list,1);assert(count==1);installed_initial_unuse(&fresh[0]);
    assert(start(&card));r15_traffic();assert(r15_prepares==3 && r15_starts==3);
    next.live=false;next.removing=true;r15_driver->remove(&next);next.removing=false;
    struct ndis_pccard *c=cards;cards=NULL;pcc_release(c->device);kpages_free_owner(c,sizeof(*c),MM_NET);
    assert(next.refs==1);r26_starts=saved_starts;r15_active=false;card=saved;memcpy(installed,saved_installed,sizeof(installed));
    puts("PASS installed PC Card identity, ranking, insertion, INF import, initial start, ARP RX/TX, Stop, surprise removal and fresh reinsertion");
}
