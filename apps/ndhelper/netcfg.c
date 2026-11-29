/* fx-ndis round 31 (lead decision 3): the network configuration subsystem
 * for a notify object (netcfg.h). Freestanding.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "netcfg.h"
/* devguid.h: GUID_DEVCLASS_NET, NETTRANS, NETCLIENT, NETSERVICE. */
const struct ncx_guid ncx_class_guid[NCX_CLASSES]={
    {0x4d36e972,0xe325,0x11ce,{0xbf,0xc1,0x08,0x00,0x2b,0xe1,0x03,0x18}},
    {0x4d36e975,0xe325,0x11ce,{0xbf,0xc1,0x08,0x00,0x2b,0xe1,0x03,0x18}},
    {0x4d36e973,0xe325,0x11ce,{0xbf,0xc1,0x08,0x00,0x2b,0xe1,0x03,0x18}},
    {0x4d36e974,0xe325,0x11ce,{0xbf,0xc1,0x08,0x00,0x2b,0xe1,0x03,0x18}},
};
#define NCFG(x) {0xc0e8ae00u+(x),0x306e,0x11d1,{0xaa,0xcf,0x00,0x80,0x5f,0xc1,0x27,0x0e}}
#define NOTIFY(x) {0x932238d0u+(x),0xbea1,0x11d0,{0x92,0x98,0x00,0xc0,0x4f,0xc9,0x9d,0xcf}}
const struct ncx_guid NCX_IID_IUnknown={0x00000000,0,0,{0xc0,0,0,0,0,0,0,0x46}};
const struct ncx_guid NCX_IID_IClassFactory={0x00000001,0,0,{0xc0,0,0,0,0,0,0,0x46}};
const struct ncx_guid NCX_IID_IEnumNetCfgBindingInterface=NCFG(0x90);
const struct ncx_guid NCX_IID_IEnumNetCfgBindingPath=NCFG(0x91);
const struct ncx_guid NCX_IID_IEnumNetCfgComponent=NCFG(0x92);
const struct ncx_guid NCX_IID_INetCfg=NCFG(0x93);
const struct ncx_guid NCX_IID_INetCfgBindingInterface=NCFG(0x94);
const struct ncx_guid NCX_IID_INetCfgBindingPath=NCFG(0x96);
const struct ncx_guid NCX_IID_INetCfgClass=NCFG(0x97);
const struct ncx_guid NCX_IID_INetCfgComponent=NCFG(0x99);
const struct ncx_guid NCX_IID_INetCfgClassSetup=NCFG(0x9d);
const struct ncx_guid NCX_IID_INetCfgComponentBindings=NCFG(0x9e);
const struct ncx_guid NCX_IID_INetCfgLock=NCFG(0x9f);
const struct ncx_guid NCX_IID_INetCfgPnpReconfigCallback={0x8d84bd35,0xe227,0x11d2,{0xb7,0x00,0x00,0xa0,0xc9,0x8a,0x6a,0x85}};
const struct ncx_guid NCX_IID_INetCfgComponentControl=NOTIFY(0x0f);
const struct ncx_guid NCX_IID_INetCfgComponentPropertyUi=NOTIFY(0x10);
const struct ncx_guid NCX_IID_INetCfgComponentNotifyBinding=NOTIFY(0x11);
const struct ncx_guid NCX_IID_INetCfgComponentNotifyGlobal=NOTIFY(0x12);
const struct ncx_guid NCX_IID_INetCfgComponentSetup=NOTIFY(0x13);

static size_t length(const char *s) { size_t n=0;while(s[n]) n++;return n; }
static void zero(void *p,size_t n) { for(size_t i=0;i<n;i++) ((volatile unsigned char *)p)[i]=0; }
static void copy_bytes(void *to,const void *from,size_t n) { for(size_t i=0;i<n;i++) ((unsigned char *)to)[i]=((const unsigned char *)from)[i]; }
static void copy_text(char *to,const char *from,size_t cap)
{ size_t i=0;for(;from[i] && i+1<cap;i++) to[i]=from[i];to[i]=0; }
static unsigned char lower(unsigned char c) { return c>='A' && c<='Z'?(unsigned char)(c+32):c; }
static int same_text(const char *a,const char *b)
{ size_t i=0;for(;a[i] && b[i];i++) if(lower((unsigned char)a[i])!=lower((unsigned char)b[i])) return 0;return !a[i] && !b[i]; }
int ncx_guid_equal(const struct ncx_guid *a,const struct ncx_guid *b)
{
    const unsigned char *x=(const unsigned char *)a,*y=(const unsigned char *)b;
    for(size_t i=0;i<sizeof(*a);i++) if(x[i]!=y[i]) return 0;
    return 1;
}
static int hex_digit(char c) { return c>='0' && c<='9'?c-'0':c>='a' && c<='f'?c-'a'+10:c>='A' && c<='F'?c-'A'+10:-1; }
int ncx_guid_parse(const char *t,struct ncx_guid *out)
{
    static const unsigned char at[16]={1,3,5,7,10,12,15,17,20,22,25,27,29,31,33,35};
    if(!t || !out || length(t)!=38 || t[0]!='{' || t[9]!='-' || t[14]!='-' || t[19]!='-' || t[24]!='-' || t[37]!='}') return 0;
    unsigned char b[16];
    for(unsigned i=0;i<16;i++) {
        int h=hex_digit(t[at[i]]),l=hex_digit(t[at[i]+1]);if(h<0 || l<0) return 0;
        b[i]=(unsigned char)(h*16+l);
    }
    out->data1=(uint32_t)b[0]<<24|(uint32_t)b[1]<<16|(uint32_t)b[2]<<8|b[3];
    out->data2=(uint16_t)(b[4]<<8|b[5]);out->data3=(uint16_t)(b[6]<<8|b[7]);
    copy_bytes(out->data4,b+8,8);
    return 1;
}
void ncx_guid_format(const struct ncx_guid *g,char out[39])
{
    static const char hex[]="0123456789ABCDEF";
    unsigned char b[16];
    b[0]=(unsigned char)(g->data1>>24);b[1]=(unsigned char)(g->data1>>16);b[2]=(unsigned char)(g->data1>>8);b[3]=(unsigned char)g->data1;
    b[4]=(unsigned char)(g->data2>>8);b[5]=(unsigned char)g->data2;b[6]=(unsigned char)(g->data3>>8);b[7]=(unsigned char)g->data3;
    copy_bytes(b+8,g->data4,8);
    char *p=out;*p++='{';
    for(unsigned i=0;i<16;i++) { if(i==4 || i==6 || i==8 || i==10) *p++='-';*p++=hex[b[i]>>4];*p++=hex[b[i]&15]; }
    *p++='}';*p=0;
}

