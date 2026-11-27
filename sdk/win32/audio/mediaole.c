/* SPDX-License-Identifier: LGPL-2.1-or-later.
 * Ciuki media OLE server. Standard in-process COM activation, IPersistStorage,
 * IDataObject, IOleObject and IViewObject2; MCI performs actual playback.
 * No external filename is needed to reload an embedded object. */
#include <w32/kernel32.h>
#include "mci.h"
extern HANDLE W32API GetModuleHandleA(const char *);
extern HANDLE W32API LoadLibraryA(const char *);
extern void *W32API GetProcAddress(HANDLE,const char *);
#define HR int32_t
#define BAD ((HR)0x80070057)
#define NOIF ((HR)0x80004002)
#define NOTIMPL ((HR)0x80004001)
#define FAIL ((HR)0x80004005)
#define NOMEM ((HR)0x8007000e)
#define FORMAT ((HR)0x80040064)
#define MAX_MEDIA (15u*1024u*1024u)
struct mo_guid{uint32_t a;uint16_t b,c;uint8_t d[8];};
static const struct mo_guid media_clsid={0x30ca9421,0x2d40,0x4b8e,{0x91,0x23,0x43,0x49,0x55,0x4b,0x49,0x4d}};
struct mo_interface{const void *const *vt;struct mo_object *owner;};
struct mo_object{struct mo_interface ole,persist,data,view;uint32_t refs,dirty,n,device;uint8_t *bytes;void *site,*sink,*advise;uint32_t sink_aspect,sink_flags;char temp[260];};
struct mo_format{uint16_t cf;void *ptd;uint32_t aspect;int32_t index;uint32_t tymed;};
struct mo_medium{uint32_t tymed;void *value,*release;};
struct mo_size{int32_t x,y;};
struct mo_rect{int32_t left,top,right,bottom;};
static int mo_eq(const void *a,const void *b){if(!a || !b)return 0;const uint8_t *p=a,*q=b;for(unsigned i=0;i<16;i++)if(p[i]!=q[i])return 0;return 1;}
static int mo_iid(const struct mo_guid *id,uint32_t value){static const uint8_t tail[]={0xc0,0,0,0,0,0,0,0x46};if(!id || id->a!=value || id->b || id->c)return 0;for(unsigned i=0;i<8;i++)if(id->d[i]!=tail[i])return 0;return 1;}
static void *mo_alloc(uint32_t n){return HeapAlloc(GetProcessHeap(),8,n);}
static void mo_free(void *p){if(p)HeapFree(GetProcessHeap(),0,p);}
static void mo_ref(void *p){if(p){uint32_t(W32API *fn)(void *)=(void *)(*(void ***)p)[1];fn(p);}}
static void mo_unref(void *p){if(p){uint32_t(W32API *fn)(void *)=(void *)(*(void ***)p)[2];fn(p);}}
static void *mo_proc(const char *dll,const char *name){HANDLE h=GetModuleHandleA(dll);if(!h)h=LoadLibraryA(dll);return h?GetProcAddress(h,name):0;}
static int mo_valid(const uint8_t *p,uint32_t n)
{
    static const char magic[]="CIUKMED1";
    if(!p || n<256 || n>MAX_MEDIA || w32_u32(p+8)!=1 || w32_u32(p+12)>2 || w32_u32(p+16)>w32_u32(p+20) || w32_u32(p+24)>1 || w32_u32(p+28)!=n-256)return 0;
    for(unsigned i=0;i<8;i++)if(p[i]!=(uint8_t)magic[i])return 0;
    for(unsigned i=32;i<256;i++)if(!p[i])return n>256;
    return 0;
}
static void mo_stop(struct mo_object *o)
{
    if(o->device){uint32_t(W32API *mci)(uint32_t,uint32_t,uintptr_t,void *)=mo_proc("winmm.dll","mciSendCommandA");if(mci){struct mci_generic p={0};mci(o->device,MCI_CLOSE,0,&p);}o->device=0;}
    if(o->temp[0]){DeleteFileA(o->temp);o->temp[0]=0;}
}
static uint32_t W32API mo_add(struct mo_interface *i){return ++i->owner->refs;}
static uint32_t W32API mo_release(struct mo_interface *i)
{struct mo_object *o=i->owner;if(--o->refs)return o->refs;mo_stop(o);mo_unref(o->site);mo_unref(o->sink);mo_unref(o->advise);mo_free(o->bytes);mo_free(o);return 0;}
static HR W32API mo_query(struct mo_interface *i,const struct mo_guid *id,void **out)
{
    if(!out)return BAD;*out=0;
    if(mo_iid(id,0) || mo_iid(id,0x112))*out=&i->owner->ole;
    else if(mo_iid(id,0x10a) || mo_iid(id,0x10c))*out=&i->owner->persist;
    else if(mo_iid(id,0x10e))*out=&i->owner->data;
    else if(mo_iid(id,0x10d) || mo_iid(id,0x127))*out=&i->owner->view;
    else return NOIF;mo_add(i);return 0;
}
static HR W32API mo_class(struct mo_interface *i,struct mo_guid *out){(void)i;if(!out)return BAD;*out=media_clsid;return 0;}
static HR W32API mo_dirty(struct mo_interface *i){return i->owner->dirty?0:1;}
static HR mo_stream(void *storage,const WCHAR *name,int create,void **out)
{
    if(!storage || !out)return BAD;
    if(create){HR(W32API *fn)(void *,const WCHAR *,uint32_t,uint32_t,uint32_t,void **)=(void *)(*(void ***)storage)[3];return fn(storage,name,0x1012,0,0,out);}
    HR(W32API *fn)(void *,const WCHAR *,void *,uint32_t,uint32_t,void **)=(void *)(*(void ***)storage)[4];return fn(storage,name,0,0x10,0,out);
}
static HR mo_io(void *stream,int write,void *data,uint32_t n)
{
    uint32_t done=0;HR hr;
    if(write){HR(W32API *fn)(void *,const void *,uint32_t,uint32_t *)=(void *)(*(void ***)stream)[4];hr=fn(stream,data,n,&done);}
    else{HR(W32API *fn)(void *,void *,uint32_t,uint32_t *)=(void *)(*(void ***)stream)[3];hr=fn(stream,data,n,&done);}
    return hr<0?hr:done==n?0:FAIL;
}
static const WCHAR mo_stream_name[]={'C','i','u','k','i','M','e','d','i','a',0};
static HR W32API mo_initnew(struct mo_interface *i,void *storage)
{(void)storage;if(i->owner->bytes)return (HR)0x800401f1;i->owner->dirty=1;return 0;}
static HR W32API mo_load(struct mo_interface *i,void *storage)
{
    void *stream=0;HR hr=mo_stream(storage,mo_stream_name,0,&stream);int ole1=0;
    if(hr<0){static const WCHAR native[]={1,'O','l','e','1','0','N','a','t','i','v','e',0};hr=mo_stream(storage,native,0,&stream);ole1=1;}
    if(hr<0)return hr;
    uint8_t head[256];if(ole1){uint32_t native_size;hr=mo_io(stream,0,&native_size,4);if(hr<0){mo_unref(stream);return hr;}}
    hr=mo_io(stream,0,head,256);uint32_t payload=hr<0?0:w32_u32(head+28),n=payload+256;
    if(hr>=0 && (payload>MAX_MEDIA-256 || !payload))hr=BAD;
    uint8_t *bytes=hr<0?0:mo_alloc(n);if(hr>=0 && !bytes)hr=NOMEM;
    if(hr>=0){w32_copy(bytes,head,256);hr=mo_io(stream,0,bytes+256,payload);if(hr>=0 && !mo_valid(bytes,n))hr=BAD;}
    mo_unref(stream);if(hr<0){mo_free(bytes);return hr;}
    struct mo_object *o=i->owner;mo_stop(o);mo_free(o->bytes);o->bytes=bytes;o->n=n;o->dirty=0;return 0;
}
static HR W32API mo_save(struct mo_interface *i,void *storage,int same)
{
    (void)same;struct mo_object *o=i->owner;if(!o->bytes)return (HR)0x800401f0;
    void *stream=0;HR hr=mo_stream(storage,mo_stream_name,1,&stream);if(hr<0)return hr;
    hr=mo_io(stream,1,o->bytes,o->n);mo_unref(stream);
    if(hr>=0){HR(W32API *setclass)(void *,const struct mo_guid *)=(void *)(*(void ***)storage)[15];hr=setclass(storage,&media_clsid);}return hr;
}
static HR W32API mo_saved(struct mo_interface *i,void *storage){(void)storage;i->owner->dirty=0;return 0;}
static HR W32API mo_handsoff(struct mo_interface *i){(void)i;return 0;}
static HR W32API mo_setsite(struct mo_interface *i,void *site){mo_ref(site);mo_unref(i->owner->site);i->owner->site=site;return 0;}
static HR W32API mo_getsite(struct mo_interface *i,void **site){if(!site)return BAD;*site=i->owner->site;mo_ref(*site);return 0;}
static HR W32API mo_hostnames(struct mo_interface *i,const WCHAR *app,const WCHAR *obj){(void)i;(void)app;(void)obj;return 0;}
static HR W32API mo_close(struct mo_interface *i,uint32_t option){(void)option;struct mo_object *o=i->owner;mo_stop(o);
    if(o->advise){HR(W32API *notify)(void *)=(void *)(*(void ***)o->advise)[8];notify(o->advise);}return 0;}
