/* F2-41: applets, synthetic inventory, Properties, next-boot edits and
 * review renders through the production toolkit. SPDX-License-Identifier: MIT */
#include "present_stub.h"
#include "control.h"
#include "acc_test.h"
#include "device_fixture.h"
#include "display_fixture.h"
#include <time.h>
static struct cp_app app;
static struct du_ui ui;
static uint32_t pixels[CP_WIDTH * CP_HEIGHT], portrait[256 * 256];
static struct ciuki_devices_info sample;
static uint64_t monotonic_ns = 9000000000ull;
static uint64_t monotonic(void *ctx) { (void)ctx; return monotonic_ns; }
static int fail_query, fail_save, loads, queries, saves;
static int pack_installs, pack_removes;
static int pack_scan(void *ctx,const char *root,char names[][192],unsigned cap)
{ (void)ctx; assert(!strcmp(root,"/media") && cap>=2); strcpy(names[0],"rejected.inf"); strcpy(names[1],"synthetic.inf"); return 2; }
/* fx-ndis round 18 (lead decision 1): with pack_need_media, synthetic.inf's
 * Windows 98 file RTNIC.SYS is on no media until the "Insert Disk" answer
 * names /media/WIN98; the preview's root (here "/", standing for the folder
 * both locations share) is the one the installation reads. Cancel previews
 * the NT install. */
static int pack_need_media, pack_previews_with_disk;
static const char *pack_expected_root="/media";
static int pack_preview(void *ctx,struct dp_plan *p,const char *root,const char *inf,const struct ndp_device *d,
                        const char *disk,unsigned flags,char reason[160])
{
    (void)ctx; (void)root; assert(d->vendor==0x10ec);
    if(!strcmp(inf,"rejected.inf")) { strcpy(reason,"No exact NT x86 model match."); return -EINVAL; }
    memset(p,0,sizeof(*p)); struct ndp_manifest *m=&p->manifest; m->device=*d;
    if(disk) pack_previews_with_disk++;
    if(pack_need_media && !(flags&DP_MEDIA_CANCELLED) && (!disk || strcmp(disk,"/media/WIN98"))) {
        strcpy(p->need_file,"RTNIC.SYS");strcpy(p->need_disk,"Synthetic Driver Disk");strcpy(p->need_path,disk?disk:"/media");
        strcpy(reason,"The Windows 98 file RTNIC.SYS is not on the installation media.");return DP_NEED_MEDIA;
    }
    if(pack_need_media && disk && !(flags&DP_MEDIA_CANCELLED)) strcpy(p->root,"/");
    strcpy(m->name,pack_need_media?(flags&DP_MEDIA_CANCELLED?"Synthetic Adapter (NT)":"Synthetic Adapter (Windows 98)"):"Synthetic Adapter"); strcpy(m->provider,"Synthetic Provider"); strcpy(m->driver_version,"1.2.3.4");
    strcpy(m->hardware_id,"PCI\\VEN_10EC&DEV_8139"); strcpy(m->service,"Synthetic"); strcpy(m->reason,NDP_DISABLED);
    m->file_count=3; strcpy(m->files[0].name,"synthetic.inf"); strcpy(m->files[1].name,"mini.sys"); strcpy(m->files[2].name,"support.dat"); return 0;
}
/* fx-ndis round 14: with pack_cancel set the installation runs on a worker;
 * this one waits (at most 10 s) for the progress dialog's Cancel, as a
 * co-installer waiting on its own dialog does. */
static int pack_async, pack_cancel_flag, pack_cancel_calls;
static void pack_cancel(void *ctx,int request)
{ (void)ctx; pack_cancel_calls++; __atomic_store_n(&pack_cancel_flag,request,__ATOMIC_RELEASE); }
static int pack_install(void *ctx,const struct dp_plan *p,const char *root,char reason[160])
{
    (void)ctx; assert(!p->manifest.enabled && !strcmp(root,pack_expected_root)); pack_installs++;
    if(pack_async) {
        for(unsigned i=0;i<1000 && !__atomic_load_n(&pack_cancel_flag,__ATOMIC_ACQUIRE);i++) nanosleep(&(struct timespec){0,10000000L},NULL);
        if(!__atomic_load_n(&pack_cancel_flag,__ATOMIC_ACQUIRE)) { strcpy(reason,"never cancelled"); return -ETIMEDOUT; }
        strcpy(reason,"The installation was cancelled. No change was made."); return -ECANCELED;
    }
    strcpy(reason,NDP_DISABLED); return 0;
}
static int pack_remove(void *ctx,const struct ndp_device *d,int child,char reason[160])
{ (void)ctx; assert(d->vendor==0x10ec && !child); pack_removes++; strcpy(reason,"Driver package removed. Native driver remains the default."); return 0; }