/* One comma-separated range against another (NetCfg's binding rule, as
 * package.c ndp_ranges_bind): any shared name binds, except "noupper" and
 * "nolower", which never bind. */
static int range_next(const char **at,const char **name,size_t *n)
{
    const char *s=*at;
    while(*s==' ' || *s=='\t' || *s==',') s++;
    if(!*s) return 0;
    const char *e=s;while(*e && *e!=',') e++;
    const char *t=e;while(t>s && (t[-1]==' ' || t[-1]=='\t')) t--;
    *name=s;*n=(size_t)(t-s);*at=e;return 1;
}
static int same_n(const char *a,size_t an,const char *b,size_t bn)
{ if(an!=bn) return 0;for(size_t i=0;i<an;i++) if(lower((unsigned char)a[i])!=lower((unsigned char)b[i])) return 0;return 1; }
static int ranges_bind(const char *lower_range,const char *upper_range,char *name,size_t cap)
{
    const char *a=lower_range,*x;size_t xn;
    while(range_next(&a,&x,&xn)) {
        if(same_n(x,xn,"noupper",7) || same_n(x,xn,"nolower",7)) continue;
        const char *b=upper_range,*y;size_t yn;
        while(range_next(&b,&y,&yn)) if(same_n(x,xn,y,yn)) {
            if(name) { size_t n=xn<cap-1?xn:cap-1;copy_bytes(name,x,n);name[n]=0; }
            return 1;
        }
    }
    return 0;
}
static int in_range(const char *range,const char *want)
{
    const char *a=range,*x;size_t xn;
    while(range_next(&a,&x,&xn)) if(same_n(x,xn,want,length(want))) return 1;
    return 0;
}

/* --- object plumbing -------------------------------------------------- */
#define OBJ(p) ((struct ncx_object *)(p))
static uint32_t W32API add_ref(void *self) { return ++OBJ(self)->refs; }
/* Embedded objects live as long as the session; their count is kept. */
static uint32_t W32API release(void *self) { struct ncx_object *o=OBJ(self);return o->refs?--o->refs:0; }
static ncx_hresult give(void *object,void **out) { if(!out) return NCX_E_POINTER;*out=object;add_ref(object);return NCX_S_OK; }
static ncx_hresult wide_copy(struct ncx_session *s,const char *text,ncx_wchar **out)
{
    if(!out) return NCX_E_POINTER;
    *out=0;
    unsigned n=(unsigned)length(text)+1;
    ncx_wchar *w=s->ops.alloc(s->ops.ctx,n*sizeof(ncx_wchar));
    if(!w) return NCX_E_OUTOFMEMORY;
    if(!s->ops.widen(s->ops.ctx,text,w,n)) { s->ops.free(s->ops.ctx,w);return NCX_E_FAIL; }
    *out=w;return NCX_S_OK;
}
static int narrow_copy(struct ncx_session *s,const ncx_wchar *w,char *out,unsigned cap)
{ return w && s->ops.narrow(s->ops.ctx,w,out,cap)>0; }
static unsigned flag_of_class(unsigned cls)
{ static const unsigned f[NCX_CLASSES]={NCX_NCN_NET,NCX_NCN_NETTRANS,NCX_NCN_NETCLIENT,NCX_NCN_NETSERVICE};return f[cls]; }
static int class_index(const struct ncx_guid *g)
{ for(unsigned i=0;g && i<NCX_CLASSES;i++) if(ncx_guid_equal(g,&ncx_class_guid[i])) return (int)i;return -1; }
/* The component behind an INetCfgComponent pointer of this session. */
static int component_index(struct ncx_session *s,void *p)
{
    for(unsigned i=0;p && i<s->count;i++) if(p==&s->component[i] && !s->removed[i]) return (int)i;
    return -1;
}

/* --- enumerators ------------------------------------------------------- */
enum { ENUM_COMPONENT=1, ENUM_PATH, ENUM_INTERFACE };
struct enumerator { struct ncx_object base;unsigned kind,count,at;unsigned item[NCX_PATHS]; };
static const void *enum_vtbl(unsigned kind);
static struct enumerator *enum_new(struct ncx_session *s,unsigned kind)
{
    struct enumerator *e=s->ops.alloc(s->ops.ctx,sizeof(*e));
    if(!e) return 0;
    zero(e,sizeof(*e));e->base.vtbl=enum_vtbl(kind);e->base.session=s;e->base.refs=1;e->kind=kind;s->live_enumerators++;
    return e;
}
static uint32_t W32API enum_release(void *self)
{
    struct enumerator *e=self;
    if(--e->base.refs) return e->base.refs;
    struct ncx_session *s=e->base.session;s->live_enumerators--;s->ops.free(s->ops.ctx,e);return 0;
}
static void *enum_item(struct enumerator *e,unsigned i)
{
    struct ncx_session *s=e->base.session;
    return e->kind==ENUM_COMPONENT?(void *)&s->component[i]:e->kind==ENUM_PATH?(void *)&s->path[i]:(void *)&s->binding_interface[i];
}
static ncx_hresult W32API enum_qi(void *self,const struct ncx_guid *iid,void **out)
{
    struct enumerator *e=self;
    const struct ncx_guid *own=e->kind==ENUM_COMPONENT?&NCX_IID_IEnumNetCfgComponent:e->kind==ENUM_PATH?&NCX_IID_IEnumNetCfgBindingPath:
                               &NCX_IID_IEnumNetCfgBindingInterface;
    if(!out) return NCX_E_POINTER;
    *out=0;
    if(!iid || (!ncx_guid_equal(iid,own) && !ncx_guid_equal(iid,&NCX_IID_IUnknown))) return NCX_E_NOINTERFACE;
    *out=self;e->base.refs++;return NCX_S_OK;
}
static ncx_hresult W32API enum_next(void *self,uint32_t celt,void **items,uint32_t *fetched)
{
    struct enumerator *e=self;uint32_t got=0;
    if(!items || (celt>1 && !fetched)) return NCX_E_POINTER;
    while(got<celt && e->at<e->count) { items[got]=enum_item(e,e->item[e->at++]);add_ref(items[got]);got++; }
    if(fetched) *fetched=got;
    return got==celt?NCX_S_OK:NCX_S_FALSE;
}
static ncx_hresult W32API enum_skip(void *self,uint32_t celt)
{
    struct enumerator *e=self;
    uint32_t left=e->count-e->at;
    if(celt>left) { e->at=e->count;return NCX_S_FALSE; }
    e->at+=celt;return NCX_S_OK;
}
static ncx_hresult W32API enum_reset(void *self) { ((struct enumerator *)self)->at=0;return NCX_S_OK; }
static ncx_hresult W32API enum_clone(void *self,void **out)
{
    struct enumerator *e=self;
    if(!out) return NCX_E_POINTER;
    struct enumerator *c=enum_new(e->base.session,e->kind);
    *out=c;if(!c) return NCX_E_OUTOFMEMORY;
    c->count=e->count;c->at=e->at;copy_bytes(c->item,e->item,sizeof(c->item));return NCX_S_OK;
}
struct enum_vtable {
    ncx_hresult (W32API *qi)(void *,const struct ncx_guid *,void **);uint32_t (W32API *add_ref)(void *);uint32_t (W32API *release)(void *);
    ncx_hresult (W32API *next)(void *,uint32_t,void **,uint32_t *);ncx_hresult (W32API *skip)(void *,uint32_t);
    ncx_hresult (W32API *reset)(void *);ncx_hresult (W32API *clone)(void *,void **);
};
static const struct enum_vtable enum_table={enum_qi,add_ref,enum_release,enum_next,enum_skip,enum_reset,enum_clone};
static const void *enum_vtbl(unsigned kind) { (void)kind;return &enum_table; }
static ncx_hresult components_of(struct ncx_session *s,int cls,void **out)
{
    if(!out) return NCX_E_POINTER;
    struct enumerator *e=enum_new(s,ENUM_COMPONENT);
    *out=e;if(!e) return NCX_E_OUTOFMEMORY;
    for(unsigned i=0;i<s->count;i++) if(!s->removed[i] && (cls<0 || s->desc[i].cls==(unsigned)cls)) e->item[e->count++]=i;
    return NCX_S_OK;
}