static HR W32API mo_setmoniker(struct mo_interface *i,uint32_t which,void *moniker){(void)i;(void)which;(void)moniker;return NOTIMPL;}
static HR W32API mo_getmoniker(struct mo_interface *i,uint32_t assign,uint32_t which,void **out){(void)i;(void)assign;(void)which;if(out)*out=0;return NOTIMPL;}
static HR W32API mo_data_here(struct mo_interface *,struct mo_format *,struct mo_medium *);
static HR W32API mo_initdata(struct mo_interface *i,void *data,int creation,uint32_t reserved)
{
    (void)creation;(void)reserved;if(!data)return BAD;
    uint32_t(W32API *reg)(const char *)=mo_proc("user32.dll","RegisterClipboardFormatA");if(!reg)return FAIL;
    struct mo_format fmt={(uint16_t)reg("Embedded Object"),0,1,-1,8};struct mo_medium medium={0};
    HR(W32API *get)(void *,void *,void *)=(void *)(*(void ***)data)[3];HR hr=get(data,&fmt,&medium);
    if(hr>=0){if(medium.tymed!=8)hr=FORMAT;else hr=mo_load(&i->owner->persist,medium.value);void(W32API *release)(void *)=mo_proc("ole32.dll","ReleaseStgMedium");if(release)release(&medium);}return hr;
}
static HR W32API mo_clipdata(struct mo_interface *i,uint32_t reserved,void **out){(void)reserved;if(!out)return BAD;*out=&i->owner->data;mo_add(i);return 0;}
static HR mo_play(struct mo_object *o)
{
    if(!mo_valid(o->bytes,o->n))return (HR)0x800401f0;
    mo_stop(o);char dir[260];uint32_t d=GetTempPathA(sizeof(dir),dir);if(!d || d>=sizeof(dir) || !GetTempFileNameA(dir,"cmo",0,o->temp))return FAIL;
    HANDLE file=CreateFileA(o->temp,0x40000000,0,0,2,0,0);if(file==K32_INVALID){mo_stop(o);return FAIL;}
    uint32_t n=0;BOOL ok=WriteFile(file,o->bytes+256,o->n-256,&n,0) && n==o->n-256 && FlushFileBuffers(file);CloseHandle(file);
    if(!ok){mo_stop(o);return FAIL;}
    uint32_t(W32API *mci)(uint32_t,uint32_t,uintptr_t,void *)=mo_proc("winmm.dll","mciSendCommandA");if(!mci){mo_stop(o);return FAIL;}
    uint32_t kind=w32_u32(o->bytes+12);const char *type=kind==1?"sequencer":kind==2?"avivideo":"waveaudio";
    struct mci_open open={.type=(uintptr_t)type,.element=(uintptr_t)o->temp};if(mci(0,MCI_OPEN,MCI_OPEN_TYPE|MCI_OPEN_ELEMENT,&open)){mo_stop(o);return FAIL;}o->device=open.device;
    uint32_t video=0;
    if(kind==2){struct mci_caps caps={.item=MCI_GETDEVCAPS_HAS_VIDEO};
      if(mci(o->device,MCI_GETDEVCAPS,MCI_GETDEVCAPS_ITEM,&caps)){mo_stop(o);return FAIL;}video=!!caps.value;}
    struct mci_set set={.time_format=video?MCI_FORMAT_FRAMES:MCI_FORMAT_MILLISECONDS};
    if(mci(o->device,MCI_SET,MCI_SET_TIME_FORMAT,&set)){mo_stop(o);return FAIL;}
    struct mci_play play={.from=w32_u32(o->bytes+16),.to=w32_u32(o->bytes+20)};
    if(mci(o->device,MCI_PLAY,MCI_FROM|MCI_TO,&play)){mo_stop(o);return FAIL;}return 0;
}
static HR W32API mo_verb(struct mo_interface *i,int32_t verb,void *msg,void *site,int32_t index,void *parent,const struct mo_rect *rect)
{
    (void)msg;(void)site;(void)index;(void)parent;(void)rect;if(verb==0 || verb==-1 || verb==-2)return mo_play(i->owner);
    if(verb==-3){mo_stop(i->owner);return 0;}return (HR)0x80040180;
}
static HR W32API mo_enumverbs(struct mo_interface *i,void **out){(void)i;if(!out)return BAD;*out=0;
    HR(W32API *enumerate)(const void *,void **)=mo_proc("ole32.dll","OleRegEnumVerbs");return enumerate?enumerate(&media_clsid,out):FAIL;}