static int hwid_queries;
static int hwid_lookup(void *ctx, unsigned vendor, unsigned device, char *out, size_t size)
{ (void)ctx; hwid_queries++; return cp_hwid_lookup_json("{\"8086:2415\": \"Pack AC97 device\", \"8086:2485\": \"Intel ICH3 AC97 audio\", \"5333:8c2e\": \"S3 SuperSavage IX/C SDR\"}", vendor, device, out, size); }
static int usb_hwid_lookup(void *ctx, unsigned vendor, unsigned device, char *out, size_t size)
{ (void)ctx; return cp_hwid_lookup_json("{\"1234:0001\": \"USB Pack Keyboard\"}", vendor, device, out, size); }
static int display(void *ctx,struct ciuki_display_info *out) { (void)ctx; display_fixture(out); return 0; }
static int engine(void *ctx,struct ciuki_accel_info *out)
{ (void)ctx; *out=(struct ciuki_accel_info){.driver=CIUKI_ACCEL_DRIVER_LEGACY_NATIVE,.capabilities=3}; return 0; }
static int network(void *ctx,struct ciuki_net_state *out)
{ (void)ctx; *out=(struct ciuki_net_state){.version=CIUKI_NET_VERSION,.size=sizeof(*out),.present=1,.link=CIUKI_NET_LINK_UP}; return 0; }
static int mixer(void *ctx,int *volume,int *muted) { (void)ctx; *volume=70; *muted=0; return 0; }
static int log_error;
static int log_read(void *ctx,uint32_t offset,char *out,size_t cap,size_t *length,uint32_t *total)
{
    (void)ctx; if (log_error) return -ENOENT;
    static const char line[]="Ciuki boot log: device ready\n";
    *total=320u*1024; *length=offset<*total ? *total-offset : 0;
    if (*length>cap) *length=cap;
    for (size_t k=0;k<*length;k++) out[k]=line[(offset+k)%(sizeof(line)-1)];
    return 0;
}
static int action(void *ctx) { (void)ctx; return 0; }
static int autoplay(void *ctx,struct ap_preference *out,unsigned capacity) { (void)ctx; (void)out; (void)capacity; return 0; }
static char boot[128] = "safe=0 serial=1 video=1024x768 input=firmware\n";
static int settings_load(void *c, char *s, size_t cap, size_t *n)
{ (void)c; const char text[] = "version=1\nwallpaper=none\n"; assert(cap >= sizeof(text)); memcpy(s, text, sizeof(text)); *n = sizeof(text) - 1; return 0; }
static int devices(void *ctx, struct ciuki_devices_info *out)
{ (void)ctx; queries++; assert(out->version == CIUKI_DEVICES_VERSION && out->size == sizeof(*out)); *out = sample; return fail_query; }
#include "pccard_fixture.h"   /* fx-cardbus: two sockets, a 3Com Megahertz 3CXEM556 and a CardBus RTL8139 */
static int firmware_error, firmware_queries;
static int firmware(void *ctx, struct ciuki_firmware_page *p)
{
    (void)ctx; firmware_queries++;
    assert(p->version == 2 && p->size == sizeof(*p) && !p->reserved && p->cursor <= 4);
    if (firmware_error) return -EAGAIN;
    uint32_t cursor = p->cursor;
    memset(p, 0, sizeof(*p)); p->version = 2; p->size = sizeof(*p); p->cursor = cursor;
    p->generation = 7; p->total = 5; p->count = cursor ? 1 : 4; p->next = cursor ? 0 : 4;
    for (unsigned i = 0; i < p->count; i++) {
        struct ciuki_firmware_record *r = &p->records[i];
        r->id = cursor + i + 1; r->parent = 1; r->origin = CIUKI_FIRMWARE_ACPI;
        r->state = CIUKI_FIRMWARE_DISCOVERED; r->capabilities = CIUKI_FW_CAP_BATTERY;
        snprintf(r->path, sizeof(r->path), "\\_SB_.BAT%u", cursor + i);
        strcpy(r->hid, "PNP0C0A"); strcpy(r->reason, "Firmware description only.");
    }
    return 0;
}
static int boot_load(void *ctx, char *out, size_t cap, size_t *n)
{ (void)ctx; loads++; *n = strlen(boot); if (*n >= cap) return -1; memcpy(out, boot, *n + 1); return 0; }
static int boot_save(void *ctx, const char *in, size_t n)
{ (void)ctx; saves++; if (fail_save) return -1; assert(n < sizeof(boot)); memcpy(boot, in, n); boot[n] = 0; return 0; }
static struct du_widget *find(enum du_kind kind, const char *label)
{
    for (unsigned i = 0; i < ui.count; i++) if (ui.widgets[i].kind == kind && !strcmp(ui.widgets[i].text, label)) return &ui.widgets[i];
    return NULL;
}
static struct du_widget *kind(enum du_kind k)
{ for (unsigned i = 0; i < ui.count; i++) if (ui.widgets[i].kind == k) return &ui.widgets[i]; return NULL; }
static void click(const char *label)
{ struct du_widget *w = find(DU_BUTTON, label); if (!w) fprintf(stderr, "click: no button %s (page %d)\n", label, (int)app.page); assert(w); at_click_widget(&ui, w->id); }
static void tab(unsigned index)
{ struct du_widget *w = kind(DU_TABS); assert(w); du_post(&ui, DU_EV_SELECT, w->id, (int)index); }
static void render(const char *folder, const char *name)
{ du_render(&ui); du_tick(&ui, ui.now + 1000000000ull); du_render(&ui); at_save(folder, name, &ui); }
static unsigned tree_row(unsigned device)
{
    for (unsigned i = 0; i < app.tree_count; i++) if (app.tree_device[i] == (int)device) return i;
    assert(!"missing tree row"); return 0;
}
/* fx-ndis round 33 (agent D, lead decision 5): the Network panel's choices are list boxes, as
 * Windows 98's network dialogs (Select Network Component Type, Select Network Protocol, the
 * components and bindings), replacing round 32's message-box pages with "More...". */