/* --- binding paths ----------------------------------------------------- */
/* Every path between two live components that bind, not yet known. */
static void paths_add(struct ncx_session *s)
{
    for(unsigned u=0;u<s->count;u++) for(unsigned l=0;l<s->count;l++) {
        if(u==l || s->removed[u] || s->removed[l]) continue;
        char name[NCX_TEXT];
        if(!s->desc[u].lower[0] || !s->desc[l].upper[0] || !ranges_bind(s->desc[u].lower,s->desc[l].upper,name,sizeof(name))) continue;
        unsigned k=0;
        while(k<s->path_count && !(s->paths[k].owner==u && s->paths[k].lower==l)) k++;
        if(k<s->path_count || s->path_count>=NCX_PATHS) continue;
        s->paths[k].owner=u;s->paths[k].lower=l;s->paths[k].enabled=1;s->paths[k].notified=0;
        copy_text(s->paths[k].interface_name,name,sizeof(s->paths[k].interface_name));
        s->path_count++;
    }
}
static int path_index(struct ncx_session *s,void *p)
{ for(unsigned i=0;p && i<s->path_count;i++) if(p==&s->path[i]) return (int)i;return -1; }
static ncx_hresult W32API path_qi(void *self,const struct ncx_guid *iid,void **out)
{
    if(!out) return NCX_E_POINTER;
    *out=0;
    if(!iid || (!ncx_guid_equal(iid,&NCX_IID_INetCfgBindingPath) && !ncx_guid_equal(iid,&NCX_IID_IUnknown))) return NCX_E_NOINTERFACE;
    return give(self,out);
}
static ncx_hresult W32API path_same(void *self,void *other) { return self==other?NCX_S_OK:NCX_S_FALSE; }
/* Every path here has depth 1: none is a proper sub-path of another. */
static ncx_hresult W32API path_sub(void *self,void *other) { (void)self;(void)other;return NCX_S_FALSE; }
static ncx_hresult W32API path_is_enabled(void *self)
{ struct ncx_object *o=self;return o->session->paths[o->index].enabled?NCX_S_OK:NCX_S_FALSE; }
static ncx_hresult W32API path_enable(void *self,int32_t enable)
{ struct ncx_object *o=self;o->session->paths[o->index].enabled=enable?1:0;return NCX_S_OK; }
/* "<owner bind name>-><lower bind name>". */
static ncx_hresult W32API path_token(void *self,ncx_wchar **out)
{
    struct ncx_object *o=self;struct ncx_session *s=o->session;char text[2*NCX_TEXT+3];
    const char *a=s->desc[s->paths[o->index].owner].bind_name,*b=s->desc[s->paths[o->index].lower].bind_name;
    size_t n=length(a);copy_bytes(text,a,n);text[n]='-';text[n+1]='>';copy_text(text+n+2,b,NCX_TEXT);
    return wide_copy(s,text,out);
}
static ncx_hresult W32API path_owner(void *self,void **out)
{ struct ncx_object *o=self;return give(&o->session->component[o->session->paths[o->index].owner],out); }
static ncx_hresult W32API path_depth(void *self,uint32_t *out) { (void)self;if(!out) return NCX_E_POINTER;*out=1;return NCX_S_OK; }
static ncx_hresult W32API path_interfaces(void *self,void **out)
{
    struct ncx_object *o=self;
    if(!out) return NCX_E_POINTER;
    struct enumerator *e=enum_new(o->session,ENUM_INTERFACE);
    *out=e;if(!e) return NCX_E_OUTOFMEMORY;
    e->item[e->count++]=o->index;return NCX_S_OK;
}
static const struct {
    ncx_hresult (W32API *qi)(void *,const struct ncx_guid *,void **);uint32_t (W32API *add_ref)(void *);uint32_t (W32API *release)(void *);
    ncx_hresult (W32API *same)(void *,void *);ncx_hresult (W32API *sub)(void *,void *);ncx_hresult (W32API *is_enabled)(void *);
    ncx_hresult (W32API *enable)(void *,int32_t);ncx_hresult (W32API *token)(void *,ncx_wchar **);ncx_hresult (W32API *owner)(void *,void **);
    ncx_hresult (W32API *depth)(void *,uint32_t *);ncx_hresult (W32API *interfaces)(void *,void **);
} path_table={path_qi,add_ref,release,path_same,path_sub,path_is_enabled,path_enable,path_token,path_owner,path_depth,path_interfaces};
static ncx_hresult W32API interface_qi(void *self,const struct ncx_guid *iid,void **out)
{
    if(!out) return NCX_E_POINTER;
    *out=0;
    if(!iid || (!ncx_guid_equal(iid,&NCX_IID_INetCfgBindingInterface) && !ncx_guid_equal(iid,&NCX_IID_IUnknown))) return NCX_E_NOINTERFACE;
    return give(self,out);
}
static ncx_hresult W32API interface_name(void *self,ncx_wchar **out)
{ struct ncx_object *o=self;return wide_copy(o->session,o->session->paths[o->index].interface_name,out); }
static ncx_hresult W32API interface_upper(void *self,void **out)
{ struct ncx_object *o=self;return give(&o->session->component[o->session->paths[o->index].owner],out); }
static ncx_hresult W32API interface_lower(void *self,void **out)
{ struct ncx_object *o=self;return give(&o->session->component[o->session->paths[o->index].lower],out); }
static const struct {
    ncx_hresult (W32API *qi)(void *,const struct ncx_guid *,void **);uint32_t (W32API *add_ref)(void *);uint32_t (W32API *release)(void *);
    ncx_hresult (W32API *name)(void *,ncx_wchar **);ncx_hresult (W32API *upper)(void *,void **);ncx_hresult (W32API *lower)(void *,void **);
} interface_table={interface_qi,add_ref,release,interface_name,interface_upper,interface_lower};

