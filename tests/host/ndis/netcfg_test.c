/* fx-ndis round 31 (lead decision 3): the network configuration subsystem
 * (apps/ndhelper/netcfg.c) against a model notify object shaped as an
 * intermediate driver's (Microsoft "Intermediate Driver Notify Object": it
 * installs virtual miniports and keeps their names in the protocol's
 * per-adapter UpperBindings), with a model registry.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "apps/ndhelper/netcfg.h"
#include "apps/ndhelper/netcfg_list.h"
#include "apps/ndhelper/command.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
static unsigned checks;
/* --- environment ------------------------------------------------------- */
struct env {
    unsigned allocs, frees, opened, reconfigs, installs, deinstalls;
    char keys[16][NCX_TEXT];
    int refuse_install;
    char reconfig_upper[NCX_TEXT], reconfig_lower[NCX_TEXT];
    /* Round 32: the property sheet, page destruction, the selection. */
    int sheet_result;unsigned sheets,destroyed,selects;char caption[NCX_TEXT];unsigned sheet_pages;
    int select_result;char select_id[NCX_TEXT];unsigned select_cls;
    char deinstalled[NCX_TEXT];
};
static struct env *current;
static void *e_alloc(void *ctx,size_t n) { ((struct env *)ctx)->allocs++;return malloc(n); }
static void e_free(void *ctx,void *p) { if(p) ((struct env *)ctx)->frees++;free(p); }
/* A string a method returned (CoTaskMemFree). */
static void wfree(void *p) { e_free(current,p); }
static uint32_t e_open(void *ctx,const char *path,void **key)
{
    struct env *e=ctx;
    if(e->opened>=16) return 8;
    snprintf(e->keys[e->opened],NCX_TEXT,"%s",path);*key=e->keys[e->opened++];return 0;
}
static unsigned e_widen(void *ctx,const char *t,ncx_wchar *out,unsigned cap)
{ (void)ctx;unsigned i=0;for(;t[i];i++) { if(i+1>=cap) return 0;out[i]=(unsigned char)t[i]; }out[i]=0;return i+1; }
static unsigned e_narrow(void *ctx,const ncx_wchar *w,char *out,unsigned cap)
{ (void)ctx;unsigned i=0;for(;w[i];i++) { if(i+1>=cap || w[i]>127) return 0;out[i]=(char)w[i]; }out[i]=0;return i+1; }
static ncx_hresult e_install(void *ctx,unsigned cls,const char *id,struct ncx_component_desc *d)
{
    struct env *e=ctx;
    if(e->refuse_install || cls!=NCX_CLASS_NET || strcasecmp(id,"iansminiport")) return NCX_NETCFG_E_ADAPTER_NOT_FOUND;
    e->installs++;
    snprintf(d->id,sizeof(d->id),"iansminiport");snprintf(d->display,sizeof(d->display),"Intel(R) Advanced Network Services Virtual Adapter");
    ncx_guid_parse("{2B3C4D5E-0000-8000-8000-00000000000A}",&d->instance);d->instance.data4[7]=(uint8_t)(0x0a+e->installs);
    ncx_guid_format(&d->instance,d->bind_name);
    snprintf(d->devnode,sizeof(d->devnode),"ROOT\\NET\\%04u",e->installs-1);
    snprintf(d->param_key,sizeof(d->param_key),"System\\CurrentControlSet\\Control\\Class\\{4D36E972-E325-11CE-BFC1-08002BE10318}\\%04u",10+e->installs);
    snprintf(d->upper,sizeof(d->upper),"ndis5");snprintf(d->lower,sizeof(d->lower),"nolower");
    d->characteristics=NCX_NCF_VIRTUAL;
    return NCX_S_OK;
}
static ncx_hresult e_deinstall(void *ctx,const struct ncx_component_desc *d)
{ struct env *e=ctx;e->deinstalls++;snprintf(e->deinstalled,NCX_TEXT,"%s",d->param_key);return NCX_S_OK; }
static int e_sheet(void *ctx,void *window,const char *caption,void *const *pages,unsigned count,const ncx_wchar *start)
{
    struct env *e=ctx;(void)window;(void)start;
    e->sheets++;e->sheet_pages=count;snprintf(e->caption,NCX_TEXT,"%s",caption);
    for(unsigned i=0;i<count;i++) assert(pages[i]==(void *)(uintptr_t)(0x1000+i));
    return e->sheet_result;
}
static void e_destroy(void *ctx,void *page) { (void)page;((struct env *)ctx)->destroyed++; }
static void *e_create(void *ctx);
static int e_select(void *ctx,unsigned cls,void *window,char id[NCX_TEXT])
{
    struct env *e=ctx;(void)window;e->selects++;e->select_cls=cls;
    if(e->select_result>0) snprintf(id,NCX_TEXT,"%s",e->select_id);
    return e->select_result;
}
static ncx_hresult e_reconfig(void *ctx,uint32_t layer,const char *u,const char *l,const void *data,uint32_t bytes)
{
    struct env *e=ctx;(void)data;
    assert(layer==1 && bytes==4);
    e->reconfigs++;snprintf(e->reconfig_upper,NCX_TEXT,"%s",u);snprintf(e->reconfig_lower,NCX_TEXT,"%s",l);return NCX_S_OK;
}
/* --- the model notify object ------------------------------------------- */
typedef ncx_hresult (W32API *qi_fn)(void *,const struct ncx_guid *,void **);
typedef uint32_t (W32API *ref_fn)(void *);
#define VT(o) (*(void *const *const *)(o))
#define QI(o,iid,out) ((qi_fn)VT(o)[0])(o,iid,out)
#define ADDREF(o) ((ref_fn)VT(o)[1])(o)
#define RELEASE(o) ((ref_fn)VT(o)[2])(o)
struct model {
    const void *control_vtbl, *setup_vtbl, *binding_vtbl, *global_vtbl, *propui_vtbl;
    unsigned refs;
    void *component, *netcfg;
    int installing, initialized;
    char log[512];
    unsigned virtuals;                 /* virtual miniports created */
    void *virtual_component[4];
    char adapter_guid[4][39];          /* UpperBindings keys */
    unsigned adapters;
    int fail_install, fail_registry, disable_self, global;
    int enabled_paths, disabled_paths;
    struct env *env;
    /* Round 32: INetCfgComponentPropertyUi (propui), its answers, the
     * global mask, and what the property methods saw. */
    int propui, no_ui, invalid_rounds, pages, remove_on_apply, raise_in_install;
    uint32_t mask;
    char context_guid[39];
    int raised;
    /* Round 32 (agent I): RaisePropertyUi during Install on another
     * component, found by its INF ID (INetCfg::FindComponent). */
    const char *raise_other;
    const char *own_key;               /* its component's parameter key (NULL: the iANS protocol's) */
};
#define FROM(p,field) ((struct model *)((char *)(p)-offsetof(struct model,field)))
static void say(struct model *m,const char *t) { strncat(m->log,t,sizeof(m->log)-strlen(m->log)-1); }
static ncx_hresult W32API m_qi(struct model *m,const struct ncx_guid *iid,void **out)
{
    *out=0;
    if(ncx_guid_equal(iid,&NCX_IID_IUnknown) || ncx_guid_equal(iid,&NCX_IID_INetCfgComponentControl)) *out=&m->control_vtbl;
    else if(ncx_guid_equal(iid,&NCX_IID_INetCfgComponentSetup)) *out=&m->setup_vtbl;
    else if(ncx_guid_equal(iid,&NCX_IID_INetCfgComponentNotifyBinding)) *out=&m->binding_vtbl;
    else if(ncx_guid_equal(iid,&NCX_IID_INetCfgComponentNotifyGlobal) && m->global) *out=&m->global_vtbl;
    else if(ncx_guid_equal(iid,&NCX_IID_INetCfgComponentPropertyUi) && m->propui) *out=&m->propui_vtbl;
    else return NCX_E_NOINTERFACE;
    m->refs++;return NCX_S_OK;
}
#define FORWARD(field) \
    static ncx_hresult W32API field##_qi(void *s,const struct ncx_guid *i,void **o) { return m_qi(FROM(s,field##_vtbl),i,o); } \
    static uint32_t W32API field##_addref(void *s) { return ++FROM(s,field##_vtbl)->refs; } \
    static uint32_t W32API field##_release(void *s) { return --FROM(s,field##_vtbl)->refs; }