static HR W32API mo_update(struct mo_interface *i){return i->owner->bytes?0:(HR)0x800401f0;}
static HR W32API mo_usertype(struct mo_interface *i,uint32_t form,WCHAR **out)
{(void)i;(void)form;if(!out)return BAD;void *(W32API *alloc)(uint32_t)=mo_proc("ole32.dll","CoTaskMemAlloc");if(!alloc)return FAIL;static const WCHAR name[]={'M','e','d','i','a',' ','C','l','i','p',0};*out=alloc(sizeof(name));if(!*out)return NOMEM;w32_copy(*out,name,sizeof(name));return 0;}
static HR W32API mo_setextent(struct mo_interface *i,uint32_t aspect,struct mo_size *size){(void)i;return aspect==1 && size?0:BAD;}
static HR W32API mo_extent(struct mo_interface *i,uint32_t aspect,struct mo_size *size){(void)i;if(aspect!=1 || !size)return BAD;*size=(struct mo_size){2540,1270};return 0;}
static HR W32API mo_advise(struct mo_interface *i,void *sink,uint32_t *connection){if(!sink || !connection)return BAD;*connection=0;
    struct mo_object *o=i->owner;if(!o->advise){HR(W32API *create)(void **)=mo_proc("ole32.dll","CreateOleAdviseHolder");if(!create)return FAIL;HR hr=create(&o->advise);if(hr<0)return hr;}
    HR(W32API *fn)(void *,void *,uint32_t *)=(void *)(*(void ***)o->advise)[3];return fn(o->advise,sink,connection);}