static int netc_configures, netc_exact_removes;
static char netc_last_package[64], netc_last_target[40];
static int netc_models_fake(void *ctx,const char *root,const char *inf,const char *cls,struct dp_model *out,unsigned cap,char reason[160])
{
    (void)ctx;(void)reason;assert(!strcmp(root,"/media") && !strcmp(cls,"NetTrans") && cap>=2);
    if(strcmp(inf,"synthetic.inf")) return 0;
    memset(out,0,2*sizeof(*out));strcpy(out[0].id,"ms_synthetic");strcpy(out[0].name,"Synthetic Protocol");
    strcpy(out[1].id,"ms_vxd");strcpy(out[1].name,"Synthetic Windows 98 Protocol");return 2;
}
static int netc_preview_fake(void *ctx,struct dp_plan *p,const char *root,const char *inf,const char *component,char reason[160])
{
    (void)ctx;(void)root;assert(!strcmp(inf,"synthetic.inf"));
    if(!strcmp(component,"ms_vxd")) { strcpy(reason,"Its driver synth.vxd is a virtual device driver (VxD), which CiukiOS does not load.");return -EINVAL; }
    memset(p,0,sizeof(*p));struct ndp_manifest *m=&p->manifest;m->tail.kind=NDP_KIND_PROTOCOL;
    strcpy(m->name,"Synthetic Protocol");strcpy(m->provider,"Synthetic Provider");strcpy(m->driver_version,"1.0");
    strcpy(m->hardware_id,"ms_synthetic");strcpy(m->service,"SynthProto");strcpy(m->class_name,NDP_NETTRANS_CLASS);strcpy(m->reason,NDP_DISABLED);
    m->file_count=2;strcpy(m->files[0].name,"synthetic.inf");strcpy(m->files[1].name,"synproto.sys");return 0;
}
static int netc_components_fake(void *ctx,struct cp_netc_component *out,unsigned cap)
{
    static const char *const names[]={"Intel(R) Advanced Network Services Protocol","Synthetic Protocol","Synthetic Client",
                                      "Synthetic Service","Synthetic Virtual Adapter"};
    (void)ctx;assert(cap>=5);memset(out,0,5*sizeof(*out));
    for(unsigned i=0;i<5;i++) {
        out[i].kind=i==4?NDP_KIND_VIRTUAL:NDP_KIND_PROTOCOL;strcpy(out[i].name,names[i]);
        snprintf(out[i].package,sizeof(out[i].package),"comp%u",i);out[i].notify=i<2;
    }
    return 5;
}
static int netc_adapters_fake(void *ctx,struct cp_netc_adapter *out,unsigned cap)
{
    (void)ctx;if(!out) return 7;
    for(unsigned i=0;i<7 && i<cap;i++) {
        snprintf(out[i].name,sizeof(out[i].name),"Synthetic Adapter %u",i+1);
        snprintf(out[i].guid,sizeof(out[i].guid),"{0000000%u-0000-0000-0000-000000000000}",i);
    }
    return 7;
}
static int netc_configure_fake(void *ctx,const char *package,unsigned verb,const char *target,char reason[160])
{
    (void)ctx;assert(verb==DP_CONFIGURE_PROPERTIES);netc_configures++;
    snprintf(netc_last_package,sizeof(netc_last_package),"%s",package);snprintf(netc_last_target,sizeof(netc_last_target),"%s",target?target:"");
    strcpy(reason,"The component's new settings are saved.");return 0;
}
static int netc_remove_fake(void *ctx,const struct ndp_device *d,int child,const char *package,const struct ciuki_bus_child *row,char reason[160])
{
    (void)ctx;(void)d;assert(child==NDP_KIND_PROTOCOL && !row && package);netc_exact_removes++;
    snprintf(netc_last_package,sizeof(netc_last_package),"%s",package);strcpy(reason,"Network component removed.");return 0;
}
static void netc_press(unsigned button)
{ struct du_rect b=du_dialog_button(&ui,button);assert(b.w);at_click(&ui,b.x+b.w/2,b.y+b.h/2); }
static void netc_row(unsigned row)
{
    struct du_widget *w=NULL;
    for(unsigned i=0;i<ui.dialog.count;i++) if(ui.dialog.items[i].id==CP_NETC_LIST) w=&ui.dialog.items[i];
    assert(w && row<w->count);struct du_rect r=du_list_row(w,row);assert(r.w);at_click(&ui,r.x+r.w/2,r.y+r.h/2);
    assert(app.netc_list_choice==(int)row);
}
static void netc_lists(const char *renders)
{
    struct cp_host saved=app.host;
    app.host.pack_component_models=netc_models_fake;app.host.pack_preview_component=netc_preview_fake;
    app.host.pack_components=netc_components_fake;app.host.pack_adapters=netc_adapters_fake;
    app.host.pack_configure=netc_configure_fake;app.host.pack_remove_exact=netc_remove_fake;
    /* Add: the component type list with its description, then the folder's models. */
    cp_netc_add(&app);
    assert(du_dialog_id(&ui)==CP_NETC_TYPE && app.netc_list_count==4 && app.netc_list_choice==0 && strstr(ui.dialog.items[5].text,"client"));
    netc_row(2);assert(strstr(ui.dialog.items[5].text,"protocol"));
    render(renders,"network-component-type");
    netc_press(0);assert(du_dialog_id(&ui)==CP_NETC_DISK && !strcmp(app.netc_class,"NetTrans"));
    at_tap(&ui,DU_KEY_ENTER);
    assert(du_dialog_id(&ui)==CP_NETC_MODELS && app.netc_list_count==2 && !strcmp(ui.dialog.title,"Select Network Protocol"));
    netc_row(1);render(renders,"network-component-models");
    netc_press(0);assert(du_dialog_id(&ui)==CP_NETC_PREVIEW && strstr(ui.dialog.text,"VxD"));
    netc_press(0);assert(du_dialog_id(&ui)==CP_NETC_MODELS && app.netc_list_choice==0);   /* Back: the list again */
    netc_press(0);assert(du_dialog_id(&ui)==CP_NETC_PREVIEW && strstr(ui.dialog.text,"synproto.sys"));
    int before=pack_installs;netc_press(0);assert(pack_installs==before+1);at_tap(&ui,DU_KEY_ESC);
    /* Remove: every installed component in one list (five: no paging). */
    cp_netc_remove(&app);assert(du_dialog_id(&ui)==CP_NETC_REMOVE && app.netc_list_count==5);
    netc_row(3);render(renders,"network-component-remove");
    netc_press(0);assert(du_dialog_id(&ui)==CP_NETC_CONFIRM);
    netc_press(0);assert(netc_exact_removes==1 && !strcmp(netc_last_package,"comp3"));at_tap(&ui,DU_KEY_ESC);
    cp_netc_remove(&app);netc_press(1);assert(!du_dialog_id(&ui) && netc_exact_removes==1);   /* Cancel */
    /* Properties: the components with a notify object, then every binding and "All adapters". */
    cp_netc_properties(&app);assert(du_dialog_id(&ui)==CP_NETC_PROPERTIES && app.netc_list_count==2);
    netc_row(1);netc_press(0);
    assert(du_dialog_id(&ui)==CP_NETC_BINDING && app.netc_list_count==8 && !strcmp(app.netc_list_text[7],"All adapters"));
    assert(strstr(app.netc_list_text[6],"Synthetic Protocol -> Synthetic Adapter 7"));
    netc_row(6);render(renders,"network-component-binding");
    netc_press(0);assert(netc_configures==1 && !strcmp(netc_last_package,"comp1") && !strcmp(netc_last_target,"{00000006-0000-0000-0000-000000000000}"));
    at_tap(&ui,DU_KEY_ESC);
    cp_netc_properties(&app);netc_press(0);netc_row(7);netc_press(0);
    assert(netc_configures==2 && !strcmp(netc_last_package,"comp0") && !netc_last_target[0]);at_tap(&ui,DU_KEY_ESC);
    app.host=saved;
    printf("PASS fx-ndis round 33 network component list boxes: type with description, folder models, Back, remove, properties and every binding\n");
}
static unsigned isa_saved;static int isa_save_error,isa_restart=1,isa_pending;
static int isa_resource_fake(void *ctx,struct ciuki_isa_resources *r)
{
    (void)ctx;assert(r->version==1 && r->size==sizeof(*r) && !r->index && r->key[0]==0x100 && r->key[1]==4);
    if(r->action==CIUKI_ISA_RES_SAVE || r->action==CIUKI_ISA_RES_AUTOMATIC) {
        if(isa_save_error) return isa_save_error;
        isa_saved++;if(isa_restart) r->flags|=CIUKI_ISA_RES_RESTART;else r->flags&=~CIUKI_ISA_RES_RESTART;return 0;
    }
    if(r->action==CIUKI_ISA_RES_VALUE) {
        assert(!r->entry);r->item[0]=(struct ciuki_isa_resource_item){CIUKI_ISA_RES_IO,r->cursor==2?1u:0u,r->cursor==1?0x340:0x320,32};
        r->start=r->item[0].start;r->length=32;r->next=r->cursor<3?r->cursor+1:0;r->conflict=!!r->cursor;return 0;
    }
    if(isa_pending && r->action==CIUKI_ISA_RES_STATE) r->flags|=CIUKI_ISA_RES_RESTART;
    r->config=0;r->configs=1;r->count=r->entries=2;
    r->item[0]=(struct ciuki_isa_resource_item){CIUKI_ISA_RES_IO,0,0x300,32};
    if(r->action==CIUKI_ISA_RES_CURRENT) r->item[0].start=0x320;
    r->item[1]=(struct ciuki_isa_resource_item){CIUKI_ISA_RES_IRQ,0,5,1};return 0;
}
static void isa_press(int id)
{
    for(unsigned i=0;i<ui.dialog.count;i++) if(ui.dialog.items[i].id==id) {
        struct du_rect b=ui.dialog.items[i].box;at_click(&ui,b.x+b.w/2,b.y+b.h/2);return;
    }
    assert(!"missing ISA dialog control");
}
static void isa_resource_page(void)
{
    device_fixture(&sample);sample.devices[7].id=CIUKI_ISA_DEVICE_BASE;
    sample.devices[7].bus_type=CIUKI_BUS_LEGACY;sample.devices[7].bus=0x100;sample.devices[7].slot=4;
    app.host.isa_resources=isa_resource_fake;cp_open(&app,CP_DEVICES);
    struct du_widget *tree=kind(DU_TREE);unsigned row=tree_row(7);tree->active=row;du_post(&ui,DU_EV_SELECT,tree->id,(int)row);
    click("Properties...");netc_press(1);assert(du_dialog_id(&ui)==9850 && app.isa_automatic);
    isa_press(9851);assert(!app.isa_automatic); /* Use automatic settings */
    isa_press(9854);assert(du_dialog_id(&ui)==9855); /* Change Setting */
    struct du_widget *values=&ui.dialog.items[5];assert(values->id==9857 && values->count==3);
    assert(!strncmp(values->items[0].text[0],"# ",2)); /* exact live hardware tuple */
    assert(!strncmp(values->items[1].text[0],"* ",2) && !strncmp(values->items[2].text[0],"* ",2));
    assert(strstr(values->items[2].text[0],"10-bit decode") && strncmp(values->items[2].text[0],"# ",2)); /* same address, different decode */
    struct du_rect rowbox=du_list_row(values,1);at_click(&ui,rowbox.x+8,rowbox.y+8);
    assert(app.isa_choice_selected==1 && strstr(ui.dialog.items[6].text,"Conflicts"));
    netc_press(1);assert(app.isa_resources.item[0].start==0x300); /* Cancel discards candidates */
    isa_press(9854);netc_press(0);assert(app.isa_resources.item[0].start==0x320);
    isa_save_error=-EPERM;netc_press(0);assert(!isa_saved && strstr(ui.dialog.text,"Administrator rights"));
    netc_press(0);assert(du_dialog_id(&ui)==9850);
    isa_save_error=0;netc_press(2);assert(isa_saved==1 && du_dialog_id(&ui)==9850 && strstr(ui.dialog.items[9].text,"Restart")); /* Apply retains sheet */
    isa_restart=0;netc_press(2);assert(isa_saved==2 && strstr(ui.dialog.items[9].text,"applied") && !strstr(ui.dialog.items[9].text,"Restart"));
    netc_press(1);assert(!du_dialog_id(&ui) && isa_saved==2); /* Cancel */
    puts("PASS round 34 ISA Resources page: automatic/manual, candidate conflicts, cancel, admin refusal and Apply");
}
static int root_models_fake(void *ctx,const char *root,const char *inf,struct dp_root_model **out,char reason[160])
{
    (void)ctx;(void)reason;assert(!strcmp(root,"/media"));*out=NULL;
    if(strcmp(inf,"synthetic.inf")) return 0;
    *out=calloc(12,sizeof(**out));assert(*out);
    for(unsigned i=0;i<12;i++) {
        snprintf((*out)[i].id,sizeof((*out)[i].id),"*PNP80%02u",i);
        snprintf((*out)[i].name,sizeof((*out)[i].name),"Legacy Adapter %u",i);
        snprintf((*out)[i].manufacturer,sizeof((*out)[i].manufacturer),"Vendor%u",i);
        snprintf((*out)[i].manufacturer_name,sizeof((*out)[i].manufacturer_name),"Legacy Vendor %u",i);
    }
    return 12;
}
static int root_preview_fake(void *ctx,struct dp_plan *plan,const char *root,const char *inf,const struct dp_root_model *model,
                             const char *disk,unsigned flags,char reason[160])
{
    (void)ctx;(void)disk;(void)flags;assert(!strcmp(root,"/media") && !strcmp(inf,"synthetic.inf") && !strcmp(model->manufacturer,"Vendor11"));
    memset(plan,0,sizeof(*plan));strcpy(plan->manifest.name,model->name);strcpy(plan->manifest.service,"legacy");
    strcpy(plan->manifest.hardware_id,model->id);plan->manifest.device=(struct ndp_device){.bus=NDP_DEVICE_NONPCI,.slot=CIUKI_ISA_ORIGIN_ROOT,.function=3};
    strcpy(reason,"Legacy adapter installed.");return 0;
}
static void legacy_wizard(void)
{
    app.host.pack_root_models=root_models_fake;app.host.pack_preview_root=root_preview_fake;
    app.host.pack_cancel=NULL;app.aw_active=0;cp_open(&app,CP_ADDHW);
    click("Next >");struct du_widget *manual=find(DU_RADIO,"&No, I want to select the hardware from a list");assert(manual);at_click_widget(&ui,manual->id);click("Next >");
    assert(app.aw.page==AW_CLASS);struct du_widget *list=kind(DU_LISTVIEW);
    du_post(&ui,DU_EV_SELECT,list->id,CIUKI_DEVICE_NETWORK);click("Next >");assert(app.aw.page==AW_MODEL);
    click("Have Disk...");assert(du_dialog_id(&ui)==CP_PACK_LOCATION);at_tap(&ui,DU_KEY_ENTER);
    assert(du_dialog_id(&ui)==CP_PACK_ROOT_MODELS && app.pack_root_count==12 && app.netc_list_count==12);
    /* Scroll to the last row: no cycling message, every model stays selectable. */
    list=&ui.dialog.items[4];du_list_ensure(list,11);netc_row(11);netc_press(0);
    assert(du_dialog_id(&ui)==CP_PACK_PREVIEW && strstr(ui.dialog.text,"Legacy Adapter 11"));
    unsigned before=(unsigned)pack_installs;netc_press(0);assert((unsigned)pack_installs==before+1 && app.aw.page==AW_DONE);
    at_tap(&ui,DU_KEY_ESC);
    puts("PASS round 34 Add New Hardware: manual network class, Have Disk, all manufacturer/model rows and real package install");
}
static unsigned isa_live[2],isa_restart_calls;
static int isa_control_fake(void *ctx,const struct ciuki_device_record *d,int enabled)
{ (void)ctx;assert(d->bus==NDP_DEVICE_NONPCI && d->id==CIUKI_ISA_DEVICE_BASE);isa_live[!!enabled]++;return -EINPROGRESS; }
static int isa_profile_save(void *ctx,const char *text,size_t bytes)
{ (void)ctx;assert(bytes && strstr(text,"version="));return 0; }
static int isa_restart_fake(void *ctx) { (void)ctx;isa_restart_calls++;return 0; }
static void isa_lifecycle(void)
{
    app.host.hw_save=isa_profile_save;app.host.pack_control=isa_control_fake;app.host.restart=isa_restart_fake;
    cp_open(&app,CP_DEVICES);struct du_widget *tree=kind(DU_TREE);unsigned row=tree_row(7);
    tree->active=row;du_post(&ui,DU_EV_SELECT,tree->id,(int)row);
    click("Disable");netc_press(0);assert(isa_live[0]==1 && strstr(ui.dialog.text,"Driver change requested"));at_tap(&ui,DU_KEY_ESC);
    click("Enable");assert(isa_live[1]==1 && strstr(ui.dialog.text,"Driver change requested"));at_tap(&ui,DU_KEY_ESC);
    click("Update Driver...");assert(du_dialog_id(&ui)==CP_PACK_LOCATION);at_tap(&ui,DU_KEY_ESC);
    int removed=pack_removes;click("Remove");assert(du_dialog_id(&ui)==CP_PACK_CONFIRM_REMOVE && strstr(ui.dialog.text,"device is stopped"));
    netc_press(1);assert(pack_removes==removed);click("Remove");netc_press(0);assert(pack_removes==removed+1);at_tap(&ui,DU_KEY_ESC);
    isa_pending=1;click("Properties...");assert(app.properties_restart && strstr(ui.dialog.text,"Code 14") && ui.dialog.buttons==4);
    netc_press(2);assert(isa_restart_calls==1);isa_pending=0;
    puts("PASS round 34 non-PCI Device Manager: live Disable/Enable, Update Driver, transactional Remove/Cancel, Code 14 Restart Computer");
}
int main(int argc, char **argv)
{
    assert(argc == 4); FILE *f = fopen(argv[1], "rb"); assert(f && fread(portrait, 4, 256 * 256, f) == 256 * 256); fclose(f);
    const char *renders = argv[2];
    device_fixture(&sample);
    assert(cp_snapshot_valid(&sample));
    sample.count = 65; assert(!cp_snapshot_valid(&sample)); sample.count = 9;
    sample.devices[0].resource_count = 9; assert(!cp_snapshot_valid(&sample)); sample.devices[0].resource_count = 1;
    sample.driver_count = 17; assert(!cp_snapshot_valid(&sample)); sample.driver_count = 4;
    memset(sample.cpu_brand, 'X', sizeof(sample.cpu_brand)); assert(!cp_snapshot_valid(&sample)); device_fixture(&sample);
    sample.devices[0].class_id = CIUKI_DEVICE_CLASSES; assert(!cp_snapshot_valid(&sample)); device_fixture(&sample);   /* fx-cardbus: 9 is PCMCIA socket */
    char out[128];
    const char duplicate[] = "safe=1\tserial=0 serial=1\r\nprobe=f2:app video=1024x768 extra=yes";
    assert(!cp_boot_serial(duplicate, sizeof(duplicate) - 1, 0, out, sizeof(out)));
    assert(!strcmp(out, "safe=1\tserial=0 serial=0\r\nprobe=f2:app video=1024x768 extra=yes"));
    assert(!cp_boot_serial("serial=", 7, 1, out, sizeof(out)) && !strcmp(out, "serial=1"));
    assert(!cp_boot_serial("safe=0", 6, 1, out, sizeof(out)) && !strcmp(out, "safe=0 serial=1"));
    assert(!cp_boot_serial("", 0, 0, out, sizeof(out)) && !strcmp(out, "serial=0"));
    assert(cp_boot_serial("a\0b", 3, 0, out, sizeof(out)) && cp_boot_serial("\xff", 1, 0, out, sizeof(out)));
    memset(out, 'x', 127); char tiny[8]; assert(cp_boot_serial(out, 127, 1, tiny, sizeof(tiny)));
    char max[128]; memset(max, 'x', 127); assert(cp_boot_serial(max, 127, 1, out, sizeof(out)));
    assert(cp_page_index(NULL) == CP_HOME && cp_page_index("devices") == CP_DEVICES && cp_page_index("drivers") == CP_DRIVERS);
    char hwid[65];
    assert(!cp_hwid_lookup_json("{\"8086:2485\": \"INF Audio Name\"}", 0x8086, 0x2485, hwid, sizeof(hwid)) && !strcmp(hwid, "INF Audio Name"));
    assert(cp_hwid_lookup_json("{}", 0x8086, 0x2485, hwid, sizeof(hwid)));
    /* fx-areafix2: the subsystem entry only on an exact match of both subsystem ids; the device key never
     * matches inside a subsystem key, and a subsystem key never answers the device lookup. */
    {
        static const char db[] = "{\"8086:1031:1014:022d\": \"iSeries 2892 10/100 Ethernet Port\", "
                                 "\"8086:1031\": \"Intel(R) PRO/100 VE Network Connection\"}";
        static const char only_subsys[] = "{\"8086:1031:1014:022d\": \"iSeries 2892 10/100 Ethernet Port\"}";
        assert(!cp_hwid_lookup_json_subsys(db, 0x8086, 0x1031, 0x1014, 0x022d, hwid, sizeof(hwid)) && !strcmp(hwid, "iSeries 2892 10/100 Ethernet Port"));
        assert(cp_hwid_lookup_json_subsys(db, 0x8086, 0x1031, 0x1014, 0x0209, hwid, sizeof(hwid)));
        assert(cp_hwid_lookup_json_subsys(db, 0x8086, 0x1031, 0x1014, 0, hwid, sizeof(hwid)));
        assert(cp_hwid_lookup_json_subsys(db, 0x8086, 0x1031, 0, 0, hwid, sizeof(hwid)));
        assert(!cp_hwid_lookup_json(db, 0x8086, 0x1031, hwid, sizeof(hwid)) && !strcmp(hwid, "Intel(R) PRO/100 VE Network Connection"));
        assert(cp_hwid_lookup_json(only_subsys, 0x8086, 0x1031, hwid, sizeof(hwid)));
        assert(cp_hwid_lookup_json(only_subsys, 0x1014, 0x022d, hwid, sizeof(hwid)));
    }
    app.host = (struct cp_host){.pccard=pccard_fixture, .pack_scan=pack_scan, .pack_preview=pack_preview, .pack_install=pack_install, .pack_remove=pack_remove, .load = settings_load, .devices = devices, .firmware = firmware, .display=display, .engine=engine, .network=network, .mixer=mixer, .power=action, .log_read=log_read, .autoplay_list=autoplay, .hwid_name = hwid_lookup, .usb_hwid_name = usb_hwid_lookup, .boot_load = boot_load, .boot_save = boot_save,
        .portrait = portrait, .screen_w = 1024, .screen_h = 768, .mem_total_k = 512 * 1024, .mem_free_k = 480 * 1024,
        .version = "0.9.0 pre-alpha", .build = "host-preview", .machine = "i686", .processes = 6, .fonts_path = argv[3]};
    du_init(&ui, pixels, CP_WIDTH, CP_HEIGHT); ui.focused_window = 1;
    assert(!cp_attach(&app, &ui, CP_HOME));
    assert(app.page==CP_HOME && kind(DU_TREE)->count==CP_CATEGORIES);
    render(renders,"control-folder");
    unsigned seen[CP_PAGES]={0}, count=0;
    static const char *const page_files[]={"display","mouse","keyboard","sounds","datetime","system","devices","drivers","network","power","adapter","fonts","autoplay","programs","joystick","multimedia","users","passwords","regional","internet","addhw","access","taskbar","modems","telephony","notifications","themes","effects","desktop-web","printers","performance","default-programs","accwiz","pccard","update"};
    _Static_assert(sizeof(page_files)/sizeof(*page_files)==CP_PAGES,"every applet has a render filename");
    for (int cat=0;cat<CP_CATEGORIES;cat++) {
        du_focus(&ui,CP_CATEGORY); at_tap(&ui,DU_KEY_HOME);
        for (int k=0;k<cat;k++) at_tap(&ui,DU_KEY_DOWN);
        assert(app.category==cat);
        char category_name[64]; snprintf(category_name,sizeof(category_name),"control-category-%d",cat); render(renders,category_name);
        unsigned n=kind(DU_LISTVIEW)->count;
        for (unsigned row=0;row<n;row++) {
            int page=app.applet_pages[row]; assert(!seen[page]++); count++;
            if (!app.applet_items[row].icon16) fprintf(stderr,"missing applet icon: page=%d label=%s\n",page,app.applet_items[row].text[0]);
            assert(app.applet_items[row].icon16);
            du_focus(&ui,kind(DU_LISTVIEW)->id); at_tap(&ui,DU_KEY_HOME);
            for (unsigned k=0;k<row;k++) at_tap(&ui,DU_KEY_DOWN);   /* Tiles form one vertical column. */
            at_tap(&ui,DU_KEY_ENTER);
            /* settings_catalog.h: Performance and Accessibility Wizard are appended navigation routes; cp_open lands
             * on the page that hosts them (System's Performance tab, Accessibility's wizard view). */
            assert(app.page==(page==CP_PERFORMANCE?CP_SYSTEM:page==CP_ACCESS_WIZARD?CP_ACCESS:page));
            char name[64]; snprintf(name,sizeof(name),"control-%s",page_files[page]); render(renders,name);
            assert(ui.count<DU_WIDGETS);
            if(page==CP_DESKTOP_WEB)click("Internet Options");
            /* upd13c: both wizards use Back/Next/Cancel in the command row;
             * Add New Hardware's Cancel returns directly to the folder. */
            if(page==CP_ACCESS_WIZARD || page==CP_ADDHW)click("Cancel");
            if(app.page!=CP_HOME)click("Control Panel");
            assert(app.page==CP_HOME);
        }
    }
    assert(count==CP_APPLETS && !seen[CP_ADAPTER] && seen[CP_FONTS]==1 && seen[CP_DEVICES]==1 && seen[CP_DRIVERS]==1);   /* fx-cpia3: Device Manager and Drivers are Control Panel rows */
    const int inspectors[]={CP_DEVICES,CP_DRIVERS,CP_ADAPTER,CP_FONTS};
    for (unsigned k=0;k<4;k++) {
        cp_open(&app,inspectors[k]); char name[64]; snprintf(name,sizeof(name),"control-%s",page_files[inspectors[k]]); render(renders,name);
        click("Control Panel");
    }
    cp_open(&app, CP_DEVICES);
    assert(app.tree_count == 20 && !strcmp(app.tree_items[0].text[0], "Computer"));   /* fx-cardbus: + PCMCIA socket */
    click("Firmware..."); assert(strstr(ui.dialog.text, "PNP0C0A") && strstr(ui.dialog.text, "battery") && strstr(ui.dialog.text, "unknown"));
    render(renders, "firmware-devices");
    for (unsigned i = 0; i < 4; i++) {
        struct du_rect next = du_dialog_button(&ui, 1); at_click(&ui, next.x + next.w / 2, next.y + next.h / 2);
    }
    assert(app.firmware_index == 4 && strstr(ui.dialog.text, "5 of 5") && strstr(ui.dialog.text, "Parent 1"));
    struct du_rect previous = du_dialog_button(&ui, 0); at_click(&ui, previous.x + previous.w / 2, previous.y + previous.h / 2);
    assert(app.firmware_index == 3 && firmware_queries == 6); at_tap(&ui, DU_KEY_ESC);
    firmware_error = 1; click("Firmware..."); assert(strstr(ui.dialog.text, "invalid") || strstr(ui.dialog.text, "No firmware"));
    at_tap(&ui, DU_KEY_ESC); firmware_error = 0;
    for (unsigned k = 0; k < sample.count; k++) assert(app.tree_items[tree_row(k)].depth == 2 && app.tree_items[tree_row(k)].icon16);
    struct ciuki_device_record usb_sample = sample.devices[0];
    usb_sample.bus_type = CIUKI_BUS_USB; usb_sample.vendor = 0x1234; usb_sample.device = 1;
    struct ciuki_device_record original_usb_sample = sample.devices[0];
    sample.devices[0] = usb_sample; click("Refresh");
    assert(strstr(app.tree_items[tree_row(0)].text[0], "USB Pack Keyboard"));
    sample.devices[0] = original_usb_sample; click("Refresh");
    /* Driver-pack dialogs use the production controls and keyboard path. */
    assert(du_get(&ui,CP_PACK_INSTALL)->disabled);
    du_post(&ui,DU_EV_SELECT,kind(DU_TREE)->id,(int)tree_row(7));
    assert(!du_get(&ui,CP_PACK_INSTALL)->disabled);
    click("Install driver from pack..."); assert(du_dialog_id(&ui)==CP_PACK_LOCATION);
    render(renders,"driver-pack-location");
    at_tap(&ui,DU_KEY_ENTER); assert(du_dialog_id(&ui)==CP_PACK_PREVIEW && strstr(ui.dialog.text,"Cannot install"));
    render(renders,"driver-pack-rejected");
    at_tap(&ui,DU_KEY_ENTER); assert(strstr(ui.dialog.text,"Synthetic Adapter") && strstr(ui.dialog.text,"support.dat"));
    assert(strstr(ui.dialog.text,NDP_DISABLED)); render(renders,"driver-pack-preview");
    struct du_rect files_button=du_dialog_button(&ui,1); at_click(&ui,files_button.x+files_button.w/2,files_button.y+files_button.h/2);
    assert(du_dialog_id(&ui)==CP_PACK_FILES && strstr(ui.dialog.text,"mini.sys")); render(renders,"driver-pack-files"); at_tap(&ui,DU_KEY_ESC);
    struct du_rect install_button=du_dialog_button(&ui,0); at_click(&ui,install_button.x+install_button.w/2,install_button.y+install_button.h/2);
    assert(pack_installs==1 && strstr(ui.dialog.text,NDP_DISABLED)); render(renders,"driver-pack-installed"); at_tap(&ui,DU_KEY_ESC);
    /* fx-ndis round 14 (lead decision 2): no deadline; the progress dialog's
     * Cancel ends the installation, which reports that nothing changed. */
    app.host.pack_cancel=pack_cancel; pack_async=1;
    click("Install driver from pack..."); at_tap(&ui,DU_KEY_ENTER); at_tap(&ui,DU_KEY_ENTER);
    assert(strstr(ui.dialog.text,"Synthetic Adapter"));
    install_button=du_dialog_button(&ui,0); at_click(&ui,install_button.x+install_button.w/2,install_button.y+install_button.h/2);
    assert(app.pack_busy && du_dialog_id(&ui)==CP_PACK_PROGRESS && strstr(ui.dialog.text,"Choose Cancel") && pack_cancel_calls==1 && !pack_cancel_flag);
    assert(du_get(&ui,CP_PACK_INSTALL)->disabled && du_get(&ui,CP_PACK_REMOVE)->disabled);
    cp_jobs_poll(&app); assert(app.pack_busy && du_dialog_id(&ui)==CP_PACK_PROGRESS);   /* still waiting: no deadline */
    struct du_rect cancel_button=du_dialog_button(&ui,0); at_click(&ui,cancel_button.x+cancel_button.w/2,cancel_button.y+cancel_button.h/2);
    assert(pack_cancel_calls==2 && app.pack_cancelled);
    for(unsigned i=0;i<1000 && app.pack_busy;i++) { cp_jobs_poll(&app); if(app.pack_busy) nanosleep(&(struct timespec){0,10000000L},NULL); }
    assert(!app.pack_busy && pack_installs==2 && strstr(ui.dialog.text,"was cancelled") && du_dialog_id(&ui)==CP_PACK_PREVIEW);
    assert(!du_get(&ui,CP_PACK_INSTALL)->disabled);
    at_tap(&ui,DU_KEY_ESC); app.host.pack_cancel=NULL; pack_async=0;
    click("Remove package..."); render(renders,"driver-pack-remove");
    struct du_rect remove_button=du_dialog_button(&ui,0); at_click(&ui,remove_button.x+remove_button.w/2,remove_button.y+remove_button.h/2);
    assert(pack_removes==1 && strstr(ui.dialog.text,"removed")); render(renders,"driver-pack-removed"); at_tap(&ui,DU_KEY_ESC);
    /* fx-ndis round 14 (lead decision 5): the removal runs on the worker
     * too (DIF_REMOVE co-installers may wait for the user). */
    app.host.pack_cancel=pack_cancel;
    click("Remove package...");remove_button=du_dialog_button(&ui,0);at_click(&ui,remove_button.x+remove_button.w/2,remove_button.y+remove_button.h/2);
    assert(app.pack_busy && app.pack_removing && du_dialog_id(&ui)==CP_PACK_PROGRESS && strstr(ui.dialog.text,"stop the removal"));
    for(unsigned i=0;i<1000 && app.pack_busy;i++) { cp_jobs_poll(&app); if(app.pack_busy) nanosleep(&(struct timespec){0,10000000L},NULL); }
    assert(!app.pack_busy && !app.pack_removing && pack_removes==2 && strstr(ui.dialog.text,"removed"));
    at_tap(&ui,DU_KEY_ESC);app.host.pack_cancel=NULL;
    /* fx-ndis round 18 (lead decision 1): a missing Windows 98 file asks
     * for its disk first; a location that lacks it asks again ("cannot be
     * found"); the right one installs the Windows 98 driver from the
     * preview's root. Cancel installs the NT driver instead. */
    pack_need_media=1;
    click("Install driver from pack..."); at_tap(&ui,DU_KEY_ENTER); at_tap(&ui,DU_KEY_ENTER);
    assert(du_dialog_id(&ui)==CP_PACK_DISK && strstr(ui.dialog.title,"Insert Disk"));
    assert(strstr(ui.dialog.text,"Synthetic Driver Disk") && strstr(ui.dialog.text,"RTNIC.SYS") && strstr(ui.dialog.text,"Copy files from"));
    at_tap(&ui,DU_KEY_ENTER);     /* OK with the offered location: still not there */
    assert(du_dialog_id(&ui)==CP_PACK_DISK && strstr(ui.dialog.text,"cannot be found") && pack_previews_with_disk==1);
    { int set=0; for(unsigned i=0;i<ui.dialog.count;i++) if(!strcmp(ui.dialog.items[i].text,"/media")) { du_set_text(&ui.dialog.items[i],"/media/WIN98");set=1; }
      assert(set); }
    at_tap(&ui,DU_KEY_ENTER);
    assert(du_dialog_id(&ui)==CP_PACK_PREVIEW && strstr(ui.dialog.text,"Synthetic Adapter (Windows 98)"));
    pack_expected_root="/";
    install_button=du_dialog_button(&ui,0); at_click(&ui,install_button.x+install_button.w/2,install_button.y+install_button.h/2);
    assert(pack_installs==3); at_tap(&ui,DU_KEY_ESC); pack_expected_root="/media";
    click("Install driver from pack..."); at_tap(&ui,DU_KEY_ENTER); at_tap(&ui,DU_KEY_ENTER);
    assert(du_dialog_id(&ui)==CP_PACK_DISK && !strstr(ui.dialog.text,"cannot be found"));   /* a new selection asks afresh */
    at_tap(&ui,DU_KEY_ESC);
    assert(du_dialog_id(&ui)==CP_PACK_PREVIEW && strstr(ui.dialog.text,"Synthetic Adapter (NT)"));
    install_button=du_dialog_button(&ui,0); at_click(&ui,install_button.x+install_button.w/2,install_button.y+install_button.h/2);
    assert(pack_installs==4); at_tap(&ui,DU_KEY_ESC);
    pack_need_media=0;
    netc_lists(renders);
    sample.devices[7].state=CIUKI_DEVICE_QUARANTINED; click("Refresh"); assert(du_get(&ui,CP_PACK_INSTALL)->disabled); sample.devices[7].state=CIUKI_DEVICE_FIRMWARE_FIRST; click("Refresh");
    unsigned audio_row = tree_row(6); assert(strstr(app.tree_items[audio_row].text[0], "Pack AC97 device") && hwid_queries > 0);
    assert(strstr(app.tree_items[audio_row].text[0], "quarantined"));
    sample.devices[6].device = 0x2485; click("Refresh");
    audio_row = tree_row(6); assert(strstr(app.tree_items[audio_row].text[0], "Intel ICH3 AC97 audio"));
    sample.devices[6].device = 0x2415; click("Refresh");
    audio_row = tree_row(6);
    struct du_widget *tree = kind(DU_TREE); tree->active = audio_row; du_post(&ui, DU_EV_SELECT, tree->id, (int)audio_row);
    click("Properties..."); assert(du_dialog_id(&ui) && strstr(ui.dialog.text, "Quarantined") && strstr(ui.dialog.text, "8086:2415"));
    assert(strstr(ui.dialog.text, "ac97") && strstr(ui.dialog.text, "Generation: 16")); render(renders, "device-properties-general");
    at_tap(&ui, DU_KEY_ESC);
    strcpy(sample.devices[6].driver_display_name,"Recording adapter driver"); click("Refresh");
    click("Properties..."); assert(strstr(ui.dialog.text,"Driver: Recording adapter driver"));
    sample.devices[6].driver_display_name[0]=0; /* keep the existing render fixtures */
    struct du_rect b = du_dialog_button(&ui, 1); at_click(&ui, b.x + b.w / 2, b.y + b.h / 2);
    assert(strstr(ui.dialog.text, "I/O: 0xC000 - 0xC0FF") && strstr(ui.dialog.text, "IRQ: 11") && strstr(ui.dialog.text, "size unknown"));
    render(renders, "device-properties-resources"); at_tap(&ui, DU_KEY_ESC); assert(!du_dialog_id(&ui));
    int q0 = queries; click("Refresh"); assert(queries == q0 + 1 && kind(DU_TREE)->active == tree_row(6));
    tree = kind(DU_TREE); du_post(&ui, DU_EV_OPEN, tree->id, 1); assert(app.tree_count == 19); /* collapse System */
    du_post(&ui, DU_EV_OPEN, tree->id, 0); assert(app.tree_count == 1);
    du_post(&ui, DU_EV_OPEN, tree->id, 0); assert(app.tree_count == 19);
    app.collapsed = 0;
    for (unsigned k = 0; k < 64; k++) {
        sample.devices[k] = sample.devices[k % 9]; sample.devices[k].id = k + 1;
    }
    /* fx-ndis round 33 (agent D): the device part of the tree is full
     * (Computer, every class, 64 devices); the "Other devices" row and the
     * bus-child and virtual-adapter rows CP_TREE_MAX also reserves (rounds 27
     * and 31) stay unused when no bus or intermediate driver runs. */
    sample.count = 64; click("Refresh"); assert(app.tree_count == 1 + CIUKI_DEVICE_CLASSES + CIUKI_DEVICES_MAX);
    fail_query = 1; click("Refresh"); assert(!app.devices_ok && app.tree_count == 11);
    assert(find(DU_LABEL, "Device information is unavailable.")); render(renders, "devices-unavailable");
    fail_query = 0; device_fixture(&sample);
    cp_open(&app, CP_DRIVERS); assert(du_get(&ui, 105)->count == 4 && du_get(&ui, 106)->count == 4);
    assert(!strcmp(app.driver_items[1].text[4], "Sole firmware-first PS/2 lease"));
    du_post(&ui, DU_EV_SELECT, 105, 1); click("Details...");
    assert(strstr(ui.dialog.text, "Sole firmware-first PS/2 lease") && strstr(ui.dialog.text, "Kernel build: host-preview"));
    render(renders, "driver-details"); at_tap(&ui, DU_KEY_ESC);
    du_post(&ui, DU_EV_SELECT, 106, 3); click("Details...");
    assert(strstr(ui.dialog.text, "Generation: 13") && strstr(ui.dialog.text, "Quarantined"));
    render(renders, "lease-details"); at_tap(&ui, DU_KEY_ESC);
    app.host.monotonic = monotonic;
    cp_open(&app, CP_SYSTEM); assert(find(DU_LABEL, "CPU: Intel Pentium III"));
    assert(find(DU_LABEL, "Uptime: 0 days, 02:02:03"));
    monotonic_ns += 5000000000ull; cp_tick(&app);
    assert(find(DU_LABEL, "Uptime: 0 days, 02:02:08"));
    tab(1); render(renders, "system-hardware"); assert(app.page==CP_DEVICES && kind(DU_TREE) && app.tree_count==20);
    tab(2); render(renders, "system-advanced"); assert(kind(DU_CHECKBOX)->value == 1);
    at_click_widget(&ui, kind(DU_CHECKBOX)->id); assert(app.serial_next == 0);
    /* A different writer updated the boot file while the page was open. */
    strcpy(boot, "safe=1 serial=1 video=800x600 extra=keep\n");
    click("Apply to BOOT.CFG"); assert(saves == 1 && strstr(boot, "serial=0") && strstr(boot, "video=800x600 extra=keep"));
    assert(sample.boot_flags == 2 && find(DU_LABEL, "Saved. Serial logging changes at the next boot."));
    fail_save = 1; click("Apply to BOOT.CFG"); assert(find(DU_LABEL, "BOOT.CFG could not be saved."));
    strcpy(boot, "serial=0 serial=1"); tab(2); assert(!kind(DU_CHECKBOX)->value);
    strcpy(boot, "safe=0"); tab(2); assert(kind(DU_CHECKBOX)->value);
    assert(app.log.readonly && app.log.len==CP_LOG_BYTES && app.log_total==320u*1024 && !app.log_offset);
    at_click_widget(&ui,CP_LOG_NEXT); assert(app.log_offset==CP_LOG_BYTES);
    at_click_widget(&ui,CP_LOG_PREV); assert(!app.log_offset);
    du_focus(&ui,CP_LOG_VIEW); size_t length=app.log.len;
    at_tap(&ui,0x1e); assert(app.log.len==length && !app.log.modified);
    log_error=1; at_click_widget(&ui,CP_OPEN_LOG); assert(!app.log.len && strstr(app.log_status,"No such file"));
    log_error=0; at_click_widget(&ui,CP_OPEN_LOG); assert(app.log.len==CP_LOG_BYTES);
    assert(loads >= 3); cp_detach(&app);
    /* Driver names and readiness are metadata, including software-only boots. */
    device_fixture(&sample);
    sample.devices[0].id=CIUKI_DEVICE_ACCELERATOR_ID;
    strcpy(sample.devices[0].driver_display_name,"Recording display driver");
    strcpy(sample.devices[0].reason,"none"); sample.devices[0].accel_ready=1;
    cp_engine_refresh(&app); assert(!strcmp(app.chip_name,"Recording display driver") && !strcmp(app.engine_line,"2D acceleration: enabled"));
    sample.devices[0].state=CIUKI_DEVICE_QUARANTINED; strcpy(sample.devices[0].reason,"engine_timeout");
    cp_engine_refresh(&app); assert(strstr(app.engine_line,"2D acceleration: disabled:") && strstr(app.engine_line,"hardware error"));
    sample.devices[0].state=CIUKI_DEVICE_READY; sample.devices[0].accel_ready=0;
    cp_engine_refresh(&app); assert(strstr(app.engine_line,"2D acceleration: disabled:"));
    sample.devices[0].accel_ready=1;
    strcpy(sample.devices[0].reason,"attempt_retained");
    app.host.accel_retry=action;
    cp_engine_refresh(&app);
    assert(!strcmp(app.engine_line,"2D acceleration: enabled") && app.retry_available);
    assert(strstr(app.render3d_line,"the previous startup test did not finish"));
    isa_resource_page();
    legacy_wizard();
    isa_lifecycle();
    /* fx-cardbus: PC Card (PCMCIA) Properties lists every function and empty
     * socket; Stop asks the selected socket's card to stop (call 107). */
    cp_open(&app, CP_PCCARD);
    struct du_widget *pc_list = kind(DU_LISTVIEW);
    assert(pc_list && pc_list->count == 2);   /* one row per socket (card), as Windows 98 */
    assert(!strcmp(pc_list->items[0].text[0], "Socket 1") && !strcmp(pc_list->items[0].text[1], "3Com Megahertz 3CXEM556") &&
           !strcmp(pc_list->items[0].text[2], "No driver"));
    assert(!strcmp(pc_list->items[1].text[0], "Socket 2") && !strcmp(pc_list->items[1].text[1], "CardBus 10ec:8139") &&
           !strcmp(pc_list->items[1].text[2], "Working"));
    du_post(&ui, DU_EV_SELECT, pc_list->id, 1);
    click("Stop");
    assert(pccard_stops == 1 && pccard_stop_socket == 1);
    assert(!strcmp(du_get(&ui, 9303)->text, "You may safely remove this device."));
    pc_list = kind(DU_LISTVIEW);
    assert(pc_list->count == 2 && !strcmp(pc_list->items[1].text[1], "(Stopped: you may remove the card)") &&
           !strcmp(pc_list->items[1].text[2], "Stopped"));
    render(renders, "control-pccard-stopped");
    click("Control Panel");
    cp_detach(&app);
    puts("PASS device manager: nine categorized applets, keyboard navigation, bounded class tree, refresh, Properties, drivers/leases, system and preserving BOOT.CFG edits");
    return 0;
}