FORWARD(control) FORWARD(setup) FORWARD(binding) FORWARD(global) FORWARD(propui)
static ncx_hresult W32API control_initialize(void *s,void *component,void *netcfg,int32_t installing)
{
    struct model *m=FROM(s,control_vtbl);
    assert(!m->initialized);m->initialized=1;
    ADDREF(component);ADDREF(netcfg);m->component=component;m->netcfg=netcfg;m->installing=installing;
    say(m,installing?"init(1) ":"init(0) ");return NCX_S_OK;
}
/* GetId / GetBindName through the component, as the object reads its own identity. */
static void text_of(void *component,unsigned slot,char *out,size_t cap)
{
    ncx_wchar *w=0;
    assert(((ncx_hresult (W32API *)(void *,ncx_wchar **))VT(component)[slot])(component,&w)==NCX_S_OK);
    size_t i=0;for(;w[i] && i+1<cap;i++) out[i]=(char)w[i];out[i]=0;wfree(w);
}
static ncx_hresult W32API control_apply_registry(void *s)
{
    struct model *m=FROM(s,control_vtbl);
    say(m,"registry ");
    if(m->fail_registry) return NCX_E_FAIL;
    /* The protocol's parameter key, then each adapter's UpperBindings as a
     * MUX notify object keeps them (OpenParamKey on its own component). */
    void *key=0;
    assert(((ncx_hresult (W32API *)(void *,void **))VT(m->component)[13])(m->component,&key)==NCX_S_OK && key);
    assert(!strcmp(key,m->own_key?m->own_key:"System\\CurrentControlSet\\Services\\iANSProtocol\\Parameters"));
    for(unsigned v=0;v<m->virtuals;v++) {
        assert(((ncx_hresult (W32API *)(void *,void **))VT(m->virtual_component[v])[13])(m->virtual_component[v],&key)==NCX_S_OK);
        assert(strstr(key,"Control\\Class\\{4D36E972-E325-11CE-BFC1-08002BE10318}\\001"));
    }
    return NCX_S_OK;
}
static ncx_hresult W32API control_apply_pnp(void *s,void *callback)
{
    struct model *m=FROM(s,control_vtbl);
    say(m,"pnp ");
    /* NdisReconfigure-style notification to the protocol for one adapter. */
    static const ncx_wchar upper[]={'i','A','N','S','P','r','o','t','o','c','o','l',0};
    ncx_wchar lower[40];for(unsigned i=0;i<39;i++) lower[i]=(unsigned char)m->adapter_guid[0][i];
    uint32_t data=1;
    return ((ncx_hresult (W32API *)(void *,uint32_t,const ncx_wchar *,const ncx_wchar *,const void *,uint32_t))VT(callback)[3])
           (callback,1,upper,lower,&data,4);
}
static ncx_hresult W32API control_cancel(void *s) { say(FROM(s,control_vtbl),"cancel ");return NCX_S_OK; }
static ncx_hresult W32API setup_install(void *s,uint32_t flags)
{
    struct model *m=FROM(s,setup_vtbl);
    assert(flags==NCX_NSF_POSTSYSINSTALL);
    say(m,"install ");
    if(m->fail_install) return NCX_E_FAIL;
    /* Round 32: RaisePropertyUi on its own component during Install. */
    if(m->raise_in_install) {
        typedef ncx_hresult (W32API *raise_fn)(void *,void *,uint32_t,void *);
        void *target=m->component,*found=0;
        if(m->raise_other) {
            ncx_wchar id[64];unsigned i=0;for(;m->raise_other[i];i++) id[i]=(unsigned char)m->raise_other[i];id[i]=0;
            assert(((ncx_hresult (W32API *)(void *,const ncx_wchar *,void **))VT(m->netcfg)[8])(m->netcfg,id,&found)==NCX_S_OK && found);
            target=found;
        }
        m->raised=((raise_fn)VT(target)[14])(target,0,m->raise_in_install==2?NCX_NCRP_SHOW_PROPERTY_UI:NCX_NCRP_QUERY_PROPERTY_UI,0);
        if(found) RELEASE(found);
    }
    /* Its identity, then one virtual miniport (INetCfgClassSetup::Install). */
    char id[64],bind[64];text_of(m->component,6,id,sizeof(id));text_of(m->component,11,bind,sizeof(bind));
    assert(!strcmp(id,"iansprotocol") && !strcmp(bind,"iANSProtocol"));
    void *setup=0;
    assert(((ncx_hresult (W32API *)(void *,const struct ncx_guid *,const struct ncx_guid *,void **))VT(m->netcfg)[9])
           (m->netcfg,&ncx_class_guid[NCX_CLASS_NET],&NCX_IID_INetCfgClassSetup,&setup)==NCX_S_OK);
    static const ncx_wchar mini[]={'i','A','N','S','M','i','n','i','p','o','r','t',0};
    void *component=0;
    ncx_hresult r=((ncx_hresult (W32API *)(void *,const ncx_wchar *,void *,uint32_t,uint32_t,const ncx_wchar *,const ncx_wchar *,void **))
                   VT(setup)[4])(setup,mini,0,0,0,0,0,&component);
    RELEASE(setup);
    if(r<0) return r;
    m->virtual_component[m->virtuals++]=component;
    return NCX_S_OK;
}
static ncx_hresult W32API setup_upgrade(void *s,uint32_t a,uint32_t b) { (void)s;(void)a;(void)b;return NCX_S_OK; }
static ncx_hresult W32API setup_answer(void *s,const ncx_wchar *a,const ncx_wchar *b) { (void)s;(void)a;(void)b;return NCX_S_OK; }
static ncx_hresult W32API setup_removing(void *s) { say(FROM(s,setup_vtbl),"removing ");return NCX_S_OK; }
/* A path to its own virtual miniport is refused (the IM never binds its
 * protocol edge to itself); each physical adapter's GUID is kept. */
static ncx_hresult W32API binding_query(void *s,uint32_t flags,void *path)
{
    struct model *m=FROM(s,binding_vtbl);
    assert(flags==(NCX_NCN_ADD|NCX_NCN_ENABLE));
    void *e=0,*bi=0,*lower=0;uint32_t got=0,depth=0;
    assert(((ncx_hresult (W32API *)(void *,uint32_t *))VT(path)[9])(path,&depth)==NCX_S_OK && depth==1);
    assert(((ncx_hresult (W32API *)(void *,void **))VT(path)[10])(path,&e)==NCX_S_OK);
    assert(((ncx_hresult (W32API *)(void *,uint32_t,void **,uint32_t *))VT(e)[3])(e,1,&bi,&got)==NCX_S_OK && got==1);
    RELEASE(e);
    char name[16];text_of(bi,3,name,sizeof(name));assert(!strcmp(name,"ndis5"));
    assert(((ncx_hresult (W32API *)(void *,void **))VT(bi)[5])(bi,&lower)==NCX_S_OK);RELEASE(bi);
    uint32_t chars=0;assert(((ncx_hresult (W32API *)(void *,uint32_t *))VT(lower)[7])(lower,&chars)==NCX_S_OK);
    ncx_hresult r=NCX_S_OK;
    if(chars&NCX_NCF_VIRTUAL) r=NCX_NETCFG_S_DISABLE_QUERY;
    else if(m->adapters<4) {
        struct ncx_guid g;assert(((ncx_hresult (W32API *)(void *,struct ncx_guid *))VT(lower)[8])(lower,&g)==NCX_S_OK);
        ncx_guid_format(&g,m->adapter_guid[m->adapters++]);
    }
    RELEASE(lower);
    return r;
}
static ncx_hresult W32API binding_notify(void *s,uint32_t flags,void *path)
{
    struct model *m=FROM(s,binding_vtbl);(void)path;
    if(flags&NCX_NCN_DISABLE) m->disabled_paths++;
    if(flags&NCX_NCN_ENABLE) m->enabled_paths++;
    if(flags&NCX_NCN_REMOVE) say(m,"path-removed ");
    return NCX_S_OK;
}
/* Asked only after Initialize ("No other notify object interface methods
 * are called until Initialize returns"). */
static ncx_hresult W32API global_supported(void *s,uint32_t *mask)
{ struct model *m=FROM(s,global_vtbl);assert(m->initialized);*mask=m->mask?m->mask:NCX_NCN_NET|NCX_NCN_BINDING_PATH;return NCX_S_OK; }
static ncx_hresult W32API global_query(void *s,uint32_t f,void *p) { (void)s;(void)f;(void)p;return NCX_S_OK; }
static ncx_hresult W32API global_notify_path(void *s,uint32_t f,void *p) { (void)s;(void)f;(void)p;say(FROM(s,global_vtbl),"syspath ");return NCX_S_OK; }
static ncx_hresult W32API global_component(void *s,uint32_t f,void *c)
{
    (void)c;assert(f==(NCX_NCN_ADD|NCX_NCN_NET) || f==(NCX_NCN_REMOVE|NCX_NCN_NET));
    say(FROM(s,global_vtbl),f&NCX_NCN_REMOVE?"syscomponent-remove ":"syscomponent ");return NCX_S_OK;
}
/* Round 32: INetCfgComponentPropertyUi, shaped as the DDK MUX sample's
 * (Windows-driver-samples network/ndis/mux/notifyob/notify.cpp: pages from
 * MergePropPages with CoTaskMemAlloc, ApplyProperties may DeInstall a
 * virtual miniport). */
static ncx_hresult W32API propui_query(void *s,void *context)
{
    struct model *m=FROM(s,propui_vtbl);
    say(m,"query ");
    if(context) {
        void *info=0;struct ncx_guid g;
        assert(QI(context,&NCX_IID_INetLanConnectionUiInfo,&info)==NCX_S_OK && info);
        assert(((ncx_hresult (W32API *)(void *,struct ncx_guid *))VT(info)[3])(info,&g)==NCX_S_OK);
        ncx_guid_format(&g,m->context_guid);RELEASE(info);
    }
    return m->no_ui?NCX_S_FALSE:NCX_S_OK;
}
static ncx_hresult W32API propui_context(void *s,void *context) { (void)context;assert(FROM(s,propui_vtbl)->initialized);say(FROM(s,propui_vtbl),"context ");return NCX_S_OK; }
static ncx_hresult W32API propui_merge(void *s,uint32_t *defaults,uint8_t **pages,uint32_t *count,void *window,const ncx_wchar **start)
{
    struct model *m=FROM(s,propui_vtbl);(void)window;
    say(m,"merge ");*defaults=0;*start=0;*count=0;*pages=0;
    if(!m->pages) return NCX_S_OK;
    void **list=e_alloc(m->env,(size_t)m->pages*sizeof(void *));
    for(int i=0;i<m->pages;i++) list[i]=(void *)(uintptr_t)(0x1000+i);
    *pages=(uint8_t *)list;*count=(uint32_t)m->pages;return NCX_S_OK;
}
static ncx_hresult W32API propui_validate(void *s,void *window)
{
    struct model *m=FROM(s,propui_vtbl);(void)window;
    say(m,"validate ");
    if(m->invalid_rounds>0) { m->invalid_rounds--;return NCX_S_FALSE; }
    return NCX_S_OK;
}
static ncx_hresult W32API propui_apply(void *s)
{
    struct model *m=FROM(s,propui_vtbl);
    say(m,"apply ");
    if(m->remove_on_apply) {
        /* Remove the virtual adapter (a team) through INetCfgClassSetup::DeInstall. */
        void *setup=0,*virt=0;
        static const ncx_wchar mini[]={'i','a','n','s','m','i','n','i','p','o','r','t',0};
        assert(((ncx_hresult (W32API *)(void *,const ncx_wchar *,void **))VT(m->netcfg)[8])(m->netcfg,mini,&virt)==NCX_S_OK);
        assert(((ncx_hresult (W32API *)(void *,const struct ncx_guid *,const struct ncx_guid *,void **))VT(m->netcfg)[9])
               (m->netcfg,&ncx_class_guid[NCX_CLASS_NET],&NCX_IID_INetCfgClassSetup,&setup)==NCX_S_OK);
        assert(((ncx_hresult (W32API *)(void *,void *,void *,ncx_wchar **))VT(setup)[5])(setup,virt,0,0)==NCX_S_OK);
        RELEASE(setup);RELEASE(virt);
    }
    return NCX_S_OK;
}
static ncx_hresult W32API propui_cancel(void *s) { say(FROM(s,propui_vtbl),"cancelprops ");return NCX_S_OK; }
static void *const control_vt[]={(void *)control_qi,(void *)control_addref,(void *)control_release,(void *)control_initialize,
                                 (void *)control_apply_registry,(void *)control_apply_pnp,(void *)control_cancel};