/* --- INetCfgComponent and INetCfgComponentBindings ---------------------- */
static ncx_hresult W32API component_qi(void *self,const struct ncx_guid *iid,void **out)
{
    struct ncx_object *o=self;
    if(!out) return NCX_E_POINTER;
    *out=0;
    if(iid && (ncx_guid_equal(iid,&NCX_IID_INetCfgComponent) || ncx_guid_equal(iid,&NCX_IID_IUnknown))) return give(self,out);
    if(iid && ncx_guid_equal(iid,&NCX_IID_INetCfgComponentBindings)) return give(&o->session->bindings[o->index],out);
    return NCX_E_NOINTERFACE;
}
#define DESC(self) (&OBJ(self)->session->desc[OBJ(self)->index])
static ncx_hresult W32API component_display(void *self,ncx_wchar **out) { return wide_copy(OBJ(self)->session,DESC(self)->display,out); }
static ncx_hresult W32API component_set_display(void *self,const ncx_wchar *text)
{
    char name[NCX_TEXT];
    if(!text) return NCX_E_POINTER;
    if(!narrow_copy(OBJ(self)->session,text,name,sizeof(name))) return NCX_E_INVALIDARG;
    copy_text(DESC(self)->display,name,NCX_TEXT);return NCX_S_OK;
}
static ncx_hresult W32API component_help(void *self,ncx_wchar **out) { return wide_copy(OBJ(self)->session,DESC(self)->help,out); }
static ncx_hresult W32API component_id(void *self,ncx_wchar **out) { return wide_copy(OBJ(self)->session,DESC(self)->id,out); }
static ncx_hresult W32API component_characteristics(void *self,uint32_t *out)
{ if(!out) return NCX_E_POINTER;*out=DESC(self)->characteristics;return NCX_S_OK; }
static ncx_hresult W32API component_instance(void *self,struct ncx_guid *out)
{ if(!out) return NCX_E_POINTER;*out=DESC(self)->instance;return NCX_S_OK; }
/* Only adapters have a devnode (and a device status). */
static ncx_hresult W32API component_devnode(void *self,ncx_wchar **out)
{
    if(!out) return NCX_E_POINTER;
    *out=0;
    if(DESC(self)->cls!=NCX_CLASS_NET || !DESC(self)->devnode[0]) return NCX_E_UNEXPECTED;
    return wide_copy(OBJ(self)->session,DESC(self)->devnode,out);
}
static ncx_hresult W32API component_class(void *self,struct ncx_guid *out)
{ if(!out) return NCX_E_POINTER;*out=ncx_class_guid[DESC(self)->cls];return NCX_S_OK; }
static ncx_hresult W32API component_bind_name(void *self,ncx_wchar **out) { return wide_copy(OBJ(self)->session,DESC(self)->bind_name,out); }
static ncx_hresult W32API component_status(void *self,uint32_t *out)
{
    if(!out) return NCX_E_POINTER;
    if(DESC(self)->cls!=NCX_CLASS_NET) return NCX_E_UNEXPECTED;
    *out=0;return NCX_S_OK;                       /* CM_PROB none: a present, started devnode */
}
static ncx_hresult W32API component_param_key(void *self,void **out)
{
    if(!out) return NCX_E_POINTER;
    *out=0;
    struct ncx_session *s=OBJ(self)->session;
    if(!DESC(self)->param_key[0]) return NCX_E_FAIL;
    return s->ops.open_key(s->ops.ctx,DESC(self)->param_key,out)?NCX_E_FAIL:NCX_S_OK;
}
/* The component's own property pages are the notify object's
 * INetCfgComponentPropertyUi, shown by the Network control panel; asked
 * from inside a notify object, there is no UI to raise (S_FALSE). */
static ncx_hresult W32API component_property_ui(void *self,void *window,uint32_t flags,void *context)
{ (void)self;(void)window;(void)flags;(void)context;return NCX_S_FALSE; }
static const struct {
    ncx_hresult (W32API *qi)(void *,const struct ncx_guid *,void **);uint32_t (W32API *add_ref)(void *);uint32_t (W32API *release)(void *);
    ncx_hresult (W32API *display)(void *,ncx_wchar **);ncx_hresult (W32API *set_display)(void *,const ncx_wchar *);
    ncx_hresult (W32API *help)(void *,ncx_wchar **);ncx_hresult (W32API *id)(void *,ncx_wchar **);
    ncx_hresult (W32API *characteristics)(void *,uint32_t *);ncx_hresult (W32API *instance)(void *,struct ncx_guid *);
    ncx_hresult (W32API *devnode)(void *,ncx_wchar **);ncx_hresult (W32API *cls)(void *,struct ncx_guid *);
    ncx_hresult (W32API *bind_name)(void *,ncx_wchar **);ncx_hresult (W32API *status)(void *,uint32_t *);
    ncx_hresult (W32API *param_key)(void *,void **);ncx_hresult (W32API *property_ui)(void *,void *,uint32_t,void *);
} component_table={component_qi,add_ref,release,component_display,component_set_display,component_help,component_id,
                   component_characteristics,component_instance,component_devnode,component_class,component_bind_name,
                   component_status,component_param_key,component_property_ui};