static HR W32API mo_unadvise(struct mo_interface *i,uint32_t connection){void *a=i->owner->advise;if(!a)return (HR)0x80040004;HR(W32API *fn)(void *,uint32_t)=(void *)(*(void ***)a)[4];return fn(a,connection);}
static HR W32API mo_enumadvise(struct mo_interface *i,void **out){if(!out)return BAD;*out=0;void *a=i->owner->advise;if(!a)return NOTIMPL;HR(W32API *fn)(void *,void **)=(void *)(*(void ***)a)[5];return fn(a,out);}
static HR W32API mo_data_unadvise(struct mo_interface *i,uint32_t connection){(void)i;(void)connection;return (HR)0x80040003;}
static HR W32API mo_data_enumadvise(struct mo_interface *i,void **out){(void)i;if(out)*out=0;return (HR)0x80040003;}
static HR W32API mo_misc(struct mo_interface *i,uint32_t aspect,uint32_t *flags){(void)i;if(aspect!=1 || !flags)return BAD;*flags=0;return 0;}
static HR W32API mo_colors(struct mo_interface *i,void *palette){(void)i;(void)palette;return 0;}
static HR W32API mo_data_query(struct mo_interface *i,struct mo_format *fmt)
{
    (void)i;if(!fmt)return BAD;uint32_t(W32API *reg)(const char *)=mo_proc("user32.dll","RegisterClipboardFormatA");
    return reg && fmt->cf==reg("Embedded Object") && fmt->index==-1 && fmt->aspect==1 && (fmt->tymed&8)?0:FORMAT;
}
static HR W32API mo_data_here(struct mo_interface *i,struct mo_format *fmt,struct mo_medium *med)
{HR hr=mo_data_query(i,fmt);if(hr<0)return hr;if(!med || med->tymed!=8 || !med->value)return FORMAT;return mo_save(&i->owner->persist,med->value,0);}
static HR W32API mo_data_get(struct mo_interface *i,struct mo_format *fmt,struct mo_medium *med)
{
    HR hr=mo_data_query(i,fmt);if(hr<0)return hr;if(!med)return BAD;w32_fill(med,0,sizeof(*med));
    HR(W32API *lockbytes)(void *,int,void **)=mo_proc("ole32.dll","CreateILockBytesOnHGlobal");
    HR(W32API *create)(void *,uint32_t,uint32_t,void **)=mo_proc("ole32.dll","StgCreateDocfileOnILockBytes");if(!lockbytes || !create)return FAIL;
    void *bytes=0,*storage=0;hr=lockbytes(0,1,&bytes);if(hr>=0){hr=create(bytes,0x1012,0,&storage);mo_unref(bytes);}if(hr<0)return hr;
    hr=mo_save(&i->owner->persist,storage,0);if(hr<0){mo_unref(storage);return hr;}*med=(struct mo_medium){8,storage,0};return 0;
}
static HR W32API mo_canonical(struct mo_interface *i,struct mo_format *in,struct mo_format *out){(void)i;if(!in || !out)return BAD;*out=*in;out->ptd=0;return (HR)0x00040130;}
static HR W32API mo_setdata(struct mo_interface *i,struct mo_format *fmt,struct mo_medium *med,int release){(void)i;(void)fmt;(void)med;(void)release;return NOTIMPL;}
static HR W32API mo_enumformat(struct mo_interface *i,uint32_t direction,void **out)
{
    (void)i;if(!out)return BAD;*out=0;if(direction!=1)return NOTIMPL;
    HR(W32API *enumerate)(uint32_t,void *,void **)=mo_proc("shell32.dll","SHCreateStdEnumFmtEtc");
    uint32_t(W32API *reg)(const char *)=mo_proc("user32.dll","RegisterClipboardFormatA");if(!enumerate || !reg)return FAIL;
    struct mo_format fmt={(uint16_t)reg("Embedded Object"),0,1,-1,8};return enumerate(1,&fmt,out);
}
static HR W32API mo_dataadvise(struct mo_interface *i,void *fmt,uint32_t flags,void *sink,uint32_t *connection){(void)i;(void)fmt;(void)flags;(void)sink;if(connection)*connection=0;return (HR)0x80040003;}
static HR W32API mo_draw(struct mo_interface *i,uint32_t aspect,int32_t index,void *info,void *device,void *target,void *dc,const struct mo_rect *rect,const struct mo_rect *window,void *cont,uintptr_t arg)
{
    (void)i;(void)index;(void)info;(void)device;(void)target;(void)window;(void)cont;(void)arg;if(aspect!=1 || !rect || !dc)return BAD;
    int(W32API *rectangle)(void *,int,int,int,int)=mo_proc("gdi32.dll","Rectangle");int(W32API *text)(void *,int,int,const char *,int)=mo_proc("gdi32.dll","TextOutA");
    if(!rectangle || !text)return FAIL;rectangle(dc,rect->left,rect->top,rect->right,rect->bottom);text(dc,rect->left+4,rect->top+4,"Media Clip (double-click to play)",33);return 0;
}
static HR W32API mo_colorset(struct mo_interface *i,uint32_t aspect,int32_t index,void *info,void *target,void *dc,void **out){(void)i;(void)aspect;(void)index;(void)info;(void)target;(void)dc;if(out)*out=0;return 1;}
static HR W32API mo_freeze(struct mo_interface *i,uint32_t aspect,int32_t index,void *info,uint32_t *frozen){(void)i;(void)aspect;(void)index;(void)info;if(frozen)*frozen=0;return NOTIMPL;}
static HR W32API mo_unfreeze(struct mo_interface *i,uint32_t frozen){(void)i;(void)frozen;return NOTIMPL;}
static HR W32API mo_viewadvise(struct mo_interface *i,uint32_t aspect,uint32_t flags,void *sink){if(aspect!=1)return BAD;mo_ref(sink);mo_unref(i->owner->sink);i->owner->sink=sink;i->owner->sink_aspect=aspect;i->owner->sink_flags=flags;if(sink && (flags&2)){void(W32API *change)(void *,uint32_t,int32_t)=(void *)(*(void ***)sink)[4];change(sink,aspect,-1);}return 0;}
static HR W32API mo_getadvise(struct mo_interface *i,uint32_t *aspect,uint32_t *flags,void **sink){if(aspect)*aspect=i->owner->sink_aspect;if(flags)*flags=i->owner->sink_flags;if(sink){*sink=i->owner->sink;mo_ref(*sink);}return 0;}
static HR W32API mo_viewextent(struct mo_interface *i,uint32_t aspect,int32_t index,void *device,struct mo_size *size){(void)index;(void)device;return mo_extent(i,aspect,size);}
static const void *const mo_ole_vt[]={mo_query,mo_add,mo_release,mo_setsite,mo_getsite,mo_hostnames,mo_close,mo_setmoniker,mo_getmoniker,mo_initdata,mo_clipdata,mo_verb,mo_enumverbs,mo_update,mo_update,mo_class,mo_usertype,mo_setextent,mo_extent,mo_advise,mo_unadvise,mo_enumadvise,mo_misc,mo_colors};
static const void *const mo_persist_vt[]={mo_query,mo_add,mo_release,mo_class,mo_dirty,mo_initnew,mo_load,mo_save,mo_saved,mo_handsoff};
static const void *const mo_data_vt[]={mo_query,mo_add,mo_release,mo_data_get,mo_data_here,mo_data_query,mo_canonical,mo_setdata,mo_enumformat,mo_dataadvise,mo_data_unadvise,mo_data_enumadvise};
static const void *const mo_view_vt[]={mo_query,mo_add,mo_release,mo_draw,mo_colorset,mo_freeze,mo_unfreeze,mo_viewadvise,mo_getadvise,mo_viewextent};
static HR W32API mo_factory_query(void *self,const struct mo_guid *id,void **out){if(!out)return BAD;*out=0;if(!mo_iid(id,0) && !mo_iid(id,1))return NOIF;*out=self;return 0;}
static uint32_t W32API mo_factory_ref(void *self){(void)self;return 2;}
static uint32_t W32API mo_factory_release(void *self){(void)self;return 1;}
static HR W32API mo_create(void *self,void *outer,const struct mo_guid *id,void **out)
{
    (void)self;if(!out)return BAD;*out=0;if(outer)return (HR)0x80040110;
    struct mo_object *o=mo_alloc(sizeof(*o));if(!o)return NOMEM;o->refs=1;
    o->ole=(struct mo_interface){mo_ole_vt,o};o->persist=(struct mo_interface){mo_persist_vt,o};o->data=(struct mo_interface){mo_data_vt,o};o->view=(struct mo_interface){mo_view_vt,o};
    HR hr=mo_query(&o->ole,id,out);mo_release(&o->ole);return hr;
}
static HR W32API mo_lock(void *self,int lock){(void)self;(void)lock;return 0;}
static const void *const mo_factory_vt[]={mo_factory_query,mo_factory_ref,mo_factory_release,mo_create,mo_lock};
static const void *const *mo_factory=mo_factory_vt;
HR W32API DllGetClassObject(const struct mo_guid *cls,const struct mo_guid *id,void **out)
{if(!out)return BAD;*out=0;if(!mo_eq(cls,&media_clsid))return (HR)0x80040111;return mo_factory_query(&mo_factory,id,out);}
HR W32API DllCanUnloadNow(void){return 1;}