static void *const setup_vt[]={(void *)setup_qi,(void *)setup_addref,(void *)setup_release,(void *)setup_install,(void *)setup_upgrade,
                               (void *)setup_answer,(void *)setup_removing};
static void *const binding_vt[]={(void *)binding_qi,(void *)binding_addref,(void *)binding_release,(void *)binding_query,(void *)binding_notify};
static void *const global_vt[]={(void *)global_qi,(void *)global_addref,(void *)global_release,(void *)global_supported,(void *)global_query,
                                (void *)global_notify_path,(void *)global_component};
static void *const propui_vt[]={(void *)propui_qi,(void *)propui_addref,(void *)propui_release,(void *)propui_query,(void *)propui_context,
                                (void *)propui_merge,(void *)propui_validate,(void *)propui_apply,(void *)propui_cancel};
static void model_init(struct model *m,struct env *e)
{
    memset(m,0,sizeof(*m));m->control_vtbl=control_vt;m->setup_vtbl=setup_vt;m->binding_vtbl=binding_vt;m->global_vtbl=global_vt;
    m->propui_vtbl=propui_vt;
    m->refs=1;m->env=e;
}
static void model_done(struct model *m)
{
    if(m->component) RELEASE(m->component);
    if(m->netcfg) RELEASE(m->netcfg);
    for(unsigned v=0;v<m->virtuals;v++) RELEASE(m->virtual_component[v]);
    assert(m->refs==1);
}
/* --- components ---------------------------------------------------------- */
static void components(struct ncx_component_desc d[3])
{
    memset(d,0,3*sizeof(*d));
    d[0].cls=NCX_CLASS_NETTRANS;strcpy(d[0].id,"iansprotocol");strcpy(d[0].display,"Intel(R) Advanced Network Services Protocol");
    strcpy(d[0].bind_name,"iANSProtocol");strcpy(d[0].param_key,"System\\CurrentControlSet\\Services\\iANSProtocol\\Parameters");
    strcpy(d[0].upper,"tdi");strcpy(d[0].lower,"ndis5,ndisatm");
    ncx_guid_parse("{11111111-2222-8333-8444-555555555555}",&d[0].instance);
    for(unsigned i=1;i<3;i++) {
        d[i].cls=NCX_CLASS_NET;snprintf(d[i].id,NCX_TEXT,"pci\\ven_8086&dev_100e");
        snprintf(d[i].display,NCX_TEXT,"Intel(R) PRO/1000 MT Network Connection #%u",i);
        snprintf(d[i].devnode,NCX_TEXT,"PCI\\VEN_8086&DEV_100E&SUBSYS_001E8086&REV_02\\00000%u",i);
        snprintf(d[i].param_key,NCX_TEXT,"System\\CurrentControlSet\\Control\\Class\\{4D36E972-E325-11CE-BFC1-08002BE10318}\\000%u",i);
        strcpy(d[i].upper,"ndis5");strcpy(d[i].lower,"ethernet");d[i].characteristics=NCX_NCF_PHYSICAL;
        ncx_guid_parse(i==1?"{A0000000-0000-8000-8000-000000000001}":"{A0000000-0000-8000-8000-000000000002}",&d[i].instance);
        ncx_guid_format(&d[i].instance,d[i].bind_name);
    }
}
static struct ncx_ops ops_of(struct env *e)
{ return (struct ncx_ops){e,e_alloc,e_free,e_open,e_widen,e_narrow,e_install,e_deinstall,e_reconfig,0,0,0,0,0,0}; }
/* Round 32: the same with the sheet, page destruction and selection. */
static struct ncx_ops ops_ui(struct env *e)
{ struct ncx_ops o=ops_of(e);o.sheet=e_sheet;o.destroy_page=e_destroy;o.select=e_select;return o; }
/* A virtual adapter its notify object installed earlier, listed as a component (dp_netcfg_list). */
static void virtual_component(struct ncx_component_desc *v)
{
    memset(v,0,sizeof(*v));v->cls=NCX_CLASS_NET;strcpy(v->id,"iansminiport");strcpy(v->display,"Intel(R) ANS virtual adapter");
    ncx_guid_parse("{2B3C4D5E-0000-8000-8000-00000000000B}",&v->instance);ncx_guid_format(&v->instance,v->bind_name);
    strcpy(v->devnode,"ROOT\\NET\\0000");
    strcpy(v->param_key,"System\\CurrentControlSet\\Control\\Class\\{4D36E972-E325-11CE-BFC1-08002BE10318}\\0100");
    strcpy(v->upper,"ndis5");strcpy(v->lower,"nolower");v->characteristics=NCX_NCF_VIRTUAL|0x20u|0x80u|0x8000u;
}
static struct model fresh;
static void *e_create(void *ctx)
{ model_init(&fresh,ctx);fresh.propui=1;fresh.pages=1;fresh.refs=2;return &fresh.control_vtbl; }
/* fx-ndis round 32: the property UI (RaisePropertyUi / the Network panel's Properties). */
static void properties(void)
{
    struct env e;memset(&e,0,sizeof(e));current=&e;
    struct ncx_ops ops=ops_ui(&e);struct ncx_component_desc d[4];components(d);virtual_component(&d[3]);
    struct ncx_session *s=calloc(1,sizeof(*s));struct model m;struct ncx_property_trace t;
    /* OK: query (the LAN connection of adapter 1), Initialize(FALSE), SetContext, the pages, validate, apply, the subsystem's apply. */
    assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);m.propui=1;m.pages=2;e.sheet_result=1;
    assert(ncx_run_properties(s,&m.control_vtbl,0,1,&t)==NCX_S_OK);
    assert(!strcmp(m.log,"query init(0) context merge validate apply registry pnp ") && t.result==1 && t.pages==2 && t.sheets==1);
    assert(!strcmp(m.context_guid,"{A0000000-0000-8000-8000-000000000001}") && !strcmp(e.caption,d[0].display) && e.sheet_pages==2);
    assert(!e.destroyed && e.reconfigs==1);model_done(&m);checks++;
    /* Cancel: CancelProperties, nothing applied. */
    assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);m.propui=1;m.pages=1;e.sheet_result=0;
    assert(ncx_run_properties(s,&m.control_vtbl,0,-1,&t)==NCX_S_FALSE);
    assert(!strcmp(m.log,"query init(0) context merge cancelprops ") && t.result==0 && !m.context_guid[0]);model_done(&m);checks++;
    /* Invalid once: the pages again, then applied. */
    assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);m.propui=1;m.pages=1;m.invalid_rounds=1;e.sheet_result=1;e.sheets=0;
    assert(ncx_run_properties(s,&m.control_vtbl,0,2,&t)==NCX_S_OK);
    assert(!strcmp(m.log,"query init(0) context merge validate merge validate apply registry pnp ") && t.sheets==2 && t.validations==2 && e.sheets==2);
    model_done(&m);checks++;
    /* Never valid: bounded, then discarded. */
    assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);m.propui=1;m.pages=1;m.invalid_rounds=1000;e.sheets=0;
    assert(ncx_run_properties(s,&m.control_vtbl,0,-1,&t)==NCX_S_FALSE && t.result==0 && t.sheets==NCX_PROPERTY_ROUNDS && strstr(m.log,"cancelprops "));
    model_done(&m);checks++;
    /* No UI for the context, no PropertyUi at all, no pages: S_FALSE, nothing initialized or shown. */
    assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);m.propui=1;m.no_ui=1;e.sheets=0;
    assert(ncx_run_properties(s,&m.control_vtbl,0,-1,&t)==NCX_S_FALSE && t.result==2 && !strcmp(m.log,"query ") && !e.sheets);model_done(&m);
    assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);
    assert(ncx_run_properties(s,&m.control_vtbl,0,-1,&t)==NCX_S_FALSE && t.result==2 && !m.log[0]);model_done(&m);
    assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);m.propui=1;
    assert(ncx_run_properties(s,&m.control_vtbl,0,-1,&t)==NCX_S_FALSE && t.result==2 && strstr(m.log,"merge cancelprops"));model_done(&m);checks+=3;
    /* The sheet fails: the pages it did not show are destroyed. */
    assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);m.propui=1;m.pages=3;e.sheet_result=-1;e.destroyed=0;
    assert(ncx_run_properties(s,&m.control_vtbl,0,-1,&t)==NCX_E_FAIL && t.result==-1 && e.destroyed==3);model_done(&m);checks++;
    /* A context that is no adapter. */
    assert(!ncx_session_init(s,&ops,d,4));assert(ncx_run_properties(s,&m.control_vtbl,0,0,&t)==NCX_E_INVALIDARG);checks++;
    /* ApplyProperties removing its virtual adapter (a team) through DeInstall: the adapter's key goes. */
    assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);m.propui=1;m.pages=1;m.remove_on_apply=1;e.sheet_result=1;e.deinstalls=0;
    assert(ncx_run_properties(s,&m.control_vtbl,0,-1,&t)==NCX_S_OK && e.deinstalls==1 && s->removed[3]);
    assert(!strcmp(e.deinstalled,d[3].param_key));model_done(&m);checks++;
    /* RaisePropertyUi from inside a run: the query answers through the object's PropertyUi. */
    assert(!ncx_session_init(s,&ops,d,3));model_init(&m,&e);m.propui=1;m.raise_in_install=1;m.global=1;
    struct ncx_trace it;assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&it)==NCX_S_OK && m.raised==NCX_S_OK);model_done(&m);
    assert(!ncx_session_init(s,&ops,d,3));model_init(&m,&e);m.raise_in_install=1;m.global=1;
    assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&it)==NCX_S_OK && m.raised==NCX_S_FALSE);model_done(&m);
    /* SHOW from inside a run: a new instance of the class shows its pages (CreateNotificationObject). */
    ops.create=e_create;
    assert(!ncx_session_init(s,&ops,d,3));model_init(&m,&e);m.propui=1;m.raise_in_install=2;m.global=1;e.sheet_result=1;
    assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&it)==NCX_S_OK && m.raised==NCX_S_OK);
    assert(!strcmp(fresh.log,"query init(0) context merge validate apply registry pnp ") && fresh.refs==1);
    model_done(&m);model_done(&fresh);ops.create=0;
    /* Without a sheet there is no property UI to raise. */
    struct ncx_ops plain=ops_of(&e);
    assert(!ncx_session_init(s,&plain,d,3));model_init(&m,&e);m.propui=1;m.raise_in_install=1;m.global=1;
    assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&it)==NCX_S_OK && m.raised==NCX_S_FALSE);model_done(&m);checks+=3;
    assert(e.allocs==e.frees && !s->live_enumerators);
    free(s);
}
/* fx-ndis round 32: SelectAndInstall and the removal of a virtual adapter from Device Manager. */
static void select_and_remove(void)
{
    struct env e;memset(&e,0,sizeof(e));current=&e;
    struct ncx_ops ops=ops_ui(&e);struct ncx_component_desc d[4];components(d);virtual_component(&d[3]);
    struct ncx_session *s=calloc(1,sizeof(*s));assert(!ncx_session_init(s,&ops,d,3));
    void *setup=0,*x=0;
    assert(((ncx_hresult (W32API *)(void *,const struct ncx_guid *,const struct ncx_guid *,void **))VT(ncx_netcfg(s))[9])
           (ncx_netcfg(s),&ncx_class_guid[NCX_CLASS_NET],&NCX_IID_INetCfgClassSetup,&setup)==NCX_S_OK);
    typedef ncx_hresult (W32API *select_fn)(void *,void *,void *,void **);
    /* Cancelled: HRESULT_FROM_WIN32(ERROR_CANCELLED), nothing installed. */
    e.select_result=0;assert(((select_fn)VT(setup)[3])(setup,0,0,&x)==NCX_E_CANCELLED && !x && s->count==3 && e.select_cls==NCX_CLASS_NET);
    /* Chosen: installed as Install installs it. */
    e.select_result=1;strcpy(e.select_id,"IANSMiniport");
    assert(((select_fn)VT(setup)[3])(setup,0,0,&x)==NCX_S_OK && x==&s->component[3] && e.installs==1);RELEASE(x);
    /* A choice no package provides, a failed dialog. */
    strcpy(e.select_id,"other");assert(((select_fn)VT(setup)[3])(setup,0,0,&x)==NCX_NETCFG_E_ADAPTER_NOT_FOUND && !x);
    e.select_result=-1;assert(((select_fn)VT(setup)[3])(setup,0,0,&x)==NCX_E_FAIL);
    RELEASE(setup);checks+=4;
    /* The removal of virtual adapter 3 (a component the protocol's notify object installed earlier). */
    assert(!ncx_session_init(s,&ops,d,4));
    assert(s->path_count==3);                     /* protocol -> both adapters and its own virtual adapter */
    struct model m;model_init(&m,&e);m.global=1;m.mask=NCX_NCN_NET|NCX_NCN_REMOVE|NCX_NCN_BINDING_PATH;e.deinstalls=0;
    struct ncx_trace t;
    assert(ncx_run_component_removal(s,&m.control_vtbl,3,&t)==NCX_S_OK);
    assert(!strcmp(m.log,"init(0) path-removed syscomponent-remove registry pnp ") && e.deinstalls==1 && s->removed[3]);
    assert(!strcmp(e.deinstalled,d[3].param_key) && t.notified==1);model_done(&m);checks++;
    /* Without NCN_REMOVE in its mask it is not told of the component. */
    assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);m.global=1;
    assert(ncx_run_component_removal(s,&m.control_vtbl,3,&t)==NCX_S_OK && !strcmp(m.log,"init(0) path-removed registry pnp "));model_done(&m);
    /* Component 0 or an unknown index: refused before anything runs. */
    assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);
    assert(ncx_run_component_removal(s,&m.control_vtbl,0,&t)==NCX_E_INVALIDARG && ncx_run_component_removal(s,&m.control_vtbl,9,&t)==NCX_E_INVALIDARG);
    assert(!m.log[0]);model_done(&m);
    /* ApplyRegistryChanges fails: CancelChanges. */
    assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);m.fail_registry=1;
    assert(ncx_run_component_removal(s,&m.control_vtbl,3,&t)==NCX_E_FAIL && t.failed==4 && strstr(m.log,"registry cancel "));model_done(&m);
    checks+=3;
    assert(e.allocs==e.frees && !s->live_enumerators);
    free(s);
}
static void guids(void)
{
    struct ncx_guid g;char t[39];
    assert(ncx_guid_parse("{4D36E975-E325-11CE-BFC1-08002BE10318}",&g) && ncx_guid_equal(&g,&ncx_class_guid[NCX_CLASS_NETTRANS]));
    ncx_guid_format(&g,t);assert(!strcmp(t,"{4D36E975-E325-11CE-BFC1-08002BE10318}"));
    assert(!ncx_guid_parse("4D36E975-E325-11CE-BFC1-08002BE10318",&g) && !ncx_guid_parse("{4D36E975-E325-11CE-BFC1-08002BE1031G}",&g));
    /* IIDs from netcfgx.idl / netcfgn.idl. */
    ncx_guid_format(&NCX_IID_INetCfg,t);assert(!strcmp(t,"{C0E8AE93-306E-11D1-AACF-00805FC1270E}"));
    ncx_guid_format(&NCX_IID_INetCfgComponentControl,t);assert(!strcmp(t,"{932238DF-BEA1-11D0-9298-00C04FC99DCF}"));
    ncx_guid_format(&NCX_IID_INetCfgComponentSetup,t);assert(!strcmp(t,"{932238E3-BEA1-11D0-9298-00C04FC99DCF}"));
    ncx_guid_format(&NCX_IID_INetCfgClassSetup,t);assert(!strcmp(t,"{C0E8AE9D-306E-11D1-AACF-00805FC1270E}"));
    checks++;
}
static void install_run(void)
{
    struct env e;memset(&e,0,sizeof(e));current=&e;
    struct ncx_ops ops=ops_of(&e);struct ncx_component_desc d[3];components(d);
    struct ncx_session *s=calloc(1,sizeof(*s));assert(s && !ncx_session_init(s,&ops,d,3));
    assert(s->path_count==2);                     /* protocol -> each adapter (ndis5) */
    struct model m;model_init(&m,&e);m.global=1;
    struct ncx_trace t;
    assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&t)==NCX_S_OK);
    assert(!strcmp(m.log,"init(1) install syscomponent registry pnp "));
    assert(t.failed==0 && t.installed==1 && e.installs==1);
    /* Three paths queried: two adapters and its own virtual miniport, which
     * it disabled. */
    assert(s->path_count==3 && t.queried==3 && t.notified==3 && t.disabled==1);
    assert(m.enabled_paths==2 && m.disabled_paths==1 && m.adapters==2);
    assert(!strcmp(m.adapter_guid[0],"{A0000000-0000-8000-8000-000000000001}"));
    assert(s->paths[2].enabled==0 && s->paths[0].enabled && s->paths[1].enabled);
    assert(e.reconfigs==1 && !strcmp(e.reconfig_upper,"iANSProtocol") && !strcmp(e.reconfig_lower,m.adapter_guid[0]));
    assert(e.opened==2);                          /* its own key, the virtual miniport's driver key */
    model_done(&m);
    assert(e.allocs==e.frees && !s->live_enumerators);
    free(s);checks++;
}
static void failures(void)
{
    struct env e;memset(&e,0,sizeof(e));current=&e;
    struct ncx_ops ops=ops_of(&e);struct ncx_component_desc d[3];components(d);
    struct ncx_session *s=calloc(1,sizeof(*s));
    /* Install fails: CancelChanges, no registry or PnP step. */
    assert(!ncx_session_init(s,&ops,d,3));
    struct model m;model_init(&m,&e);m.fail_install=1;struct ncx_trace t;
    assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&t)==NCX_E_FAIL);
    assert(t.failed==3 && !strcmp(m.log,"init(1) install cancel "));model_done(&m);checks++;
    /* ApplyRegistryChanges fails: CancelChanges, no PnP step. */
    assert(!ncx_session_init(s,&ops,d,3));
    model_init(&m,&e);m.fail_registry=1;
    assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&t)==NCX_E_FAIL);
    assert(t.failed==4 && !strcmp(m.log,"init(1) install registry cancel "));model_done(&m);checks++;
    /* The virtual package is not installed: the object's Install fails. */
    assert(!ncx_session_init(s,&ops,d,3));
    e.refuse_install=1;model_init(&m,&e);
    assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&t)==NCX_NETCFG_E_ADAPTER_NOT_FOUND);
    assert(t.failed==3 && s->count==3);model_done(&m);e.refuse_install=0;checks++;
    /* An object without INetCfgComponentControl is no notify object. */
    assert(!ncx_session_init(s,&ops,d,3));
    assert(ncx_run_install(s,0,NCX_NSF_POSTSYSINSTALL,&t)==NCX_E_POINTER && t.failed==1);checks++;
    assert(e.allocs==e.frees);free(s);
}
static void removal(void)
{
    struct env e;memset(&e,0,sizeof(e));current=&e;
    struct ncx_ops ops=ops_of(&e);struct ncx_component_desc d[3];components(d);
    struct ncx_session *s=calloc(1,sizeof(*s));assert(!ncx_session_init(s,&ops,d,3));
    struct model m;model_init(&m,&e);struct ncx_trace t;
    assert(ncx_run_remove(s,&m.control_vtbl,&t)==NCX_S_OK);
    assert(!strcmp(m.log,"init(0) removing path-removed path-removed registry pnp "));
    model_done(&m);free(s);checks++;
}
/* The subsystem objects as a client sees them. */
static void objects(void)
{
    struct env e;memset(&e,0,sizeof(e));current=&e;
    struct ncx_ops ops=ops_of(&e);struct ncx_component_desc d[3];components(d);
    struct ncx_session *s=calloc(1,sizeof(*s));assert(!ncx_session_init(s,&ops,d,3));
    void *netcfg=ncx_netcfg(s),*x=0;
    /* QueryInterface: INetCfg <-> INetCfgLock; unknown refused. */
    assert(QI(netcfg,&NCX_IID_INetCfgLock,&x)==NCX_S_OK && x==&s->lock);RELEASE(x);
    assert(QI(netcfg,&NCX_IID_INetCfgComponent,&x)==NCX_E_NOINTERFACE && !x);
    ncx_wchar *holder=0;
    assert(((ncx_hresult (W32API *)(void *,ncx_wchar **))VT(&s->lock)[5])(&s->lock,&holder)==NCX_S_OK && holder && holder[0]=='C');wfree(holder);
    /* Initialize/Apply on the subsystem's object are not the object's. */
    assert(((ncx_hresult (W32API *)(void *,void *))VT(netcfg)[3])(netcfg,0)==NCX_NETCFG_E_ALREADY_INITIALIZED);
    assert(((ncx_hresult (W32API *)(void *))VT(netcfg)[5])(netcfg)==NCX_NETCFG_E_IN_USE);
    /* EnumComponents(Net): the two adapters; FindComponent by INF ID, case-insensitive. */
    void *en=0,*items[4]={0};uint32_t got=0;
    assert(((ncx_hresult (W32API *)(void *,const struct ncx_guid *,void **))VT(netcfg)[7])(netcfg,&ncx_class_guid[NCX_CLASS_NET],&en)==NCX_S_OK);
    assert(((ncx_hresult (W32API *)(void *,uint32_t,void **,uint32_t *))VT(en)[3])(en,4,items,&got)==NCX_S_FALSE && got==2);
    assert(items[0]==&s->component[1] && items[1]==&s->component[2]);RELEASE(items[0]);RELEASE(items[1]);
    void *clone=0;assert(((ncx_hresult (W32API *)(void *,void **))VT(en)[6])(en,&clone)==NCX_S_OK);
    assert(((ncx_hresult (W32API *)(void *))VT(clone)[5])(clone)==NCX_S_OK);  /* Reset */
    assert(((ncx_hresult (W32API *)(void *,uint32_t))VT(clone)[4])(clone,3)==NCX_S_FALSE);
    RELEASE(clone);RELEASE(en);
    assert(((ncx_hresult (W32API *)(void *,const struct ncx_guid *,void **))VT(netcfg)[7])(netcfg,&NCX_IID_INetCfg,&en)==NCX_E_INVALIDARG);
    static const ncx_wchar want[]={'I','A','N','S','P','R','O','T','O','C','O','L',0},absent[]={'m','s','_','t','c','p','i','p',0};
    assert(((ncx_hresult (W32API *)(void *,const ncx_wchar *,void **))VT(netcfg)[8])(netcfg,want,&x)==NCX_S_OK && x==&s->component[0]);RELEASE(x);
    assert(((ncx_hresult (W32API *)(void *,const ncx_wchar *,void **))VT(netcfg)[8])(netcfg,absent,&x)==NCX_S_FALSE && !x);
    /* Component: bindings view, binding paths below the protocol, Unbind/Bind. */
    void *protocol=ncx_component(s,0),*bindings=0;
    assert(QI(protocol,&NCX_IID_INetCfgComponentBindings,&bindings)==NCX_S_OK);
    void *paths=0;assert(((ncx_hresult (W32API *)(void *,uint32_t,void **))VT(bindings)[8])(bindings,NCX_EBP_BELOW,&paths)==NCX_S_OK);
    void *p[3]={0};got=0;assert(((ncx_hresult (W32API *)(void *,uint32_t,void **,uint32_t *))VT(paths)[3])(paths,3,p,&got)==NCX_S_FALSE && got==2);
    ncx_wchar *token=0;assert(((ncx_hresult (W32API *)(void *,ncx_wchar **))VT(p[0])[7])(p[0],&token)==NCX_S_OK);
    char tok[96];size_t i=0;for(;token[i];i++) tok[i]=(char)token[i];tok[i]=0;wfree(token);
    assert(!strcmp(tok,"iANSProtocol->{A0000000-0000-8000-8000-000000000001}"));
    RELEASE(p[0]);RELEASE(p[1]);RELEASE(paths);
    assert(((ncx_hresult (W32API *)(void *,void *))VT(bindings)[6])(bindings,ncx_component(s,1))==NCX_S_OK);   /* IsBoundTo */
    assert(((ncx_hresult (W32API *)(void *,void *))VT(bindings)[4])(bindings,ncx_component(s,1))==NCX_S_OK);   /* UnbindFrom */
    assert(((ncx_hresult (W32API *)(void *,void *))VT(bindings)[6])(bindings,ncx_component(s,1))==NCX_S_FALSE);
    assert(((ncx_hresult (W32API *)(void *,void *))VT(bindings)[3])(bindings,ncx_component(s,1))==NCX_S_OK);   /* BindTo */
    static const ncx_wchar ndis5[]={'N','D','I','S','5',0},tdi[]={'t','d','i',0};
    assert(((ncx_hresult (W32API *)(void *,uint32_t,const ncx_wchar *))VT(bindings)[5])(bindings,NCX_NCF_LOWER,ndis5)==NCX_S_OK);
    assert(((ncx_hresult (W32API *)(void *,uint32_t,const ncx_wchar *))VT(bindings)[5])(bindings,NCX_NCF_LOWER,tdi)==NCX_S_FALSE);
    assert(((ncx_hresult (W32API *)(void *,uint32_t,const ncx_wchar *))VT(bindings)[5])(bindings,NCX_NCF_UPPER,tdi)==NCX_S_OK);
    /* Adapters cannot bind to each other ("ethernet" below, "ndis5" above). */
    assert(((ncx_hresult (W32API *)(void *,void *))VT(bindings)[7])(bindings,protocol)==NCX_S_FALSE);   /* not to itself */
    void *adapter_bindings=0;assert(QI(ncx_component(s,1),&NCX_IID_INetCfgComponentBindings,&adapter_bindings)==NCX_S_OK);
    assert(((ncx_hresult (W32API *)(void *,void *))VT(adapter_bindings)[7])(adapter_bindings,ncx_component(s,2))==NCX_S_FALSE);
    /* EBP_ABOVE an adapter: the protocol's path. */
    assert(((ncx_hresult (W32API *)(void *,uint32_t,void **))VT(adapter_bindings)[8])(adapter_bindings,NCX_EBP_ABOVE,&paths)==NCX_S_OK);
    got=0;assert(((ncx_hresult (W32API *)(void *,uint32_t,void **,uint32_t *))VT(paths)[3])(paths,1,p,&got)==NCX_S_OK && got==1 && p[0]==&s->path[0]);
    RELEASE(p[0]);RELEASE(paths);RELEASE(adapter_bindings);
    /* MoveBefore: the second adapter's path first. */
    assert(((ncx_hresult (W32API *)(void *,void *,void *))VT(bindings)[9])(bindings,&s->path[1],&s->path[0])==NCX_S_OK);
    assert(s->paths[0].lower==2 && s->paths[1].lower==1);
    RELEASE(bindings);
    /* Devnode and status only for adapters; OpenParamKey of an adapter is its driver key. */
    ncx_wchar *dn=0;
    assert(((ncx_hresult (W32API *)(void *,ncx_wchar **))VT(protocol)[9])(protocol,&dn)==NCX_E_UNEXPECTED && !dn);
    assert(((ncx_hresult (W32API *)(void *,ncx_wchar **))VT(ncx_component(s,1))[9])(ncx_component(s,1),&dn)==NCX_S_OK && dn[0]=='P');wfree(dn);
    void *key=0;assert(((ncx_hresult (W32API *)(void *,void **))VT(ncx_component(s,2))[13])(ncx_component(s,2),&key)==NCX_S_OK);
    assert(!strcmp(key,"System\\CurrentControlSet\\Control\\Class\\{4D36E972-E325-11CE-BFC1-08002BE10318}\\0002"));
    /* QueryNetCfgClass: NetTrans class finds the protocol, SelectAndInstall is not offered. */
    void *cls=0;
    assert(((ncx_hresult (W32API *)(void *,const struct ncx_guid *,const struct ncx_guid *,void **))VT(netcfg)[9])
           (netcfg,&ncx_class_guid[NCX_CLASS_NETTRANS],&NCX_IID_INetCfgClass,&cls)==NCX_S_OK);
    assert(((ncx_hresult (W32API *)(void *,const ncx_wchar *,void **))VT(cls)[3])(cls,want,&x)==NCX_S_OK && x==protocol);RELEASE(x);
    void *setup=0;assert(QI(cls,&NCX_IID_INetCfgClassSetup,&setup)==NCX_S_OK);
    assert(((ncx_hresult (W32API *)(void *,void *,void *,void **))VT(setup)[3])(setup,0,0,&x)==NCX_E_NOTIMPL);
    /* DeInstall of an installed component (not this session's): still referenced. */
    assert(((ncx_hresult (W32API *)(void *,void *,void *,ncx_wchar **))VT(setup)[5])(setup,protocol,0,0)==NCX_NETCFG_S_STILL_REFERENCED);
    RELEASE(setup);RELEASE(cls);
    /* A component installed by this session can be removed again. */
    void *net=0;
    assert(((ncx_hresult (W32API *)(void *,const struct ncx_guid *,const struct ncx_guid *,void **))VT(netcfg)[9])
           (netcfg,&ncx_class_guid[NCX_CLASS_NET],&NCX_IID_INetCfgClassSetup,&net)==NCX_S_OK);
    static const ncx_wchar mini[]={'i','a','n','s','m','i','n','i','p','o','r','t',0};
    void *added=0;
    assert(((ncx_hresult (W32API *)(void *,const ncx_wchar *,void *,uint32_t,uint32_t,const ncx_wchar *,const ncx_wchar *,void **))
            VT(net)[4])(net,mini,0,0,0,0,0,&added)==NCX_S_OK && added==&s->component[3]);
    assert(((ncx_hresult (W32API *)(void *,void *,void *,ncx_wchar **))VT(net)[5])(net,added,0,0)==NCX_S_OK && s->removed[3] && e.deinstalls==1);
    RELEASE(added);RELEASE(net);
    assert(e.allocs==e.frees && !s->live_enumerators);
    free(s);checks++;
}
/* The component list: written, read back exactly, slots taken once; malformed refused. */
static void list(void)
{
    struct ncx_component_desc d[3];components(d);
    static char text[NCX_LIST_MAX];size_t at=0;
    for(unsigned i=0;i<3;i++) { at=ncx_list_line(text,at,sizeof(text),'C',&d[i]);assert(at); }
    struct ncx_component_desc v;memset(&v,0,sizeof(v));v.cls=NCX_CLASS_NET;strcpy(v.id,"iansminiport");
    ncx_guid_parse("{2B3C4D5E-0000-8000-8000-00000000000B}",&v.instance);ncx_guid_format(&v.instance,v.bind_name);
    strcpy(v.devnode,"ROOT\\NET\\0000");strcpy(v.param_key,"System\\CurrentControlSet\\Control\\Class\\{4D36E972-E325-11CE-BFC1-08002BE10318}\\0100");
    strcpy(v.upper,"ndis5");strcpy(v.lower,"nolower");v.characteristics=NCX_NCF_VIRTUAL;strcpy(v.display,"Intel(R) ANS virtual adapter");
    for(unsigned i=0;i<2;i++) { v.instance.data4[7]=(uint8_t)(0x0b+i);at=ncx_list_line(text,at,sizeof(text),'I',&v);assert(at); }
    assert(!strncmp(text,"CiukiOS-NetCfg 2\nC\tnettrans\t{11111111-2222-8333-8444-555555555555}\tiansprotocol\tiANSProtocol\t-\t",70));
    struct ncx_list *l=calloc(1,sizeof(*l));
    assert(!ncx_list_parse(text,at,l) && l->count==3 && l->slots==2);
    assert(!memcmp(&l->component[0],&d[0],sizeof(d[0])) && !memcmp(&l->component[2],&d[2],sizeof(d[2])));
    assert(l->slot[1].instance.data4[7]==0x0c && !strcmp(l->slot[0].lower,"nolower") && l->slot[0].characteristics==1);
    assert(ncx_list_take(l,NCX_CLASS_NET,"IANSMiniport")==0 && ncx_list_take(l,NCX_CLASS_NET,"iansminiport")==1);
    assert(ncx_list_take(l,NCX_CLASS_NET,"iansminiport")==-1 && ncx_list_take(l,NCX_CLASS_NETTRANS,"iansminiport")==-1);
    /* CR LF lines are read as LF. */
    static char crlf[NCX_LIST_MAX];size_t n=0;
    for(size_t i=0;i<at;i++) { if(text[i]=='\n') crlf[n++]='\r';crlf[n++]=text[i]; }
    assert(!ncx_list_parse(crlf,n,l) && l->count==3);
    /* Refused: no magic, missing LF at the end, a field short, a bad class or GUID, no component line. */
    assert(ncx_list_parse(text+17,at-17,l)<0 && ncx_list_parse(text,at-1,l)<0);
    char bad[512];snprintf(bad,sizeof(bad),"CiukiOS-NetCfg 1\nC\tnet\t{11111111-2222-8333-8444-555555555555}\tx\t-\t-\t-\t-\t-\t0\n");
    assert(ncx_list_parse(bad,strlen(bad),l)<0);
    snprintf(bad,sizeof(bad),"CiukiOS-NetCfg 1\nC\tnetx\t{11111111-2222-8333-8444-555555555555}\tx\t-\t-\t-\t-\t-\t0\t-\n");
    assert(ncx_list_parse(bad,strlen(bad),l)<0);
    snprintf(bad,sizeof(bad),"CiukiOS-NetCfg 1\nC\tnet\t{11111111-2222-8333-8444-55555555555}\tx\t-\t-\t-\t-\t-\t0\t-\n");
    assert(ncx_list_parse(bad,strlen(bad),l)<0);
    snprintf(bad,sizeof(bad),"CiukiOS-NetCfg 1\nI\tnet\t{11111111-2222-8333-8444-555555555555}\tx\t-\t-\t-\t-\t-\t0\t-\n");
    assert(ncx_list_parse(bad,strlen(bad),l)<0);
    snprintf(bad,sizeof(bad),"CiukiOS-NetCfg 1\nC\tnet\t{11111111-2222-8333-8444-555555555555}\tx\t-\t-\t-\t-\t-\t0\t-\n");
    assert(!ncx_list_parse(bad,strlen(bad),l) && !l->component[0].bind_name[0]);
    /* A field holding a tab cannot be written. */
    strcpy(v.display,"a\tb");assert(!ncx_list_line(text,0,sizeof(text),'I',&v));
    free(l);checks++;
}
/* ndhelper.exe notify / unnotify command lines (command.h). */
static void command_line(void)
{
    struct ndh_command c;memset(&c,0,sizeof(c));
    for(unsigned i=0;i<NDH_TOKEN;i++) c.token[i]=(uint8_t)(0xa0+i);
    c.notify=1;c.count=1;strcpy(c.dll[0],"C:\\WINDOWS\\SYSTEM32\\PRONtObj.dll");strcpy(c.clsid,"{B9849E51-3495-11D3-883A-0004AC066F24}");
    strcpy(c.list,"C:\\WINDOWS\\TEMP\\ndh 1\\netcfg.lst");
    char line[NDH_COMMAND];
    size_t n=ndh_format("C:\\System\\Win32\\ndhelper.exe",&c,line,sizeof(line));assert(n);
    assert(strstr(line," notify a0a1a2a3a4a5a6a7a8a9aaabacadaeaf C:\\WINDOWS\\SYSTEM32\\PRONtObj.dll {B9849E51-3495-11D3-883A-0004AC066F24} \"C:\\WINDOWS\\TEMP\\ndh 1\\netcfg.lst\""));
    struct ndh_command back;
    assert(ndh_parse(line,&back)==NDH_OK && back.notify==1 && !back.removal && back.count==1 && !memcmp(back.token,c.token,NDH_TOKEN));
    assert(!strcmp(back.dll[0],c.dll[0]) && !strcmp(back.clsid,c.clsid) && !strcmp(back.list,c.list));
    c.notify=2;n=ndh_format("C:\\System\\Win32\\ndhelper.exe",&c,line,sizeof(line));assert(n && strstr(line," unnotify "));
    assert(ndh_parse(line,&back)==NDH_OK && back.notify==2 && back.removal);
    /* A bad CLSID, a missing list, an extra argument. */
    assert(ndh_parse("x notify a0a1a2a3a4a5a6a7a8a9aaabacadaeaf C:\\a.dll {B9849E51-3495-11D3-883A-0004AC066F2} C:\\l",&back)==NDH_BAD_ARGUMENT);
    assert(ndh_parse("x notify a0a1a2a3a4a5a6a7a8a9aaabacadaeaf C:\\a.dll {B9849E51-3495-11D3-883A-0004AC066F24}",&back)==NDH_BAD_ARGUMENT);
    assert(ndh_parse("x notify a0a1a2a3a4a5a6a7a8a9aaabacadaeaf C:\\a.dll {B9849E51-3495-11D3-883A-0004AC066F24} C:\\l C:\\m",&back)==NDH_BAD_COUNT);
    assert(ndh_parse("x notify a0a1 C:\\a.dll {B9849E51-3495-11D3-883A-0004AC066F24} C:\\l",&back)==NDH_BAD_TOKEN);
    /* Round 32: properties [adapter] and deinstall component. */
    c.notify=3;n=ndh_format("C:\\System\\Win32\\ndhelper.exe",&c,line,sizeof(line));assert(n && strstr(line," properties "));
    assert(ndh_parse(line,&back)==NDH_OK && back.notify==3 && !back.removal && !back.target[0]);
    strcpy(c.target,"{A0000000-0000-8000-8000-000000000001}");n=ndh_format("C:\\System\\Win32\\ndhelper.exe",&c,line,sizeof(line));
    assert(n && ndh_parse(line,&back)==NDH_OK && back.notify==3 && !strcmp(back.target,c.target));
    c.notify=4;n=ndh_format("C:\\System\\Win32\\ndhelper.exe",&c,line,sizeof(line));assert(n && strstr(line," deinstall "));
    assert(ndh_parse(line,&back)==NDH_OK && back.notify==4 && !back.removal && !strcmp(back.target,c.target));
    c.target[0]=0;assert(!ndh_format("C:\\System\\Win32\\ndhelper.exe",&c,line,sizeof(line)));         /* deinstall needs its component */
    c.notify=1;strcpy(c.target,"{A0000000-0000-8000-8000-000000000001}");
    assert(!ndh_format("C:\\System\\Win32\\ndhelper.exe",&c,line,sizeof(line)));                       /* notify takes none */
    assert(ndh_parse("x deinstall a0a1a2a3a4a5a6a7a8a9aaabacadaeaf C:\\a.dll {B9849E51-3495-11D3-883A-0004AC066F24} C:\\l",&back)==NDH_BAD_COUNT);
    assert(ndh_parse("x properties a0a1a2a3a4a5a6a7a8a9aaabacadaeaf C:\\a.dll {B9849E51-3495-11D3-883A-0004AC066F24} C:\\l x",&back)==NDH_BAD_ARGUMENT);
    checks++;
}
/* fx-ndis round 32 (agent I): RaisePropertyUi on another component creates
 * that component's own notify object (ops->create_for), as NetCfg creates
 * the object of whichever component the call names; the other components'
 * existing binding paths are no change of the session. */