static int find_path(struct ncx_session *s,unsigned owner,unsigned lower)
{
    for(unsigned k=0;k<s->path_count;k++) if(s->paths[k].owner==owner && s->paths[k].lower==lower) return (int)k;
    return -1;
}
static ncx_hresult W32API bindings_qi(void *self,const struct ncx_guid *iid,void **out)
{
    struct ncx_object *o=self;
    if(!out) return NCX_E_POINTER;
    *out=0;
    if(iid && ncx_guid_equal(iid,&NCX_IID_INetCfgComponentBindings)) return give(self,out);
    if(iid && (ncx_guid_equal(iid,&NCX_IID_INetCfgComponent) || ncx_guid_equal(iid,&NCX_IID_IUnknown)))
        return give(&o->session->component[o->index],out);
    return NCX_E_NOINTERFACE;
}
static ncx_hresult bind_set(void *self,void *item,int enable)
{
    struct ncx_object *o=self;int l=component_index(o->session,item);
    if(l<0) return NCX_E_INVALIDARG;
    int k=find_path(o->session,o->index,(unsigned)l);
    if(k<0) return NCX_E_INVALIDARG;
    o->session->paths[k].enabled=(uint8_t)enable;return NCX_S_OK;
}
static ncx_hresult W32API bindings_bind(void *self,void *item) { return bind_set(self,item,1); }
static ncx_hresult W32API bindings_unbind(void *self,void *item) { return bind_set(self,item,0); }
static ncx_hresult W32API bindings_supports(void *self,uint32_t flags,const ncx_wchar *name)
{
    struct ncx_object *o=self;char want[NCX_TEXT];
    if(!name) return NCX_E_POINTER;
    if(!narrow_copy(o->session,name,want,sizeof(want)) || !(flags&(NCX_NCF_LOWER|NCX_NCF_UPPER))) return NCX_E_INVALIDARG;
    const struct ncx_component_desc *d=&o->session->desc[o->index];
    if(((flags&NCX_NCF_LOWER) && in_range(d->lower,want)) || ((flags&NCX_NCF_UPPER) && in_range(d->upper,want))) return NCX_S_OK;
    return NCX_S_FALSE;
}
static ncx_hresult W32API bindings_is_bound(void *self,void *item)
{
    struct ncx_object *o=self;int l=component_index(o->session,item);
    if(l<0) return NCX_E_INVALIDARG;
    int k=find_path(o->session,o->index,(unsigned)l);
    return k>=0 && o->session->paths[k].enabled?NCX_S_OK:NCX_S_FALSE;
}
static ncx_hresult W32API bindings_is_bindable(void *self,void *item)
{
    struct ncx_object *o=self;int l=component_index(o->session,item);
    if(l<0) return NCX_E_INVALIDARG;
    return find_path(o->session,o->index,(unsigned)l)>=0?NCX_S_OK:NCX_S_FALSE;
}
static ncx_hresult W32API bindings_paths(void *self,uint32_t flags,void **out)
{
    struct ncx_object *o=self;struct ncx_session *s=o->session;
    if(!out) return NCX_E_POINTER;
    *out=0;
    if(flags!=NCX_EBP_ABOVE && flags!=NCX_EBP_BELOW) return NCX_E_INVALIDARG;
    struct enumerator *e=enum_new(s,ENUM_PATH);
    if(!e) return NCX_E_OUTOFMEMORY;
    for(unsigned k=0;k<s->path_count;k++)
        if(!s->removed[s->paths[k].owner] && !s->removed[s->paths[k].lower] &&
           (flags==NCX_EBP_BELOW?s->paths[k].owner:s->paths[k].lower)==o->index) e->item[e->count++]=k;
    *out=e;return NCX_S_OK;
}
/* The order of two paths of this component (both below it): the binding
 * order Windows keeps in the component's Linkage\Bind value. */
static ncx_hresult move_path(void *self,void *source,void *destination,int after)
{
    struct ncx_object *o=self;struct ncx_session *s=o->session;
    int a=path_index(s,source),b=destination?path_index(s,destination):-1;
    if(a<0 || (destination && b<0) || s->paths[a].owner!=o->index || (b>=0 && s->paths[b].owner!=o->index)) return NCX_E_INVALIDARG;
    /* Paths keep their objects (index); the order is the list order of the
     * owner's paths, rebuilt by moving the record and renumbering. */
    unsigned order[NCX_PATHS],n=0;
    for(unsigned k=0;k<s->path_count;k++) if(s->paths[k].owner==o->index && (int)k!=a) order[n++]=k;
    unsigned at=0;
    if(b<0) at=after?n:0;
    else { while(order[at]!=(unsigned)b) at++;if(after) at++; }
    for(unsigned k=n;k>at;k--) order[k]=order[k-1];
    order[at]=(unsigned)a;n++;
    /* Store the order as consecutive notified flags' neighbours: swap the
     * records into the owner's slots in that order. */
    unsigned slots[NCX_PATHS],m=0;
    for(unsigned k=0;k<s->path_count;k++) if(s->paths[k].owner==o->index) slots[m++]=k;
    const size_t record=sizeof(s->paths[0]);
    unsigned char *saved=s->ops.alloc(s->ops.ctx,n*record);   /* the records in their new order */
    if(!saved) return NCX_E_OUTOFMEMORY;
    for(unsigned k=0;k<n;k++) copy_bytes(saved+k*record,&s->paths[order[k]],record);
    for(unsigned k=0;k<n;k++) copy_bytes(&s->paths[slots[k]],saved+k*record,record);
    s->ops.free(s->ops.ctx,saved);
    return NCX_S_OK;
}
static ncx_hresult W32API bindings_before(void *self,void *source,void *destination) { return move_path(self,source,destination,0); }
static ncx_hresult W32API bindings_after(void *self,void *source,void *destination) { return move_path(self,source,destination,1); }
static const struct {
    ncx_hresult (W32API *qi)(void *,const struct ncx_guid *,void **);uint32_t (W32API *add_ref)(void *);uint32_t (W32API *release)(void *);
    ncx_hresult (W32API *bind)(void *,void *);ncx_hresult (W32API *unbind)(void *,void *);
    ncx_hresult (W32API *supports)(void *,uint32_t,const ncx_wchar *);ncx_hresult (W32API *is_bound)(void *,void *);
    ncx_hresult (W32API *is_bindable)(void *,void *);ncx_hresult (W32API *paths)(void *,uint32_t,void **);
    ncx_hresult (W32API *before)(void *,void *,void *);ncx_hresult (W32API *after)(void *,void *,void *);
} bindings_table={bindings_qi,add_ref,release,bindings_bind,bindings_unbind,bindings_supports,bindings_is_bound,
                  bindings_is_bindable,bindings_paths,bindings_before,bindings_after};