static struct model other;
static unsigned created_for[NCX_COMPONENTS];
static int other_no_object;
static void *e_create_for(void *ctx,unsigned index)
{
    assert(index<NCX_COMPONENTS);created_for[index]++;
    if(other_no_object || index!=3) return 0;
    model_init(&other,ctx);other.propui=1;other.pages=2;other.refs=2;
    other.own_key="System\\CurrentControlSet\\Services\\ModelClient\\Parameters";return &other.control_vtbl;
}
static void other_protocol(struct ncx_component_desc *o)
{
    memset(o,0,sizeof(*o));o->cls=NCX_CLASS_NETCLIENT;strcpy(o->id,"ciuki_client");strcpy(o->display,"Client for Model Networks");
    strcpy(o->bind_name,"ModelClient");strcpy(o->param_key,"System\\CurrentControlSet\\Services\\ModelClient\\Parameters");
    strcpy(o->upper,"netbios");strcpy(o->lower,"ndis5");
    ncx_guid_parse("{33333333-4444-8555-8666-777777777777}",&o->instance);
}
static void other_components(void)
{
    struct env e;memset(&e,0,sizeof(e));current=&e;
    struct ncx_ops ops=ops_ui(&e);ops.create=e_create;ops.create_for=e_create_for;
    struct ncx_component_desc d[4];components(d);other_protocol(&d[3]);
    struct ncx_session *s=calloc(1,sizeof(*s));assert(s);
    struct model m;struct ncx_trace it;
    /* QUERY on the other component: its own object created, asked, released. */
    e.opened=0;assert(!ncx_session_init(s,&ops,d,4) && s->path_count==4);
    assert(s->paths[2].owner==3 && s->paths[2].notified && s->paths[3].owner==3 && s->paths[3].notified && !s->paths[0].notified);
    memset(created_for,0,sizeof(created_for));
    model_init(&m,&e);m.propui=1;m.raise_in_install=1;m.raise_other="CIUKI_CLIENT";
    assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&it)==NCX_S_OK && m.raised==NCX_S_OK);
    assert(created_for[3]==1 && !strcmp(other.log,"query ") && other.refs==1 && !other.initialized);
    model_done(&m);model_done(&other);checks++;
    /* SHOW on it: Initialize with that component (not component 0), its pages captioned with its own name, applied. */
    e.opened=0;assert(!ncx_session_init(s,&ops,d,4));memset(created_for,0,sizeof(created_for));
    model_init(&m,&e);m.propui=1;m.raise_in_install=2;m.raise_other="ciuki_client";e.sheet_result=1;e.sheets=0;
    assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&it)==NCX_S_OK && m.raised==NCX_S_OK);
    assert(created_for[3]==1 && !strcmp(other.log,"query init(0) context merge validate apply registry pnp "));
    assert(other.component==ncx_component(s,3) && !strcmp(e.caption,"Client for Model Networks") && e.sheet_pages==2 && e.sheets==1);
    /* Its ApplyRegistryChanges opened its own parameter key (the model asserts the client's), the last key opened. */
    int client_key=0;
    for(unsigned k=0;k<e.opened;k++) client_key+=!strcmp(e.keys[k],"System\\CurrentControlSet\\Services\\ModelClient\\Parameters");
    assert(client_key==1);
    model_done(&m);model_done(&other);checks++;
    /* Cancel on the other component's pages: S_FALSE, CancelProperties. */
    e.opened=0;assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);m.propui=1;m.raise_in_install=2;m.raise_other="ciuki_client";e.sheet_result=0;
    assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&it)==NCX_S_OK && m.raised==NCX_S_FALSE);
    assert(!strcmp(other.log,"query init(0) context merge cancelprops "));model_done(&m);model_done(&other);checks++;
    /* No object for it (no N line, or it could not be created), or no create_for at all: no property UI. */
    other_no_object=1;
    e.opened=0;assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);m.propui=1;m.raise_in_install=1;m.raise_other="ciuki_client";
    assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&it)==NCX_S_OK && m.raised==NCX_S_FALSE);model_done(&m);
    e.opened=0;assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);m.propui=1;m.raise_in_install=2;m.raise_other="ciuki_client";
    assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&it)==NCX_S_OK && m.raised==NCX_S_FALSE);model_done(&m);
    other_no_object=0;
    struct ncx_ops round31=ops;round31.create_for=0;
    e.opened=0;assert(!ncx_session_init(s,&round31,d,4));model_init(&m,&e);m.propui=1;m.raise_in_install=2;m.raise_other="ciuki_client";
    assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&it)==NCX_S_OK && m.raised==NCX_S_FALSE);model_done(&m);checks+=3;
    /* Component 0 through create_for(0) as through create. */
    e.opened=0;assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);m.propui=1;m.raise_in_install=2;e.sheet_result=1;memset(created_for,0,sizeof(created_for));
    assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&it)==NCX_S_OK && m.raised==NCX_S_FALSE && created_for[0]==1);
    model_done(&m);checks++;
    /* The other component's existing paths: not announced at install (only the new virtual adapter's path to it is a
     * change), not removed at the protocol's removal. */
    e.opened=0;assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);m.global=1;
    assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&it)==NCX_S_OK);
    assert(!strcmp(m.log,"init(1) install syspath syscomponent registry pnp ") && it.global_calls==3);model_done(&m);
    e.opened=0;assert(!ncx_session_init(s,&ops,d,4));model_init(&m,&e);m.global=1;
    assert(ncx_run_remove(s,&m.control_vtbl,&it)==NCX_S_OK);
    assert(!strcmp(m.log,"init(0) removing path-removed path-removed registry pnp ") && !it.global_calls);model_done(&m);checks+=2;
    /* EnumComponents(NetClient) finds it; its devnode and status are an adapter's only. */
    void *netcfg=ncx_netcfg(s),*en=0,*items[2]={0};uint32_t got=0;
    assert(((ncx_hresult (W32API *)(void *,const struct ncx_guid *,void **))VT(netcfg)[7])(netcfg,&ncx_class_guid[NCX_CLASS_NETCLIENT],&en)==NCX_S_OK);
    assert(((ncx_hresult (W32API *)(void *,uint32_t,void **,uint32_t *))VT(en)[3])(en,2,items,&got)==NCX_S_FALSE && got==1 && items[0]==ncx_component(s,3));
    RELEASE(items[0]);RELEASE(en);checks++;
    assert(e.allocs==e.frees && !s->live_enumerators);
    free(s);
}
/* fx-ndis round 32 (agent I): version 2 of the component list (N lines), version 1 still read. */
static void list_v2(void)
{
    struct ncx_component_desc d[4];components(d);other_protocol(&d[3]);
    static char text[NCX_LIST_MAX];size_t at=0;
    for(unsigned i=0;i<4;i++) { at=ncx_list_line(text,at,sizeof(text),'C',&d[i]);assert(at); }
    struct ncx_guid clsid;assert(ncx_guid_parse("{B9849E51-3495-11D3-883A-0004AC066F24}",&clsid));
    /* The writer refuses: no list yet, an empty or "-" or control-byte or too long path, an index past the bound. */
    assert(!ncx_list_notify_line(text,0,sizeof(text),3,&clsid,"C:\\x.dll"));
    assert(!ncx_list_notify_line(text,at,sizeof(text),3,&clsid,"") && !ncx_list_notify_line(text,at,sizeof(text),3,&clsid,"-"));
    assert(!ncx_list_notify_line(text,at,sizeof(text),3,&clsid,"C:\\a\tb.dll") && !ncx_list_notify_line(text,at,sizeof(text),NCX_COMPONENTS,&clsid,"C:\\x.dll"));
    char longer[NCX_PATH+1];memset(longer,'a',NCX_PATH);longer[NCX_PATH]=0;assert(!ncx_list_notify_line(text,at,sizeof(text),3,&clsid,longer));
    static char second[NCX_LIST_MAX];memcpy(second,text,at);
    longer[NCX_PATH-1]=0;size_t full=ncx_list_notify_line(second,at,sizeof(second),3,&clsid,longer);assert(full);
    at=ncx_list_notify_line(text,at,sizeof(text),3,&clsid,"C:\\Users\\Ann\\Temp\\ndh1 0\\c3\\Model Client.dll");assert(at);
    assert(!strncmp(text,"CiukiOS-NetCfg 2\n",17) && strstr(text,"\nN\t3\t{B9849E51-3495-11D3-883A-0004AC066F24}\tC:\\Users\\Ann\\Temp\\ndh1 0\\c3\\Model Client.dll\n"));
    struct ncx_list *l=calloc(1,sizeof(*l));assert(l);
    assert(!ncx_list_parse(text,at,l) && l->version==2 && l->count==4 && l->component[3].cls==NCX_CLASS_NETCLIENT);
    assert(l->notify[3].present && !l->notify[0].present && ncx_guid_equal(&l->notify[3].clsid,&clsid));
    assert(!strcmp(l->notify[3].dll,"C:\\Users\\Ann\\Temp\\ndh1 0\\c3\\Model Client.dll"));
    /* The longest path is read back whole. */
    assert(!ncx_list_parse(second,full,l) && strlen(l->notify[3].dll)==NCX_PATH-1);
    /* Refused: N in a version-1 list, an N line before its C line, twice, a bad index or CLSID, no DLL. */
    static char bad[NCX_LIST_MAX];
    size_t n=(size_t)snprintf(bad,sizeof(bad),"CiukiOS-NetCfg 1%s",text+16);assert(ncx_list_parse(bad,n,l)<0);
    n=(size_t)snprintf(bad,sizeof(bad),"%sN\t3\t{B9849E51-3495-11D3-883A-0004AC066F24}\tC:\\y.dll\n",text);assert(ncx_list_parse(bad,n,l)<0);
    const char *head="CiukiOS-NetCfg 2\nC\tnet\t{11111111-2222-8333-8444-555555555555}\tx\t-\t-\t-\t-\t-\t0\t-\n";
    static const char *const lines[]={"N\t1\t{B9849E51-3495-11D3-883A-0004AC066F24}\tC:\\y.dll\n","N\t00\t{B9849E51-3495-11D3-883A-0004AC066F24}\tC:\\y.dll\n",
        "N\tx\t{B9849E51-3495-11D3-883A-0004AC066F24}\tC:\\y.dll\n","N\t0\t{B9849E51-3495-11D3-883A-0004AC066F2}\tC:\\y.dll\n",
        "N\t0\t{B9849E51-3495-11D3-883A-0004AC066F24}\t-\n","N\t0\t{B9849E51-3495-11D3-883A-0004AC066F24}\n",
        "N\t0\t{B9849E51-3495-11D3-883A-0004AC066F24}\tC:\\y.dll\textra\n"};
    for(unsigned i=0;i<sizeof(lines)/sizeof(lines[0]);i++) { n=(size_t)snprintf(bad,sizeof(bad),"%s%s",head,lines[i]);assert(ncx_list_parse(bad,n,l)<0); }
    n=(size_t)snprintf(bad,sizeof(bad),"%sN\t0\t{B9849E51-3495-11D3-883A-0004AC066F24}\tC:\\y.dll\n",head);assert(!ncx_list_parse(bad,n,l) && l->notify[0].present);
    /* A version-1 list (round 31's writer) is read as before. */
    char v1[NCX_LIST_MAX];size_t v=0;
    for(unsigned i=0;i<3;i++) { v=ncx_list_line(v1,v,sizeof(v1),'C',&d[i]);assert(v); }
    v1[15]='1';assert(!ncx_list_parse(v1,v,l) && l->version==1 && l->count==3 && !l->notify[1].present);
    free(l);checks+=6;
}
/* fx-ndis round 33 (agent D, lead decision 5): RaisePropertyUi on another component names it as the owner of
 * the settings its object writes (ops->owner, the capture's W32R_CAPTURE_OWNER) from creation to release, then
 * the session's own component again; the Have Disk request and answer of SelectAndInstall. */