/* --- INetCfgClass and INetCfgClassSetup -------------------------------- */
static ncx_hresult W32API class_qi(void *self,const struct ncx_guid *iid,void **out)
{
    struct ncx_object *o=self;
    if(!out) return NCX_E_POINTER;
    *out=0;
    if(iid && (ncx_guid_equal(iid,&NCX_IID_INetCfgClass) || ncx_guid_equal(iid,&NCX_IID_IUnknown))) return give(self,out);
    if(iid && ncx_guid_equal(iid,&NCX_IID_INetCfgClassSetup)) return give(&o->session->setups[o->index],out);
    return NCX_E_NOINTERFACE;
}
static ncx_hresult find(struct ncx_session *s,int cls,const ncx_wchar *id,void **out)
{
    char want[NCX_TEXT];
    if(out) *out=0;
    if(!id || !out) return NCX_E_POINTER;
    if(!narrow_copy(s,id,want,sizeof(want))) return NCX_E_INVALIDARG;
    for(unsigned i=0;i<s->count;i++)
        if(!s->removed[i] && (cls<0 || s->desc[i].cls==(unsigned)cls) && same_text(s->desc[i].id,want)) return give(&s->component[i],out);
    return NCX_S_FALSE;                           /* "not installed" */
}
static ncx_hresult W32API class_find(void *self,const ncx_wchar *id,void **out)
{ struct ncx_object *o=self;return find(o->session,(int)o->index,id,out); }
static ncx_hresult W32API class_enum(void *self,void **out) { struct ncx_object *o=self;return components_of(o->session,(int)o->index,out); }
static const struct {
    ncx_hresult (W32API *qi)(void *,const struct ncx_guid *,void **);uint32_t (W32API *add_ref)(void *);uint32_t (W32API *release)(void *);
    ncx_hresult (W32API *find)(void *,const ncx_wchar *,void **);ncx_hresult (W32API *enumerate)(void *,void **);
} class_table={class_qi,add_ref,release,class_find,class_enum};
static ncx_hresult W32API setup_qi(void *self,const struct ncx_guid *iid,void **out)
{
    struct ncx_object *o=self;
    if(!out) return NCX_E_POINTER;
    *out=0;
    if(iid && (ncx_guid_equal(iid,&NCX_IID_INetCfgClassSetup) || ncx_guid_equal(iid,&NCX_IID_IUnknown))) return give(self,out);
    if(iid && ncx_guid_equal(iid,&NCX_IID_INetCfgClass)) return give(&o->session->classes[o->index],out);
    return NCX_E_NOINTERFACE;
}
/* SelectAndInstall shows Windows' "Select Network Component" dialog; the
 * isolated helper has no such dialog to offer a notify object. */
static ncx_hresult W32API setup_select(void *self,void *window,void *obo,void **out)
{ (void)self;(void)window;(void)obo;if(out) *out=0;return NCX_E_NOTIMPL; }
static ncx_hresult W32API setup_install(void *self,const ncx_wchar *id,void *obo,uint32_t flags,uint32_t build,
                                        const ncx_wchar *answer,const ncx_wchar *sections,void **out)
{
    struct ncx_object *o=self;struct ncx_session *s=o->session;char want[NCX_TEXT];
    (void)obo;(void)flags;(void)build;(void)answer;(void)sections;
    if(out) *out=0;
    if(!id) return NCX_E_POINTER;
    if(!narrow_copy(s,id,want,sizeof(want)) || !want[0]) return NCX_E_INVALIDARG;
    if(s->count>=NCX_COMPONENTS || !s->ops.install) return NCX_E_OUTOFMEMORY;
    struct ncx_component_desc *d=&s->desc[s->count];zero(d,sizeof(*d));
    ncx_hresult r=s->ops.install(s->ops.ctx,o->index,want,d);
    if(r<0) { zero(d,sizeof(*d));return r; }
    d->cls=o->index;
    unsigned i=s->count++;
    s->component[i].vtbl=&component_table;s->component[i].session=s;s->component[i].index=i;s->component[i].refs=0;
    s->bindings[i].vtbl=&bindings_table;s->bindings[i].session=s;s->bindings[i].index=i;s->bindings[i].refs=0;
    paths_add(s);
    return out?give(&s->component[i],out):NCX_S_OK;
}
static ncx_hresult W32API setup_deinstall(void *self,void *component,void *obo,ncx_wchar **refs)
{
    struct ncx_object *o=self;struct ncx_session *s=o->session;
    (void)obo;
    if(refs) *refs=0;
    int i=component_index(s,component);
    if(i<0 || s->desc[i].cls!=o->index) return NCX_E_INVALIDARG;
    /* Only what this session installed: an installed component is removed
     * by its own package's removal (Device Manager / Network panel). */
    if((unsigned)i<s->installed_from) return NCX_NETCFG_S_STILL_REFERENCED;
    ncx_hresult r=s->ops.deinstall?s->ops.deinstall(s->ops.ctx,&s->desc[i]):NCX_E_NOTIMPL;
    if(r<0) return r;
    s->removed[i]=1;return NCX_S_OK;
}
static const struct {
    ncx_hresult (W32API *qi)(void *,const struct ncx_guid *,void **);uint32_t (W32API *add_ref)(void *);uint32_t (W32API *release)(void *);
    ncx_hresult (W32API *select)(void *,void *,void *,void **);
    ncx_hresult (W32API *install)(void *,const ncx_wchar *,void *,uint32_t,uint32_t,const ncx_wchar *,const ncx_wchar *,void **);
    ncx_hresult (W32API *deinstall)(void *,void *,void *,ncx_wchar **);
} setup_table={setup_qi,add_ref,release,setup_select,setup_install,setup_deinstall};

/* --- INetCfg, INetCfgLock, INetCfgPnpReconfigCallback ------------------- */
static ncx_hresult W32API netcfg_qi(void *self,const struct ncx_guid *iid,void **out)
{
    struct ncx_object *o=self;
    if(!out) return NCX_E_POINTER;
    *out=0;
    if(iid && (ncx_guid_equal(iid,&NCX_IID_INetCfg) || ncx_guid_equal(iid,&NCX_IID_IUnknown))) return give(self,out);
    if(iid && ncx_guid_equal(iid,&NCX_IID_INetCfgLock)) return give(&o->session->lock,out);
    return NCX_E_NOINTERFACE;
}
/* The subsystem's own object, already initialized and write-locked for the
 * notify object: it may read and change the configuration, not commit or
 * discard it (that is the subsystem's Apply after ApplyRegistryChanges). */
static ncx_hresult W32API netcfg_initialize(void *self,void *reserved) { (void)self;(void)reserved;return NCX_NETCFG_E_ALREADY_INITIALIZED; }
static ncx_hresult W32API netcfg_in_use(void *self) { (void)self;return NCX_NETCFG_E_IN_USE; }
static ncx_hresult W32API netcfg_enum(void *self,const struct ncx_guid *cls,void **out)
{
    int c=class_index(cls);
    if(out) *out=0;
    if(c<0) return NCX_E_INVALIDARG;
    return components_of(OBJ(self)->session,c,out);
}
static ncx_hresult W32API netcfg_find(void *self,const ncx_wchar *id,void **out) { return find(OBJ(self)->session,-1,id,out); }
static ncx_hresult W32API netcfg_query_class(void *self,const struct ncx_guid *cls,const struct ncx_guid *iid,void **out)
{
    struct ncx_session *s=OBJ(self)->session;int c=class_index(cls);
    if(!out) return NCX_E_POINTER;
    *out=0;
    if(c<0) return NCX_E_INVALIDARG;
    return class_qi(&s->classes[c],iid,out);
}
static const struct {
    ncx_hresult (W32API *qi)(void *,const struct ncx_guid *,void **);uint32_t (W32API *add_ref)(void *);uint32_t (W32API *release)(void *);
    ncx_hresult (W32API *initialize)(void *,void *);ncx_hresult (W32API *uninitialize)(void *);ncx_hresult (W32API *apply)(void *);
    ncx_hresult (W32API *cancel)(void *);ncx_hresult (W32API *enumerate)(void *,const struct ncx_guid *,void **);
    ncx_hresult (W32API *find)(void *,const ncx_wchar *,void **);
    ncx_hresult (W32API *query_class)(void *,const struct ncx_guid *,const struct ncx_guid *,void **);
} netcfg_table={netcfg_qi,add_ref,release,netcfg_initialize,netcfg_in_use,netcfg_in_use,netcfg_in_use,netcfg_enum,netcfg_find,netcfg_query_class};
static ncx_hresult W32API lock_qi(void *self,const struct ncx_guid *iid,void **out)
{
    struct ncx_object *o=self;
    if(!out) return NCX_E_POINTER;
    *out=0;
    if(iid && (ncx_guid_equal(iid,&NCX_IID_INetCfgLock) || ncx_guid_equal(iid,&NCX_IID_IUnknown))) return give(self,out);
    if(iid && ncx_guid_equal(iid,&NCX_IID_INetCfg)) return give(&o->session->netcfg,out);
    return NCX_E_NOINTERFACE;
}
#define LOCK_HOLDER "CiukiOS Network"
static ncx_hresult W32API lock_acquire(void *self,uint32_t timeout,const ncx_wchar *who,ncx_wchar **holder)
{ (void)timeout;(void)who;return holder?wide_copy(OBJ(self)->session,LOCK_HOLDER,holder)<0?NCX_E_OUTOFMEMORY:NCX_S_FALSE:NCX_S_FALSE; }
static ncx_hresult W32API lock_release_write(void *self) { (void)self;return NCX_NETCFG_E_IN_USE; }
static ncx_hresult W32API lock_is_locked(void *self,ncx_wchar **holder)
{
    if(holder) { ncx_hresult r=wide_copy(OBJ(self)->session,LOCK_HOLDER,holder);if(r<0) return r; }
    return NCX_S_OK;
}
static const struct {
    ncx_hresult (W32API *qi)(void *,const struct ncx_guid *,void **);uint32_t (W32API *add_ref)(void *);uint32_t (W32API *release)(void *);
    ncx_hresult (W32API *acquire)(void *,uint32_t,const ncx_wchar *,ncx_wchar **);ncx_hresult (W32API *release_write)(void *);
    ncx_hresult (W32API *is_locked)(void *,ncx_wchar **);
} lock_table={lock_qi,add_ref,release,lock_acquire,lock_release_write,lock_is_locked};
static ncx_hresult W32API callback_qi(void *self,const struct ncx_guid *iid,void **out)
{
    if(!out) return NCX_E_POINTER;
    *out=0;
    if(!iid || (!ncx_guid_equal(iid,&NCX_IID_INetCfgPnpReconfigCallback) && !ncx_guid_equal(iid,&NCX_IID_IUnknown))) return NCX_E_NOINTERFACE;
    return give(self,out);
}
static ncx_hresult W32API callback_send(void *self,uint32_t layer,const ncx_wchar *upper,const ncx_wchar *lower,const void *data,uint32_t bytes)
{
    struct ncx_session *s=OBJ(self)->session;char u[NCX_TEXT],l[NCX_TEXT];
    u[0]=l[0]=0;
    if((layer!=1 && layer!=2) || (bytes && !data)) return NCX_E_INVALIDARG;
    if((upper && !narrow_copy(s,upper,u,sizeof(u))) || (lower && !narrow_copy(s,lower,l,sizeof(l)))) return NCX_E_INVALIDARG;
    return s->ops.reconfig?s->ops.reconfig(s->ops.ctx,layer,u,l,data,bytes):NCX_S_OK;
}
static const struct {
    ncx_hresult (W32API *qi)(void *,const struct ncx_guid *,void **);uint32_t (W32API *add_ref)(void *);uint32_t (W32API *release)(void *);
    ncx_hresult (W32API *send)(void *,uint32_t,const ncx_wchar *,const ncx_wchar *,const void *,uint32_t);
} callback_table={callback_qi,add_ref,release,callback_send};

static void object_init(struct ncx_object *o,const void *vtbl,struct ncx_session *s,unsigned index)
{ o->vtbl=vtbl;o->session=s;o->refs=0;o->index=index; }
int ncx_session_init(struct ncx_session *s,const struct ncx_ops *ops,const struct ncx_component_desc *desc,unsigned count)
{
    if(!s || !ops || !ops->alloc || !ops->free || !ops->open_key || !ops->widen || !ops->narrow || !desc || !count || count>NCX_COMPONENTS) return -1;
    zero(s,sizeof(*s));s->ops=*ops;
    for(unsigned i=0;i<count;i++) if(desc[i].cls>=NCX_CLASSES) return -1;
    object_init(&s->netcfg,&netcfg_table,s,0);object_init(&s->lock,&lock_table,s,0);object_init(&s->callback,&callback_table,s,0);
    for(unsigned c=0;c<NCX_CLASSES;c++) { object_init(&s->classes[c],&class_table,s,c);object_init(&s->setups[c],&setup_table,s,c); }
    for(unsigned i=0;i<NCX_COMPONENTS;i++) { object_init(&s->component[i],&component_table,s,i);object_init(&s->bindings[i],&bindings_table,s,i); }
    for(unsigned k=0;k<NCX_PATHS;k++) { object_init(&s->path[k],&path_table,s,k);object_init(&s->binding_interface[k],&interface_table,s,k); }
    copy_bytes(s->desc,desc,count*sizeof(*desc));s->count=s->installed_from=count;
    paths_add(s);
    return 0;
}
void *ncx_component(struct ncx_session *s,unsigned i) { return s && i<s->count?&s->component[i]:0; }
void *ncx_netcfg(struct ncx_session *s) { return s?&s->netcfg:0; }