static unsigned owner_calls;static struct ncx_guid owner_seen[8];static int owner_none[8];
static void e_owner(void *ctx,const struct ncx_guid *g)
{ (void)ctx;assert(owner_calls<8);owner_none[owner_calls]=!g;if(g) owner_seen[owner_calls]=*g;owner_calls++; }
static void owner_and_disk(void)
{
    struct env e;memset(&e,0,sizeof(e));current=&e;
    struct ncx_ops ops=ops_ui(&e);ops.create=e_create;ops.create_for=e_create_for;ops.owner=e_owner;
    struct ncx_component_desc d[4];components(d);other_protocol(&d[3]);
    struct ncx_session *s=calloc(1,sizeof(*s));assert(s);struct model m;struct ncx_trace it;
    for(unsigned show=0;show<2;show++) {
        e.opened=0;assert(!ncx_session_init(s,&ops,d,4));owner_calls=0;
        model_init(&m,&e);m.propui=1;m.raise_in_install=show?2:1;m.raise_other="ciuki_client";e.sheet_result=1;
        assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&it)==NCX_S_OK && m.raised==NCX_S_OK);
        assert(owner_calls==2 && !owner_none[0] && ncx_guid_equal(&owner_seen[0],&d[3].instance) && owner_none[1]);
        model_done(&m);model_done(&other);checks++;
    }
    /* No object for it: still bracketed; the component's own pages: no owner change. */
    other_no_object=1;e.opened=0;assert(!ncx_session_init(s,&ops,d,4));owner_calls=0;
    model_init(&m,&e);m.propui=1;m.raise_in_install=2;m.raise_other="ciuki_client";
    assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&it)==NCX_S_OK && m.raised==NCX_S_FALSE);
    assert(owner_calls==2 && owner_none[1]);model_done(&m);other_no_object=0;
    e.opened=0;assert(!ncx_session_init(s,&ops,d,4));owner_calls=0;
    model_init(&m,&e);m.propui=1;m.raise_in_install=2;e.sheet_result=1;
    assert(ncx_run_install(s,&m.control_vtbl,NCX_NSF_POSTSYSINSTALL,&it)==NCX_S_OK && !owner_calls);model_done(&m);
    free(s);checks+=2;
    /* Have Disk: the request names the class; the answer adds the chosen component's I lines, or cancels. */
    char req[64];size_t n=ncx_havedisk_request(req,sizeof(req),NCX_CLASS_NETTRANS);unsigned cls=9;
    assert(n && !strcmp(req,"CiukiOS-HaveDisk 1\nnettrans\n") && !ncx_havedisk_request_parse(req,n,&cls) && cls==NCX_CLASS_NETTRANS);
    assert(ncx_havedisk_request_parse(req,n-1,&cls)<0 && !ncx_havedisk_request(req,8,NCX_CLASS_NET) && !ncx_havedisk_request(req,sizeof(req),NCX_CLASSES));
    assert(ncx_havedisk_request_parse("CiukiOS-HaveDisk 1\nprinter\n",27,&cls)<0);
    static char ans[NCX_LIST_MAX];struct ncx_list *l=calloc(1,sizeof(*l));assert(l);
    struct ncx_component_desc chosen=d[3];chosen.cls=NCX_CLASS_NETTRANS;strcpy(chosen.id,"disk_proto");strcpy(chosen.display,"Protocol From Disk");
    size_t at=ncx_havedisk_answer_begin(ans,sizeof(ans));assert(at);
    size_t partial=ncx_list_line(ans,at,sizeof(ans),'I',&chosen);assert(partial);
    unsigned first=99;l->slots=2;
    assert(ncx_havedisk_answer_parse(ans,partial,NCX_CLASS_NETTRANS,l,&first)==-2 && l->slots==2);   /* no END yet */
    at=ncx_havedisk_answer_end(ans,partial,sizeof(ans),0);assert(at);
    assert(ncx_havedisk_answer_parse(ans,at,NCX_CLASS_NET,l,&first)==-1 && l->slots==2);              /* another class */
    assert(ncx_havedisk_answer_parse(ans,at,NCX_CLASS_NETTRANS,l,&first)==1 && first==2 && l->slots==3 &&
           !strcmp(l->slot[2].id,"disk_proto") && !l->used[2] && ncx_list_take(l,NCX_CLASS_NETTRANS,"DISK_PROTO")==2);
    at=ncx_havedisk_answer_begin(ans,sizeof(ans));at=ncx_havedisk_answer_end(ans,at,sizeof(ans),1);
    assert(!strcmp(ans,"CiukiOS-HaveDisk 1\nCANCEL\nEND\n") && !ncx_havedisk_answer_parse(ans,at,NCX_CLASS_NETTRANS,l,&first) && l->slots==3);
    static const char *const bad[]={"CiukiOS-HaveDisk 1\nEND\n","CiukiOS-HaveDisk 2\nCANCEL\nEND\n","CiukiOS-HaveDisk 1\nCANCEL\nCANCEL\nEND\n",
                                    "CiukiOS-HaveDisk 1\nEND\nCANCEL\n","CiukiOS-HaveDisk 1\nC\tnettrans\nEND\n"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) assert(ncx_havedisk_answer_parse(bad[i],strlen(bad[i]),NCX_CLASS_NETTRANS,l,&first)==-1 && l->slots==3);
    free(l);checks+=4;
}
int main(void)
{
    guids();install_run();failures();removal();objects();list();command_line();
    printf("PASS fx-ndis round 31 netcfg notify object (%u checks)\n",checks);
    properties();select_and_remove();
    printf("PASS fx-ndis round 32 property UI, SelectAndInstall and component removal (%u checks)\n",checks);
    other_components();list_v2();
    printf("PASS fx-ndis round 32 RaisePropertyUi on another component's notify object, component list v2 (%u checks)\n",checks);
    owner_and_disk();
    printf("PASS fx-ndis round 33 settings owner around another component's notify object, Have Disk request and answer (%u checks)\n",checks);
    return 0;
}