/* --- calling the notify object ----------------------------------------- */
typedef ncx_hresult (W32API *qi_fn)(void *,const struct ncx_guid *,void **);
typedef uint32_t (W32API *ref_fn)(void *);
typedef ncx_hresult (W32API *initialize_fn)(void *,void *,void *,int32_t);
typedef ncx_hresult (W32API *plain_fn)(void *);
typedef ncx_hresult (W32API *pointer_fn)(void *,void *);
typedef ncx_hresult (W32API *dword_fn)(void *,uint32_t);
typedef ncx_hresult (W32API *dword_pointer_fn)(void *,uint32_t,void *);
typedef ncx_hresult (W32API *out_dword_fn)(void *,uint32_t *);
#define VT(object) (*(void *const *const *)(object))
static void *query(void *object,const struct ncx_guid *iid)
{
    void *out=0;
    if(((qi_fn)VT(object)[0])(object,iid,&out)<0) return 0;
    return out;
}
static void drop(void **p) { if(*p) { ((ref_fn)VT(*p)[2])(*p);*p=0; } }
static void notify_paths(struct ncx_session *s,uint32_t change,struct ncx_trace *t)
{
    /* A path the object queries and is notified about once; a component
     * it installs adds paths, handled in the same loop (bounded by NCX_PATHS). */
    for(unsigned k=0;k<s->path_count;k++) {
        if(s->paths[k].notified || s->removed[s->paths[k].owner] || s->removed[s->paths[k].lower]) continue;
        s->paths[k].notified=1;
        void *path=&s->path[k];
        if(s->paths[k].owner==0 && s->notify_binding) {
            uint32_t flags=change|(change==NCX_NCN_ADD?NCX_NCN_ENABLE:0);
            ncx_hresult q=change==NCX_NCN_ADD?((dword_pointer_fn)VT(s->notify_binding)[3])(s->notify_binding,flags,path):NCX_S_OK;
            t->queried+=change==NCX_NCN_ADD;
            if(q==NCX_NETCFG_S_DISABLE_QUERY) { s->paths[k].enabled=0;t->disabled++;flags=change|NCX_NCN_DISABLE; }
            else if(change==NCX_NCN_ADD && !s->paths[k].enabled) flags=change|NCX_NCN_DISABLE;
            ((dword_pointer_fn)VT(s->notify_binding)[4])(s->notify_binding,flags,path);t->notified++;
        } else if(s->paths[k].owner!=0 && s->notify_global && (s->global_mask&NCX_NCN_BINDING_PATH)) {
            uint32_t flags=change|(change==NCX_NCN_ADD?NCX_NCN_ENABLE:0);
            ncx_hresult q=change==NCX_NCN_ADD?((dword_pointer_fn)VT(s->notify_global)[4])(s->notify_global,flags,path):NCX_S_OK;
            if(q==NCX_NETCFG_S_DISABLE_QUERY) { s->paths[k].enabled=0;t->disabled++;flags=change|NCX_NCN_DISABLE; }
            ((dword_pointer_fn)VT(s->notify_global)[5])(s->notify_global,flags,path);t->global_calls+=2;
        }
    }
}
static void notify_installed(struct ncx_session *s,unsigned from,struct ncx_trace *t)
{
    for(unsigned i=from;i<s->count;i++) {
        if(s->removed[i]) continue;
        t->installed++;
        if(s->notify_global && (s->global_mask&flag_of_class(s->desc[i].cls))) {
            ((dword_pointer_fn)VT(s->notify_global)[6])(s->notify_global,NCX_NCN_ADD|flag_of_class(s->desc[i].cls),&s->component[i]);
            t->global_calls++;
        }
    }
}
static ncx_hresult run(struct ncx_session *s,void *object,int installing,uint32_t flags,struct ncx_trace *t)
{
    struct ncx_trace local;
    if(!t) t=&local;
    zero(t,sizeof(*t));
    if(!s || !object) { t->failed=1;return NCX_E_POINTER; }
    s->control=query(object,&NCX_IID_INetCfgComponentControl);
    if(!s->control) { t->failed=1;return NCX_E_NOINTERFACE; }
    s->setup=query(object,&NCX_IID_INetCfgComponentSetup);
    s->notify_binding=query(object,&NCX_IID_INetCfgComponentNotifyBinding);
    s->notify_global=query(object,&NCX_IID_INetCfgComponentNotifyGlobal);
    ncx_hresult outcome=NCX_S_OK;
    s->global_mask=0;
    /* Initialize first: "No other notify object interface methods are
     * called until Initialize returns." */
    t->initialize=((initialize_fn)VT(s->control)[3])(s->control,&s->component[0],&s->netcfg,installing?1:0);
    if(t->initialize<0) { t->failed=2;outcome=t->initialize;goto done; }
    if(s->notify_global && ((out_dword_fn)VT(s->notify_global)[3])(s->notify_global,&s->global_mask)<0) s->global_mask=0;
    if(installing) {
        unsigned before=s->count;
        if(s->setup) t->install=((dword_fn)VT(s->setup)[3])(s->setup,flags);
        if(t->install<0) { t->failed=3;outcome=t->install;goto cancel; }
        notify_paths(s,NCX_NCN_ADD,t);
        notify_installed(s,before,t);
        notify_paths(s,NCX_NCN_ADD,t);       /* paths the installed components added */
    } else {
        if(s->setup) t->install=((plain_fn)VT(s->setup)[6])(s->setup);
        if(t->install<0) { t->failed=3;outcome=t->install;goto cancel; }
        for(unsigned k=0;k<s->path_count;k++) s->paths[k].notified=0;
        notify_paths(s,NCX_NCN_REMOVE,t);
    }
    t->apply_registry=((plain_fn)VT(s->control)[4])(s->control);
    if(t->apply_registry<0) { t->failed=4;outcome=t->apply_registry;goto cancel; }
    /* ApplyPnpChanges after the registry changes; a failure here is
     * reported, the registry changes stand (NETCFG_S_REBOOT-like: the
     * configuration takes effect when the driver next starts). */
    t->apply_pnp=((pointer_fn)VT(s->control)[5])(s->control,&s->callback);
    if(t->apply_pnp<0) { t->failed=5;outcome=t->apply_pnp; }
    goto done;
cancel:
    t->cancel=((plain_fn)VT(s->control)[6])(s->control);
done:
    drop(&s->notify_global);drop(&s->notify_binding);drop(&s->setup);drop(&s->control);
    return outcome;
}
ncx_hresult ncx_run_install(struct ncx_session *s,void *object,uint32_t flags,struct ncx_trace *t) { return run(s,object,1,flags,t); }
ncx_hresult ncx_run_remove(struct ncx_session *s,void *object,struct ncx_trace *t) { return run(s,object,0,0,t); }
