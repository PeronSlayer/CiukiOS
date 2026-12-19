/* fx-win16beta: the builtin OLECLI and OLESVR modules, OLE 1.0 as Windows 3.1's Write, Cardfile, Paintbrush, Sound
 * Recorder, Packager and Object Packager import it (they do not load without both modules).
 *
 * Sources: the exports, argument lists and status values of Wine 10.0 dlls/olecli.dll16 (olecli.dll16.spec,
 * olecli.h) and dlls/olesvr.dll16 (olesvr.dll16.spec), whose functions are stubs, and the 16-bit OLEOBJECTVTBL of
 * olecli.c; the OLE 1.0 stream format of [MS-OLEDS] v20240423 sections 2.1.4 and 2.2.1-2.2.6 (ObjectHeader 0x0501,
 * EmbeddedObject, LinkedObject, the METAFILEPICT/BITMAP/DIB and generic presentation objects); the OLE 1.0 function
 * semantics of the Windows 3.1 SDK (OLE client and server libraries); and Windows 98 SE's OLECLI.DLL and OLESVR.DLL
 * of the owner's media, disassembled locally (OleQueryClientVersion answers the word pair at DS:00FAh, 2001h:0000h;
 * OleQueryServerVersion MOV AX,1001h / CWD; the stream version word 0501h follows it in OLECLI's data).
 *
 * What this library does: client documents and objects are real records; objects load from and save to the
 * caller's OLESTREAM through its 16-bit Get/Put methods in the [MS-OLEDS] layout; they are created from the
 * clipboard ("Native", "OwnerLink", "ObjectLink" and the picture formats), copied to it, drawn (metafile, DIB and
 * bitmap presentations), cloned, compared, converted to static objects and queried. The object a client receives
 * is a 16-bit OLEOBJECT whose vtable holds this module's own entries, so a call through lpvtbl reaches the same
 * code. Servers and server documents register and revoke, and revoking calls the server's and the document's
 * 16-bit Release methods as the Windows 3.1 SDK specifies.
 *
 * What it does not do: OLE 1.0 activation runs over DDE (the StdFileEditing and StdExecute conversations between
 * OLECLI and the server's OLESVR); this library has no such conversation. An operation that needs a running server
 * (OleActivate, OleUpdate, OleReconnect, OleSetData, OleLockServer, OleCopyFromLink, OleCreate, OleCreateFromFile,
 * OleCreateFromTemplate, OleCreateLinkFromFile, OleCreateInvisible, Show, DoVerb) answers OLE_ERROR_CLASS when the
 * class has no HKEY_CLASSES_ROOT\<class>\protocol\StdFileEditing\server entry and OLE_ERROR_LAUNCH when it has one,
 * the two values the Windows 3.1 library returns when it cannot reach a server; OleRequestData, OleExecute and
 * OleQueryOpen answer OLE_ERROR_NOT_OPEN, the object having no open server.
 * SPDX-License-Identifier: MIT */
#include "internal.h"

/* OLESTATUS, in the order of Wine's olecli.h */
enum { OLE_OK, OLE_WAIT_FOR_RELEASE, OLE_BUSY, OLE_ERROR_PROTECT_ONLY, OLE_ERROR_MEMORY, OLE_ERROR_STREAM,
       OLE_ERROR_STATIC, OLE_ERROR_BLANK, OLE_ERROR_DRAW, OLE_ERROR_METAFILE, OLE_ERROR_ABORT, OLE_ERROR_CLIPBOARD,
       OLE_ERROR_FORMAT, OLE_ERROR_OBJECT, OLE_ERROR_OPTION, OLE_ERROR_PROTOCOL, OLE_ERROR_ADDRESS,
       OLE_ERROR_NOT_EQUAL, OLE_ERROR_HANDLE, OLE_ERROR_GENERIC, OLE_ERROR_CLASS, OLE_ERROR_SYNTAX,
       OLE_ERROR_DATATYPE, OLE_ERROR_PALETTE, OLE_ERROR_NOT_LINK, OLE_ERROR_NOT_EMPTY, OLE_ERROR_SIZE,
       OLE_ERROR_DRIVE, OLE_ERROR_NETWORK, OLE_ERROR_NAME, OLE_ERROR_TEMPLATE, OLE_ERROR_NEW, OLE_ERROR_EDIT,
       OLE_ERROR_OPEN, OLE_ERROR_NOT_OPEN, OLE_ERROR_LAUNCH };
/* OLE_RELEASE_METHOD (olecli.h), the object types and render options of the Windows 3.1 SDK ole.h */
enum { OLE_NONE, OLE_DELETE, OLE_LNKPASTE, OLE_EMBPASTE, OLE_SHOW, OLE_RUN, OLE_ACTIVATE, OLE_UPDATE, OLE_CLOSE,
       OLE_RECONNECT, OLE_SETUPDATEOPTIONS, OLE_SERVERUNLAUNCH, OLE_LOADFROMSTREAM, OLE_SETDATA, OLE_REQUESTDATA,
       OLE_OTHER, OLE_CREATE, OLE_CREATEFROMTEMPLATE, OLE_CREATELINKFROMFILE, OLE_COPYFROMLNK, OLE_CREATEFROMFILE,
       OLE_CREATEINVISIBLE };
enum { OT_LINK = 1, OT_EMBEDDED = 2, OT_STATIC = 3 };
enum { RENDER_NONE, RENDER_DRAW, RENDER_FORMAT };
enum { CF_BITMAP16 = 2, CF_METAFILEPICT16 = 3, CF_DIB16 = 8 };
enum { OLE_OBJECTS = 256, OLE_DOCS = 32, OLE_SERVERS = 16, OLE_SERVER_DOCS = 64, OLE_SLOTS = 38, OLE_GIVEN = 4,
       OLE_NAME = 256, OLE_PATH = 260, OLE_CHUNK = 4096 };
/* The OLEOBJECTVTBL order of Wine 10.0 olecli.c, each slot this module's export of the same signature: OLECLI's
 * public functions, and LeShow (201), LeCopyFromLink (209), LeDoVerb (217) and LeObjectLong (229) for the four
 * methods without one. */
static const uint16_t vtbl_ordinals[OLE_SLOTS]={30,40,201,217,28,29,16,17,26,49,2,15,3,6,209,8,13,19,21,57,27,22,23,32,
    24,25,46,48,14,18,56,20,31,35,36,37,50,229};

struct ole_given { unsigned format; uint16_t handle, inner; uintptr_t native; };
struct ole_object {
    struct w16ui *ui;
    uint32_t far, doc, client;          /* the OLEOBJECT, its LHCLIENTDOC and LPOLECLIENT */
    uint16_t block;                     /* the guest block holding the OLEOBJECT and its vtable */
    uint8_t type, method;               /* OT_*, OLE_RELEASE_METHOD of the last operation */
    uint16_t update;                    /* OLEOPT_UPDATE of a link */
    int32_t user;                       /* ObjectLong */
    int16_t bounds[4];
    unsigned pformat;                   /* 0, CF_BITMAP, CF_METAFILEPICT, CF_DIB or a generic clipboard format */
    int32_t width, height;              /* presentation extent (MM_ANISOTROPIC or MM_HIMETRIC units), >= 0 */
    uint8_t *native, *pres;
    uint32_t native_size, pres_size;
    struct ole_given given[OLE_GIVEN];  /* handles OleGetData gave out: the object keeps and frees them */
    char name[OLE_NAME], cls[OLE_NAME], topic[OLE_PATH], item[OLE_PATH], network[OLE_PATH], host[2][OLE_NAME];
};
struct ole_doc { struct w16ui *ui; uint32_t handle; char cls[OLE_NAME], name[OLE_PATH]; };
struct ole_server { struct w16ui *ui; uint32_t handle, server; uint16_t instance, use; int blocked; char cls[OLE_NAME]; };
struct ole_server_doc { struct w16ui *ui; uint32_t handle, server, doc; char name[OLE_PATH]; };
static struct ole_object *objects[OLE_OBJECTS];
static struct ole_doc docs[OLE_DOCS];
static struct ole_server servers[OLE_SERVERS];
static struct ole_server_doc server_docs[OLE_SERVER_DOCS];
static uint32_t serial;

static uintptr_t native(struct w16ui *c,const char *dll,const char *name) {
    uintptr_t f=c->ops.resolve?c->ops.resolve(c->opaque,dll,name):0;
    if(!f)w16ui_fail(c,127,"win16-ole-native-export");
    return f;
}
#define CALL(dll,name,result,parameters) uintptr_t name##_address=native(c,dll,#name);if(!name##_address)return 0; \
    typedef result (W32API *name##_fn) parameters;name##_fn name=(name##_fn)name##_address
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void put32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static uint16_t get16(const uint8_t *p){return (uint16_t)(p[0]|p[1]<<8);}
static void put16(uint8_t *p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void copy(char *to,const char *from,unsigned cap){unsigned n=0;if(from)while(n+1<cap && from[n]){to[n]=from[n];n++;}to[n]=0;}
static int same(const char *a,const char *b){while(*a && *a==*b){a++;b++;}return *a==*b;}
static unsigned length(const char *s){unsigned n=0;while(s[n])n++;return n;}
static void *duplicate(struct w16ui *c,const void *data,uint32_t size) {
    if(!size)return 0;
    uint8_t *p=c->ops.allocate(c->opaque,size);
    if(p)for(uint32_t i=0;i<size;i++)p[i]=((const uint8_t *)data)[i];
    return p;
}
static void release(struct w16ui *c,uint8_t **p){if(*p)c->ops.release(c->opaque,*p);*p=0;}
static uint32_t handle_new(unsigned kind,unsigned slot){serial=(serial+1u)&0xfffu;return 0x4f000000u|(uint32_t)kind<<20|serial<<8|slot;}
static int slot_of(uint32_t handle,unsigned kind,unsigned count){
    unsigned slot=handle&255u;
    return (handle>>24)==0x4fu && ((handle>>20)&15u)==kind && slot<count?(int)slot:-1;
}
static struct ole_doc *doc_of(struct w16ui *c,uint32_t handle) {
    int slot=slot_of(handle,1,OLE_DOCS);
    return slot>=0 && docs[slot].ui==c && docs[slot].handle==handle?&docs[slot]:0;
}
static struct ole_object *object_of(struct w16ui *c,uint32_t far) {
    if(!far)return 0;
    for(unsigned i=0;i<OLE_OBJECTS;i++)if(objects[i] && objects[i]->ui==c && objects[i]->far==far)return objects[i];
    return 0;
}
/* A string argument, or 0 with *status set when the pointer is NULL or unreadable. */
static const char *text(struct w16ui *c,struct w16ui_scope *s,uint32_t p,unsigned *status) {
    const char *value=p?w16ui_scope_string(c,s,p,0):0;
    if(!value)*status=OLE_ERROR_ADDRESS;
    return value;
}
static void given_free(struct w16ui *c,struct ole_given *g) {
    if(g->native && g->format==CF_BITMAP16) {
        uintptr_t f=c->ops.resolve?c->ops.resolve(c->opaque,"gdi32.dll","DeleteObject"):0;
        w16ui_forget(c,W16UI_GDI,g->handle);
        if(f)((int (W32API *)(uintptr_t))f)(g->native);
    } else {w16ui_guest_free(c,g->inner);w16ui_guest_free(c,g->handle);}
    *g=(struct ole_given){0};
}
static void object_free(struct w16ui *c,struct ole_object *o) {
    for(unsigned i=0;i<OLE_GIVEN;i++)if(o->given[i].format)given_free(c,&o->given[i]);
    release(c,&o->native);release(c,&o->pres);
    w16ui_guest_free(c,o->block);
    for(unsigned i=0;i<OLE_OBJECTS;i++)if(objects[i]==o)objects[i]=0;
    c->ops.release(c->opaque,o);
}
/* A new object of the document, its OLEOBJECT a fixed guest block: lpvtbl, then the 38 far entries. */
static int object_new(struct w16ui *c,struct w16ui_scope *s,uint32_t doc,uint32_t client,uint32_t name,
                      struct ole_object **out,unsigned *status) {
    *out=0;
    if(!doc_of(c,doc)){*status=OLE_ERROR_HANDLE;return 1;}
    const char *value=name?w16ui_scope_string(c,s,name,0):0;
    if(!value || !*value){*status=OLE_ERROR_NAME;return 1;}
    unsigned slot=0;while(slot<OLE_OBJECTS && objects[slot])slot++;
    if(slot==OLE_OBJECTS){*status=OLE_ERROR_MEMORY;return 1;}
    if(!c->ops.builtin_proc)return w16ui_fail(c,50,"win16-ole-builtin-unbound");
    uint8_t block[4+OLE_SLOTS*4]={0};
    for(unsigned i=0;i<OLE_SLOTS;i++) {
        uint32_t far;
        if(!c->ops.builtin_proc(c->opaque,"OLECLI",vtbl_ordinals[i],&far) || !far)return w16ui_fail(c,127,"win16-ole-vtable-entry");
        put32(block+4+i*4,far);
    }
    struct ole_object *o=c->ops.allocate(c->opaque,sizeof(*o));
    if(!o){*status=OLE_ERROR_MEMORY;return 1;}
    for(unsigned i=0;i<sizeof(*o);i++)((uint8_t *)o)[i]=0;
    uint32_t far,bytes;
    if(!w16ui_guest_alloc(c,0x0040,block,sizeof(block),&o->block) || !c->ops.global_lock(c->opaque,o->block,&far,&bytes)) {
        w16ui_guest_free(c,o->block);c->ops.release(c->opaque,o);return 0;
    }
    c->ops.global_unlock(c->opaque,o->block);   /* GMEM_FIXED: the address stays */
    put32(block,far+4);
    if(!w16ui_write(c,far,block,4)){w16ui_guest_free(c,o->block);c->ops.release(c->opaque,o);return 0;}
    o->ui=c;o->far=far;o->doc=doc;o->client=client;o->update=0;
    copy(o->name,value,sizeof(o->name));
    objects[slot]=o;w16ui_ole1_shutdown_hook=w16ui_ole1_shutdown;
    *out=o;*status=OLE_OK;return 1;
}
/* The object, written to *lplpobj; a failed write takes it back. */
static int object_give(struct w16ui *c,struct ole_object *o,uint32_t target,unsigned *status) {
    if(target && w16ui_write(c,target,&o->far,4))return 1;
    object_free(c,o);*status=OLE_ERROR_ADDRESS;return 1;
}
static void units(struct w16ui *c,int *x,int *y) {
    *x=*y=96;
    uintptr_t g=c->ops.resolve?c->ops.resolve(c->opaque,"user32.dll","GetDC"):0,
              r=c->ops.resolve?c->ops.resolve(c->opaque,"user32.dll","ReleaseDC"):0,
              d=c->ops.resolve?c->ops.resolve(c->opaque,"gdi32.dll","GetDeviceCaps"):0;
    if(!g || !r || !d)return;
    uintptr_t dc=((uintptr_t (W32API *)(uintptr_t))g)(0);if(!dc)return;
    int a=((int (W32API *)(uintptr_t,int))d)(dc,88),b=((int (W32API *)(uintptr_t,int))d)(dc,90);
    ((int (W32API *)(uintptr_t,uintptr_t))r)(0,dc);
    if(a>0)*x=a;
    if(b>0)*y=b;
}
/* v*2540/unit truncated toward zero without a 64-bit division (the PE host links no compiler runtime: __alldiv):
 * v = q*unit + r gives q*2540 + r*2540/unit, |r| < unit (a DPI or 1440 twips per inch). */
static int32_t himetric(int32_t v,int32_t unit){return (v/unit)*2540+(v%unit)*2540/unit;}
/* The extent of a DIB or Bitmap16 presentation in MM_HIMETRIC (the screen's pixels per inch, as OLECLI uses). */
static void picture_extent(struct w16ui *c,struct ole_object *o) {
    int x,y;int32_t w=0,h=0;
    if(o->pformat==CF_DIB16 && o->pres_size>=12) {
        if(get32(o->pres)==12){w=(int16_t)get16(o->pres+4);h=(int16_t)get16(o->pres+6);}
        else if(o->pres_size>=16){w=(int32_t)get32(o->pres+4);h=(int32_t)get32(o->pres+8);}
    } else if(o->pformat==CF_BITMAP16 && o->pres_size>=10){w=(int16_t)get16(o->pres+2);h=(int16_t)get16(o->pres+4);}
    units(c,&x,&y);
    o->width=himetric(w<0?-w:w,x);o->height=himetric(h<0?-h:h,y);
}

/* ------------------------------------------------------------------ OLESTREAM through the caller's Get/Put */
struct ole_stream { struct w16ui *c; uint32_t stream, proc, buffer, count; int counting; };
static int stream_open(struct w16ui *c,uint32_t stream,int put,struct ole_stream *t) {
    uint32_t vtbl=0;uint8_t procs[8];
    *t=(struct ole_stream){c,stream,0,0,0,0};
    if(!stream || !w16ui_read(c,stream,&vtbl,4) || !vtbl || !w16ui_read(c,vtbl,procs,8))return 0;
    t->proc=get32(procs+(put?4:0));
    if(!t->proc)return 0;
    if(!c->ops.temporary || !c->ops.temporary(c->opaque,OLE_CHUNK,&t->buffer)){t->buffer=0;return 0;}
    return 1;
}
static void stream_close(struct ole_stream *t){if(t->buffer)t->c->ops.free_temporary(t->c->opaque,t->buffer);t->buffer=0;}
/* 1 transferred, 0 the stream failed (OLE_ERROR_STREAM), -1 the bridge failed. */
static int stream_io(struct ole_stream *t,void *data,uint32_t n,int put) {
    struct w16ui *c=t->c;uint8_t *p=data;
    if(t->counting){t->count+=n;return 1;}
    while(n) {
        uint32_t chunk=n>OLE_CHUNK?OLE_CHUNK:n,done=0;
        if(put && !w16ui_write(c,t->buffer,p,chunk))return -1;
        uint16_t words[6]={(uint16_t)(t->stream>>16),(uint16_t)t->stream,(uint16_t)(t->buffer>>16),(uint16_t)t->buffer,
                           (uint16_t)(chunk>>16),(uint16_t)chunk};
        if(!c->ops.invoke_words || !c->ops.invoke_words(c->opaque,t->proc,0,words,6,2,&done))return -1;
        if(done!=chunk)return 0;
        if(!put && !w16ui_read(c,t->buffer,p,chunk))return -1;
        p+=chunk;n-=chunk;t->count+=chunk;
    }
    return 1;
}
#define IO(call) do{int io_=(call);if(io_<0)return -1;if(!io_)return OLE_ERROR_STREAM;}while(0)
static int get_long(struct ole_stream *t,uint32_t *v){uint8_t b[4];int r=stream_io(t,b,4,0);*v=get32(b);return r;}
static int put_long(struct ole_stream *t,uint32_t v){uint8_t b[4];put32(b,v);return stream_io(t,b,4,1);}
/* LengthPrefixedAnsiString ([MS-OLEDS] 2.1.4): the length counts the NUL; 0 is the empty string. */
static int get_string(struct ole_stream *t,char *out,unsigned cap) {
    uint32_t n;int r=get_long(t,&n);if(r<=0)return r;
    out[0]=0;
    if(!n)return 1;
    if(n>cap)return 0;
    r=stream_io(t,out,n,0);if(r<=0)return r;
    out[n-1]=0;return 1;
}
static int put_string(struct ole_stream *t,const char *s) {
    uint32_t n=*s?length(s)+1u:0;int r=put_long(t,n);
    return r<=0 || !n?r:stream_io(t,(void *)(uintptr_t)s,n,1);
}
static int get_block(struct ole_stream *t,uint8_t **out,uint32_t n,unsigned *status) {
    *out=0;
    if(!n)return 1;
    if(n>W16UI_TRANSFER_LIMIT){*status=OLE_ERROR_MEMORY;return 2;}
    if(!(*out=t->c->ops.allocate(t->c->opaque,n))){*status=OLE_ERROR_MEMORY;return 2;}
    int r=stream_io(t,*out,n,0);
    if(r<=0){t->c->ops.release(t->c->opaque,*out);*out=0;}
    return r;
}
static const char *standard_name(unsigned format) {
    return format==CF_METAFILEPICT16?"METAFILEPICT":format==CF_DIB16?"DIB":format==CF_BITMAP16?"BITMAP":0;
}
static unsigned standard_format(const char *name) {
    return same(name,"METAFILEPICT")?CF_METAFILEPICT16:same(name,"DIB")?CF_DIB16:same(name,"BITMAP")?CF_BITMAP16:0;
}
/* A standard presentation body after its class name ([MS-OLEDS] 2.2.2): Width, Height (stored negated), the size
 * and the data; a metafile's size counts the 8 reserved bytes (METAFILEPICT16) that precede it. Returns OLE_OK,
 * another OLESTATUS, or -1 for a bridge failure. */
static int load_standard(struct ole_stream *t,struct ole_object *o,unsigned format) {
    uint32_t w,h,size;uint8_t reserved[8];unsigned status=OLE_OK;
    IO(get_long(t,&w));IO(get_long(t,&h));IO(get_long(t,&size));
    if(format==CF_METAFILEPICT16) {
        if(size<8)return OLE_ERROR_STREAM;
        IO(stream_io(t,reserved,8,0));size-=8;
    }
    int r=get_block(t,&o->pres,size,&status);
    if(r==2)return (int)status;
    IO(r);
    o->pformat=size?format:0;o->pres_size=size;
    o->width=(int32_t)w<0?-(int32_t)w:(int32_t)w;o->height=(int32_t)h<0?-(int32_t)h:(int32_t)h;
    return OLE_OK;
}
static int load_presentation(struct ole_stream *t,struct ole_object *o) {
    uint32_t version,format,size,cf;char name[OLE_NAME];unsigned status=OLE_OK;
    IO(get_long(t,&version));IO(get_long(t,&format));
    (void)version;
    if(!format)return OLE_OK;   /* no presentation */
    if(format!=5)return OLE_ERROR_STREAM;
    IO(get_string(t,name,sizeof(name)));
    unsigned standard=standard_format(name);
    if(standard)return load_standard(t,o,standard);
    IO(get_long(t,&cf));   /* GenericPresentationObject: a standard or registered clipboard format */
    if(!cf) {
        char registered[OLE_NAME];uint32_t n;
        IO(get_long(t,&n));
        if(!n || n>sizeof(registered))return OLE_ERROR_STREAM;
        IO(stream_io(t,registered,n,0));registered[n-1]=0;
        struct w16ui *c=t->c;
        CALL("user32.dll",RegisterClipboardFormatA,unsigned,(const char *));
        if(!(cf=RegisterClipboardFormatA(registered)))return OLE_ERROR_FORMAT;
    }
    IO(get_long(t,&size));
    int r=get_block(t,&o->pres,size,&status);
    if(r==2)return (int)status;
    IO(r);
    o->pformat=size?cf:0;o->pres_size=size;return OLE_OK;
}
static int load_object(struct ole_stream *t,struct ole_object *o,int as_static) {
    uint32_t version,format;unsigned status=OLE_OK;
    IO(get_long(t,&version));IO(get_long(t,&format));
    (void)version;
    if(format==OT_STATIC) {   /* the presentation body under the object header: class, extent, size, data */
        char name[OLE_NAME];
        IO(get_string(t,name,sizeof(name)));
        unsigned standard=standard_format(name);
        if(!standard)return OLE_ERROR_STREAM;
        o->type=OT_STATIC;return load_standard(t,o,standard);
    }
    if(format!=OT_LINK && format!=OT_EMBEDDED)return OLE_ERROR_STREAM;
    IO(get_string(t,o->cls,sizeof(o->cls)));IO(get_string(t,o->topic,sizeof(o->topic)));IO(get_string(t,o->item,sizeof(o->item)));
    if(format==OT_EMBEDDED) {
        uint32_t size;IO(get_long(t,&size));
        int r=get_block(t,&o->native,size,&status);
        if(r==2)return (int)status;
        IO(r);
        o->native_size=size;
    } else {
        uint32_t reserved,update;
        IO(get_string(t,o->network,sizeof(o->network)));IO(get_long(t,&reserved));IO(get_long(t,&update));
        o->update=(uint16_t)(update<=3?update:0);
    }
    o->type=(uint8_t)format;
    int r=load_presentation(t,o);
    if(r!=OLE_OK)return r;
    if(as_static) {   /* the "Static" protocol keeps the picture only */
        if(!standard_name(o->pformat))return o->pformat?OLE_ERROR_FORMAT:OLE_ERROR_BLANK;
        release(t->c,&o->native);o->native_size=0;o->type=OT_STATIC;
    }
    return OLE_OK;
}
static int save_standard(struct ole_stream *t,const struct ole_object *o) {
    IO(put_string(t,standard_name(o->pformat)));
    IO(put_long(t,(uint32_t)o->width));IO(put_long(t,(uint32_t)-o->height));
    if(o->pformat==CF_METAFILEPICT16) {   /* METAFILEPICT16 in the reserved words: MM_ANISOTROPIC, the extent, 0 */
        uint8_t reserved[8]={8,0};
        put16(reserved+2,(uint16_t)o->width);put16(reserved+4,(uint16_t)o->height);
        IO(put_long(t,o->pres_size+8u));IO(stream_io(t,reserved,8,1));
    } else IO(put_long(t,o->pres_size));
    IO(stream_io(t,o->pres,o->pres_size,1));
    return OLE_OK;
}
static int save_object(struct ole_stream *t,const struct ole_object *o) {
    IO(put_long(t,0x0501));IO(put_long(t,o->type));
    if(o->type==OT_STATIC)return save_standard(t,o);
    IO(put_string(t,o->cls));IO(put_string(t,o->topic));IO(put_string(t,o->item));
    if(o->type==OT_EMBEDDED){IO(put_long(t,o->native_size));IO(stream_io(t,o->native,o->native_size,1));}
    else {IO(put_string(t,o->network));IO(put_long(t,0));IO(put_long(t,o->update));}
    IO(put_long(t,0x0501));
    if(!o->pformat){IO(put_long(t,0));return OLE_OK;}
    IO(put_long(t,5));
    if(standard_name(o->pformat))return save_standard(t,o);
    IO(put_string(t,o->cls));   /* GenericPresentationObject ([MS-OLEDS] 2.2.3) */
    if(o->pformat>=0xc000u) {
        char registered[OLE_NAME];struct w16ui *c=t->c;
        CALL("user32.dll",GetClipboardFormatNameA,int,(unsigned,char *,int));
        int n=GetClipboardFormatNameA(o->pformat,registered,(int)sizeof(registered));
        if(n<=0 || n>=(int)sizeof(registered))return OLE_ERROR_FORMAT;
        IO(put_long(t,0));IO(put_long(t,(uint32_t)n+1u));IO(stream_io(t,registered,(uint32_t)n+1u,1));
    } else IO(put_long(t,o->pformat));
    IO(put_long(t,o->pres_size));IO(stream_io(t,o->pres,o->pres_size,1));
    return OLE_OK;
}

/* ------------------------------------------------------------------ clipboard (native, the caller has opened it) */
static unsigned format_of(struct w16ui *c,const char *name) {
    uintptr_t f=c->ops.resolve?c->ops.resolve(c->opaque,"user32.dll","RegisterClipboardFormatA"):0;
    return f?((unsigned (W32API *)(const char *))f)(name):0;
}
static int available(struct w16ui *c,unsigned format) {
    uintptr_t f=c->ops.resolve?c->ops.resolve(c->opaque,"user32.dll","IsClipboardFormatAvailable"):0;
    return format && f && ((int (W32API *)(unsigned))f)(format);
}
/* A copy of a clipboard global: 1, 2 when the format is absent, 0 for a bridge failure. */
static int clip_copy(struct w16ui *c,unsigned format,uint8_t **out,uint32_t *size) {
    CALL("user32.dll",GetClipboardData,HANDLE,(unsigned));
    CALL("kernel32.dll",GlobalLock,void *,(HANDLE));
    CALL("kernel32.dll",GlobalUnlock,int,(HANDLE));
    *out=0;*size=0;
    HANDLE h=format?GetClipboardData(format):0;if(!h)return 2;
    uint32_t n=w16ui_native_size(c,(uintptr_t)h);const uint8_t *p=n && n<=W16UI_TRANSFER_LIMIT?GlobalLock(h):0;
    if(!p)return 2;
    *out=duplicate(c,p,n);GlobalUnlock(h);
    if(!*out)return w16ui_fail(c,8,"win16-ole-clipboard-copy");
    *size=n;return 1;
}
/* class\0topic\0item\0\0, the "OwnerLink" and "ObjectLink" data */
static void link_names(struct ole_object *o,const uint8_t *data,uint32_t size) {
    char *fields[3]={o->cls,o->topic,o->item};unsigned caps[3]={OLE_NAME,OLE_PATH,OLE_PATH};uint32_t at=0;
    for(unsigned f=0;f<3;f++) {
        unsigned n=0;
        while(at<size && data[at]){if(n+1<caps[f])fields[f][n++]=(char)data[at];at++;}
        fields[f][n]=0;if(at<size)at++;
    }
}
static int link_data(struct w16ui *c,const struct ole_object *o,uint8_t **out,uint32_t *size) {
    unsigned a=length(o->cls),b=length(o->topic),d=length(o->item);*size=a+b+d+4u;
    if(!(*out=c->ops.allocate(c->opaque,*size)))return 0;
    uint8_t *p=*out;
    for(unsigned i=0;i<=a;i++)*p++=(uint8_t)o->cls[i];
    for(unsigned i=0;i<=b;i++)*p++=(uint8_t)o->topic[i];
    for(unsigned i=0;i<=d;i++)*p++=(uint8_t)o->item[i];
    *p=0;return 1;
}
/* The presentation from the clipboard: the format asked (RENDER_FORMAT) or the first picture of METAFILEPICT, DIB,
 * BITMAP (RENDER_DRAW). 1 taken, 2 none available, 0 bridge failure. */
static int clip_presentation(struct w16ui *c,struct ole_object *o,unsigned render,unsigned asked) {
    static const unsigned order[3]={CF_METAFILEPICT16,CF_DIB16,CF_BITMAP16};
    if(render==RENDER_NONE)return 1;
    for(unsigned i=0;i<3;i++) {
        unsigned format=render==RENDER_FORMAT?asked:order[i];
        if(!available(c,format)){if(render==RENDER_FORMAT)return 2;continue;}
        if(format==CF_METAFILEPICT16) {
            CALL("user32.dll",GetClipboardData,HANDLE,(unsigned));
            CALL("kernel32.dll",GlobalLock,void *,(HANDLE));
            CALL("kernel32.dll",GlobalUnlock,int,(HANDLE));
            CALL("gdi32.dll",GetMetaFileBitsEx,uint32_t,(uint32_t,uint32_t,void *));
            HANDLE h=GetClipboardData(format);const uint8_t *p=h && w16ui_native_size(c,(uintptr_t)h)>=16?GlobalLock(h):0;
            if(!p)return 2;
            int32_t mm=(int32_t)get32(p),x=(int32_t)get32(p+4),y=(int32_t)get32(p+8);uint32_t mf=get32(p+12);
            GlobalUnlock(h);
            uint32_t n=mf?GetMetaFileBitsEx(mf,0,0):0;
            if(!n || n>W16UI_TRANSFER_LIMIT || !(o->pres=c->ops.allocate(c->opaque,n)))return w16ui_fail(c,13,"win16-ole-metafile");
            if(GetMetaFileBitsEx(mf,n,o->pres)!=n){release(c,&o->pres);return w16ui_fail(c,13,"win16-ole-metafile");}
            o->pres_size=n;o->pformat=format;
            /* the extent in MM_HIMETRIC for the isotropic modes, else converted from the mode's own unit */
            int dx,dy;units(c,&dx,&dy);
            if(x<0)x=-x;
            if(y<0)y=-y;
            switch(mm) {
            case 7:case 8:case 3:o->width=x;o->height=y;break;                                  /* MM_(AN)ISOTROPIC, MM_HIMETRIC */
            case 2:o->width=x*10;o->height=y*10;break;                                          /* MM_LOMETRIC */
            case 4:o->width=x*254/10;o->height=y*254/10;break;                                  /* MM_LOENGLISH */
            case 5:o->width=x*254/100;o->height=y*254/100;break;                                /* MM_HIENGLISH */
            case 6:o->width=himetric(x,1440);o->height=himetric(y,1440);break;   /* MM_TWIPS */
            default:o->width=himetric(x,dx);o->height=himetric(y,dy);break;                     /* MM_TEXT */
            }
            return 1;
        }
        if(format==CF_BITMAP16) {
            CALL("user32.dll",GetClipboardData,HANDLE,(unsigned));
            CALL("gdi32.dll",GetObjectA,int,(uintptr_t,int,void *));
            CALL("gdi32.dll",GetBitmapBits,int32_t,(uintptr_t,int32_t,void *));
            struct { int32_t type,width,height,stride; uint16_t planes,bits; void *data; } bm;
            uintptr_t h=(uintptr_t)GetClipboardData(format);
            if(!h || GetObjectA(h,(int)sizeof(bm),&bm)<(int)sizeof(bm) - (int)sizeof(void *) || bm.width<=0 || bm.height<=0 ||
               bm.width>32767 || bm.height>32767)return 2;
            uint32_t bytes=(uint32_t)bm.stride*(uint32_t)bm.height*bm.planes;
            if(!bytes || bytes>W16UI_TRANSFER_LIMIT-10u || !(o->pres=c->ops.allocate(c->opaque,bytes+10u)))return w16ui_fail(c,8,"win16-ole-bitmap");
            put16(o->pres,0);put16(o->pres+2,(uint16_t)bm.width);put16(o->pres+4,(uint16_t)bm.height);
            put16(o->pres+6,(uint16_t)bm.stride);o->pres[8]=(uint8_t)bm.planes;o->pres[9]=(uint8_t)bm.bits;
            if(GetBitmapBits(h,(int32_t)bytes,o->pres+10)<=0){release(c,&o->pres);return w16ui_fail(c,13,"win16-ole-bitmap");}
            o->pres_size=bytes+10u;o->pformat=format;picture_extent(c,o);return 1;
        }
        int r=clip_copy(c,format,&o->pres,&o->pres_size);
        if(r!=1){if(render==RENDER_FORMAT || !r)return r;continue;}
        o->pformat=format;
        if(format==CF_DIB16)picture_extent(c,o);
        return 1;
    }
    return 2;
}
static int clip_put(struct w16ui *c,unsigned format,const void *data,uint32_t size) {
    CALL("kernel32.dll",GlobalAlloc,HANDLE,(unsigned,uint32_t));
    CALL("kernel32.dll",GlobalLock,void *,(HANDLE));
    CALL("kernel32.dll",GlobalUnlock,int,(HANDLE));
    CALL("user32.dll",SetClipboardData,HANDLE,(unsigned,HANDLE));
    HANDLE h=GlobalAlloc(0x2042,size?size:1);uint8_t *p=h?GlobalLock(h):0;
    if(!p){if(h)w16ui_native_free(c,(uintptr_t)h);return 2;}
    for(uint32_t i=0;i<size;i++)p[i]=((const uint8_t *)data)[i];
    GlobalUnlock(h);
    if(!SetClipboardData(format,h)){w16ui_native_free(c,(uintptr_t)h);return 2;}
    return 1;
}
/* The presentation as a native GDI object or block for SetClipboardData: 1, 2 refused, 0 bridge failure. */
static int clip_put_presentation(struct w16ui *c,const struct ole_object *o) {
    if(!o->pformat)return 1;
    if(o->pformat==CF_METAFILEPICT16) {
        CALL("gdi32.dll",SetMetaFileBitsEx,uint32_t,(uint32_t,const uint8_t *));
        CALL("gdi32.dll",DeleteMetaFile,int,(uint32_t));
        uint32_t mf=SetMetaFileBitsEx(o->pres_size,o->pres);if(!mf)return 2;
        uint8_t pict[16];put32(pict,8);put32(pict+4,(uint32_t)o->width);put32(pict+8,(uint32_t)o->height);put32(pict+12,mf);
        int r=clip_put(c,o->pformat,pict,16);
        if(r!=1)DeleteMetaFile(mf);
        return r;
    }
    if(o->pformat==CF_BITMAP16) {
        CALL("gdi32.dll",CreateBitmap,uintptr_t,(int,int,unsigned,unsigned,const void *));
        CALL("gdi32.dll",DeleteObject,int,(uintptr_t));
        CALL("user32.dll",SetClipboardData,HANDLE,(unsigned,HANDLE));
        if(o->pres_size<10)return 2;
        uintptr_t bm=CreateBitmap((int16_t)get16(o->pres+2),(int16_t)get16(o->pres+4),o->pres[8],o->pres[9],o->pres+10);
        if(!bm)return 2;
        if(!SetClipboardData(CF_BITMAP16,(HANDLE)bm)){DeleteObject(bm);return 2;}
        return 1;
    }
    return clip_put(c,o->pformat,o->pres,o->pres_size);
}

/* ------------------------------------------------------------------ drawing */
static unsigned dib_bits_offset(const uint8_t *p,uint32_t size) {
    uint32_t header=get32(p);unsigned bits,colors,entry=4;
    if(header==12){bits=get16(p+10);entry=3;colors=bits<=8?1u<<bits:0;}
    else {
        if(header<40 || size<40)return 0;
        bits=get16(p+14);colors=get32(p+32);
        if(!colors && bits<=8)colors=1u<<bits;
        if(get32(p+16)==3 && header==40)colors+=3;   /* BI_BITFIELDS masks */
    }
    uint64_t offset=(uint64_t)header+(uint64_t)colors*entry;
    return offset<size?(unsigned)offset:0;
}
static int draw(struct w16ui *c,struct ole_object *o,uint16_t hdc,uint32_t bounds,unsigned *status) {
    int16_t r[4];uintptr_t dc;
    if(!o->pformat || !o->pres_size){*status=OLE_ERROR_BLANK;return 1;}
    if(!w16ui_handle32(c,W16UI_DC,hdc,&dc)){*status=OLE_ERROR_HANDLE;return 1;}
    if(!bounds || !w16ui_read(c,bounds,r,8)){*status=OLE_ERROR_ADDRESS;return 1;}
    int x=r[0],y=r[1],w=r[2]-r[0],h=r[3]-r[1];
    *status=OLE_ERROR_DRAW;
    if(o->pformat==CF_METAFILEPICT16) {
        CALL("gdi32.dll",SetMetaFileBitsEx,uint32_t,(uint32_t,const uint8_t *));
        CALL("gdi32.dll",DeleteMetaFile,int,(uint32_t));
        CALL("gdi32.dll",PlayMetaFile,int,(uintptr_t,uint32_t));
        CALL("gdi32.dll",SaveDC,int,(uintptr_t));
        CALL("gdi32.dll",RestoreDC,int,(uintptr_t,int));
        CALL("gdi32.dll",GetObjectType,uint32_t,(uintptr_t));
        CALL("gdi32.dll",LPtoDP,int,(uintptr_t,POINT *,int));
        CALL("gdi32.dll",SetMapMode,int,(uintptr_t,int));
        CALL("gdi32.dll",SetWindowOrgEx,int,(uintptr_t,int,int,POINT *));
        CALL("gdi32.dll",SetWindowExtEx,int,(uintptr_t,int,int,void *));
        CALL("gdi32.dll",SetViewportOrgEx,int,(uintptr_t,int,int,POINT *));
        CALL("gdi32.dll",SetViewportExtEx,int,(uintptr_t,int,int,void *));
        uint32_t mf=SetMetaFileBitsEx(o->pres_size,o->pres);if(!mf){*status=OLE_ERROR_METAFILE;return 1;}
        int saved=SaveDC(dc),ok;
        if(GetObjectType(dc)==4)ok=PlayMetaFile(dc,mf);   /* OBJ_METADC: the records go into the caller's metafile */
        else {
            /* The picture fills the bounds: MM_ANISOTROPIC, the window its extent (the metafile's own SetWindowExt
             * and SetWindowOrg records take precedence), the viewport the bounds in device units. */
            POINT p[2]={{x,y},{x+w,y+h}};LPtoDP(dc,p,2);
            SetMapMode(dc,8);SetWindowOrgEx(dc,0,0,0);
            SetWindowExtEx(dc,o->width>0?o->width:1,o->height>0?o->height:1,0);
            SetViewportOrgEx(dc,p[0].x,p[0].y,0);SetViewportExtEx(dc,p[1].x-p[0].x,p[1].y-p[0].y,0);
            ok=PlayMetaFile(dc,mf);
        }
        if(saved)RestoreDC(dc,saved);
        DeleteMetaFile(mf);
        if(ok)*status=OLE_OK;
        return 1;
    }
    if(o->pformat==CF_DIB16) {
        CALL("gdi32.dll",StretchDIBits,int,(uintptr_t,int,int,int,int,int,int,int,int,const void *,const void *,unsigned,uint32_t));
        unsigned offset=o->pres_size>=12?dib_bits_offset(o->pres,o->pres_size):0;
        if(!offset){*status=OLE_ERROR_DRAW;return 1;}
        int32_t bw,bh;
        if(get32(o->pres)==12){bw=(int16_t)get16(o->pres+4);bh=(int16_t)get16(o->pres+6);}
        else {bw=(int32_t)get32(o->pres+4);bh=(int32_t)get32(o->pres+8);}
        if(bh<0)bh=-bh;
        if(StretchDIBits(dc,x,y,w,h,0,0,bw,bh,o->pres+offset,o->pres,0,0x00cc0020u)!=0)*status=OLE_OK;   /* GDI_ERROR is 0 rows here */
        return 1;
    }
    if(o->pformat==CF_BITMAP16) {
        CALL("gdi32.dll",CreateBitmap,uintptr_t,(int,int,unsigned,unsigned,const void *));
        CALL("gdi32.dll",CreateCompatibleDC,uintptr_t,(uintptr_t));
        CALL("gdi32.dll",SelectObject,uintptr_t,(uintptr_t,uintptr_t));
        CALL("gdi32.dll",StretchBlt,int,(uintptr_t,int,int,int,int,uintptr_t,int,int,int,int,uint32_t));
        CALL("gdi32.dll",DeleteDC,int,(uintptr_t));
        CALL("gdi32.dll",DeleteObject,int,(uintptr_t));
        if(o->pres_size<10)return 1;
        int bw=(int16_t)get16(o->pres+2),bh=(int16_t)get16(o->pres+4);
        uintptr_t bm=CreateBitmap(bw,bh,o->pres[8],o->pres[9],o->pres+10),memory=bm?CreateCompatibleDC(dc):0;
        if(memory) {
            uintptr_t old=SelectObject(memory,bm);
            if(StretchBlt(dc,x,y,w,h,memory,0,0,bw,bh,0x00cc0020u))*status=OLE_OK;
            SelectObject(memory,old);DeleteDC(memory);
        }
        if(bm)DeleteObject(bm);
        return 1;
    }
    *status=OLE_ERROR_GENERIC;   /* a generic presentation has no drawing */
    return 1;
}

/* ------------------------------------------------------------------ OleGetData */
static struct ole_given *given_slot(struct w16ui *c,struct ole_object *o,unsigned format) {
    for(unsigned i=0;i<OLE_GIVEN;i++)if(o->given[i].format==format){given_free(c,&o->given[i]);return &o->given[i];}
    for(unsigned i=0;i<OLE_GIVEN;i++)if(!o->given[i].format)return &o->given[i];
    given_free(c,&o->given[0]);return &o->given[0];
}
static int get_data(struct w16ui *c,struct ole_object *o,unsigned format,uint32_t target,unsigned *status) {
    unsigned native_cf=format_of(c,"Native"),owner=format_of(c,"OwnerLink"),object_link=format_of(c,"ObjectLink");
    uint8_t *data=0;uint32_t size=0;uint16_t h=0;
    *status=OLE_OK;
    if(!target){*status=OLE_ERROR_ADDRESS;return 1;}
    if(format && format==native_cf && o->type!=OT_STATIC) {
        if(!o->native_size){*status=OLE_ERROR_BLANK;return 1;}
        if(!w16ui_guest_alloc(c,0x2042,o->native,o->native_size,&h))return 0;
    } else if(format && ((format==owner && o->type!=OT_STATIC) || (format==object_link && o->type==OT_LINK))) {
        if(!link_data(c,o,&data,&size))return w16ui_fail(c,8,"win16-ole-link-data");
        int ok=w16ui_guest_alloc(c,0x2042,data,size,&h);release(c,&data);
        if(!ok)return 0;
    } else if(format && format==o->pformat) {
        struct ole_given *g=given_slot(c,o,format);
        if(format==CF_METAFILEPICT16) {
            uint16_t inner;uint8_t pict[8];
            if(!w16ui_guest_alloc(c,0x2002,o->pres,o->pres_size,&inner))return 0;
            put16(pict,8);put16(pict+2,(uint16_t)o->width);put16(pict+4,(uint16_t)o->height);put16(pict+6,inner);
            if(!w16ui_guest_alloc(c,0x2042,pict,8,&h)){w16ui_guest_free(c,inner);return 0;}
            g->inner=inner;
        } else if(format==CF_BITMAP16) {
            CALL("gdi32.dll",CreateBitmap,uintptr_t,(int,int,unsigned,unsigned,const void *));
            CALL("gdi32.dll",DeleteObject,int,(uintptr_t));
            uintptr_t bm=o->pres_size>=10?CreateBitmap((int16_t)get16(o->pres+2),(int16_t)get16(o->pres+4),o->pres[8],o->pres[9],o->pres+10):0;
            if(!bm){*status=OLE_ERROR_MEMORY;return 1;}
            if(!w16ui_handle16(c,W16UI_GDI,bm,&h)){DeleteObject(bm);return 0;}
            g->native=bm;
        } else if(!w16ui_guest_alloc(c,0x2042,o->pres,o->pres_size,&h))return 0;
        g->format=format;g->handle=h;
        if(!w16ui_write(c,target,&h,2)){given_free(c,g);*status=OLE_ERROR_ADDRESS;}
        return 1;
    } else {*status=OLE_ERROR_FORMAT;return 1;}
    struct ole_given *g=given_slot(c,o,format);g->format=format;g->handle=h;
    if(!w16ui_write(c,target,&h,2)){given_free(c,g);*status=OLE_ERROR_ADDRESS;}
    return 1;
}
static unsigned next_format(struct w16ui *c,const struct ole_object *o,unsigned after) {
    unsigned list[4],n=0;
    if(o->type==OT_EMBEDDED){list[n++]=format_of(c,"Native");list[n++]=format_of(c,"OwnerLink");}
    if(o->type==OT_LINK){list[n++]=format_of(c,"ObjectLink");list[n++]=format_of(c,"OwnerLink");}
    if(o->pformat)list[n++]=o->pformat;
    if(!after)return n?list[0]:0;
    for(unsigned i=0;i+1<n;i++)if(list[i]==after)return list[i+1];
    return 0;
}
/* HKEY_CLASSES_ROOT\<class>\protocol\StdFileEditing\server (the Windows 3.1 registration database) */
static int server_status(struct w16ui *c,const char *cls,unsigned *status) {
    char key[OLE_NAME+40],value[OLE_PATH];int32_t n=(int32_t)sizeof(value);unsigned at=0;
    *status=OLE_ERROR_CLASS;
    if(!cls || !*cls)return 1;
    for(unsigned i=0;cls[i] && at<OLE_NAME;i++)key[at++]=cls[i];
    const char *tail="\\protocol\\StdFileEditing\\server";for(unsigned i=0;tail[i];i++)key[at++]=tail[i];
    key[at]=0;
    CALL("advapi32.dll",RegQueryValueA,int32_t,(uint32_t,const char *,char *,int32_t *));
    if(!RegQueryValueA(0x80000000u,key,value,&n) && n>1)*status=OLE_ERROR_LAUNCH;
    return 1;
}
/* The class HKEY_CLASSES_ROOT\.<extension> names for a file (Windows 3.1 REG.DAT, as File Manager's associations). */
static int file_class(struct w16ui *c,struct w16ui_scope *s,uint32_t file,char cls[OLE_NAME]) {
    const char *name=file?w16ui_scope_string(c,s,file,0):0,*dot=0;
    cls[0]=0;
    if(!name)return 1;
    for(const char *p=name;*p;p++){if(*p=='.')dot=p;else if(*p=='\\' || *p=='/' || *p==':')dot=0;}
    if(!dot || length(dot)>16)return 1;
    int32_t n=OLE_NAME;
    CALL("advapi32.dll",RegQueryValueA,int32_t,(uint32_t,const char *,char *,int32_t *));
    if(RegQueryValueA(0x80000000u,dot,cls,&n) || n<=1)cls[0]=0;
    cls[OLE_NAME-1]=0;
    return 1;
}
static int object_copy(struct w16ui *c,const struct ole_object *from,struct ole_object *to) {
    to->type=from->type;to->update=from->update;to->pformat=from->pformat;to->width=from->width;to->height=from->height;
    for(unsigned i=0;i<4;i++)to->bounds[i]=from->bounds[i];
    copy(to->cls,from->cls,OLE_NAME);copy(to->topic,from->topic,OLE_PATH);copy(to->item,from->item,OLE_PATH);
    copy(to->network,from->network,OLE_PATH);
    if(from->native_size && !(to->native=duplicate(c,from->native,from->native_size)))return 0;
    to->native_size=from->native_size;
    if(from->pres_size && !(to->pres=duplicate(c,from->pres,from->pres_size)))return 0;
    to->pres_size=from->pres_size;return 1;
}
static int bytes_equal(const uint8_t *a,uint32_t an,const uint8_t *b,uint32_t bn) {
    if(an!=bn)return 0;
    for(uint32_t i=0;i<an;i++)if(a[i]!=b[i])return 0;
    return 1;
}

/* ------------------------------------------------------------------ OLECLI */
static int client_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    unsigned status=OLE_OK;struct ole_object *o=0,*n=0;
    switch(e->ordinal) {
    case 41: {   /* OleRegisterClientDoc(class, document, reserved, LHCLIENTDOC FAR *) */
        const char *cls=text(c,s,a[0],&status),*name=cls?text(c,s,a[1],&status):0;
        if(!name)break;
        if(!a[3]){status=OLE_ERROR_ADDRESS;break;}
        unsigned slot=0;while(slot<OLE_DOCS && docs[slot].ui)slot++;
        if(slot==OLE_DOCS){status=OLE_ERROR_MEMORY;break;}
        uint32_t handle=handle_new(1,slot);
        if(!w16ui_write(c,a[3],&handle,4)){status=OLE_ERROR_ADDRESS;break;}
        docs[slot].ui=c;docs[slot].handle=handle;copy(docs[slot].cls,cls,OLE_NAME);copy(docs[slot].name,name,OLE_PATH);
        w16ui_ole1_shutdown_hook=w16ui_ole1_shutdown;break;
    }
    case 42: {   /* OleRevokeClientDoc: OLE_ERROR_NOT_EMPTY while objects remain */
        struct ole_doc *d=doc_of(c,a[0]);if(!d){status=OLE_ERROR_HANDLE;break;}
        for(unsigned i=0;i<OLE_OBJECTS;i++)if(objects[i] && objects[i]->ui==c && objects[i]->doc==a[0]){status=OLE_ERROR_NOT_EMPTY;break;}
        if(status==OLE_OK)*d=(struct ole_doc){0};
        break;
    }
    case 43: {   /* OleRenameClientDoc */
        struct ole_doc *d=doc_of(c,a[0]);const char *name=d?text(c,s,a[1],&status):0;
        if(!d)status=OLE_ERROR_HANDLE;
        else if(name)copy(d->name,name,OLE_PATH);
        break;
    }
    case 44: case 45: if(!doc_of(c,a[0]))status=OLE_ERROR_HANDLE;break;   /* OleRevertClientDoc, OleSavedClientDoc */
    case 47: {   /* OleEnumObjects(doc, LPOLEOBJECT FAR *): the object after *lplpobj, NULL at the end */
        uint32_t current;
        if(!doc_of(c,a[0])){status=OLE_ERROR_HANDLE;break;}
        if(!a[1] || !w16ui_read(c,a[1],&current,4)){status=OLE_ERROR_ADDRESS;break;}
        int seen=!current;uint32_t next=0;
        if(current && (!(o=object_of(c,current)) || o->doc!=a[0])){status=OLE_ERROR_OBJECT;break;}
        for(unsigned i=0;i<OLE_OBJECTS && !next;i++)if(objects[i] && objects[i]->ui==c && objects[i]->doc==a[0]) {
            if(seen)next=objects[i]->far;
            else if(objects[i]->far==current)seen=1;
        }
        if(!w16ui_write(c,a[1],&next,4))status=OLE_ERROR_ADDRESS;
        break;
    }
    case 9: case 10: {   /* OleQueryLinkFromClip / OleQueryCreateFromClip(protocol, render, format) */
        const char *protocol=text(c,s,a[0],&status);if(!protocol)break;
        unsigned render=(uint16_t)a[1],format=(uint16_t)a[2];
        if(render>RENDER_FORMAT){status=OLE_ERROR_OPTION;break;}
        int stdfile=same(protocol,"StdFileEditing"),stat=same(protocol,"Static");
        if(!stdfile && !(stat && e->ordinal==10)){status=OLE_ERROR_PROTOCOL;break;}
        int picture=render==RENDER_FORMAT?available(c,format):render==RENDER_NONE ||
            available(c,CF_METAFILEPICT16) || available(c,CF_DIB16) || available(c,CF_BITMAP16);
        if(stat)status=picture && render!=RENDER_NONE?OLE_OK:OLE_ERROR_FORMAT;
        else if(e->ordinal==9)status=available(c,format_of(c,"ObjectLink")) && picture?OLE_OK:OLE_ERROR_FORMAT;
        else status=available(c,format_of(c,"Native")) && available(c,format_of(c,"OwnerLink")) && picture?OLE_OK:OLE_ERROR_FORMAT;
        break;
    }
    case 11: case 12: {   /* OleCreateLinkFromClip / OleCreateFromClip(protocol, client, doc, name, lplpobj, render, format) */
        const char *protocol=text(c,s,a[0],&status);if(!protocol)break;
        unsigned render=(uint16_t)a[5],format=(uint16_t)a[6];
        if(render>RENDER_FORMAT){status=OLE_ERROR_OPTION;break;}
        int stat=same(protocol,"Static");
        if(!same(protocol,"StdFileEditing") && !(stat && e->ordinal==12)){status=OLE_ERROR_PROTOCOL;break;}
        if(!object_new(c,s,a[2],a[1],a[3],&o,&status))return 0;
        if(!o)break;
        uint8_t *data=0;uint32_t size=0;int r;
        if(stat)o->type=OT_STATIC;
        else {
            unsigned link=format_of(c,e->ordinal==11?"ObjectLink":"OwnerLink");
            if((r=clip_copy(c,link,&data,&size))!=1){object_free(c,o);if(!r)return 0;status=OLE_ERROR_FORMAT;break;}
            link_names(o,data,size);release(c,&data);
            o->type=e->ordinal==11?OT_LINK:OT_EMBEDDED;
            if(e->ordinal==12 && (r=clip_copy(c,format_of(c,"Native"),&o->native,&o->native_size))!=1) {
                object_free(c,o);if(!r)return 0;status=OLE_ERROR_FORMAT;break;
            }
        }
        if((r=clip_presentation(c,o,render,format))!=1 || (stat && !o->pformat)){object_free(c,o);if(!r)return 0;status=OLE_ERROR_FORMAT;break;}
        o->method=(uint8_t)(e->ordinal==11?OLE_LNKPASTE:OLE_EMBPASTE);
        object_give(c,o,a[4],&status);break;
    }
    case 4: {   /* OleLoadFromStream(stream, protocol, client, doc, name, lplpobj) */
        const char *protocol=text(c,s,a[1],&status);if(!protocol)break;
        int stat=same(protocol,"Static");
        if(!stat && !same(protocol,"StdFileEditing")){status=OLE_ERROR_PROTOCOL;break;}
        if(!object_new(c,s,a[3],a[2],a[4],&o,&status))return 0;
        if(!o)break;
        struct ole_stream t;
        if(!stream_open(c,a[0],0,&t)){stream_close(&t);object_free(c,o);status=OLE_ERROR_STREAM;break;}
        int r=load_object(&t,o,stat);stream_close(&t);
        if(r<0){object_free(c,o);return 0;}
        if(r!=OLE_OK){object_free(c,o);status=(unsigned)r;break;}
        o->method=OLE_LOADFROMSTREAM;object_give(c,o,a[5],&status);break;
    }
    case 59: *out=0x00002001u;return 1;   /* OleQueryClientVersion: Windows 98 SE OLECLI.DLL DS:00FAh */
    case 60: {   /* OleIsDcMeta (Wine: GetObjectType == OBJ_METADC) */
        uintptr_t dc;CALL("gdi32.dll",GetObjectType,uint32_t,(uintptr_t));
        *out=w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&dc) && GetObjectType(dc)==4;return 1;
    }
    case 33: case 34: case 38: case 39: case 58: {   /* creating with a server: OleCreateFromTemplate, OleCreate,
        OleCreateFromFile, OleCreateLinkFromFile, OleCreateInvisible */
        unsigned doc_arg=e->ordinal==38?4:e->ordinal==39?5:3;
        const char *protocol=text(c,s,a[0],&status);if(!protocol)break;
        if(!same(protocol,"StdFileEditing")){status=OLE_ERROR_PROTOCOL;break;}
        if(!doc_of(c,a[doc_arg])){status=OLE_ERROR_HANDLE;break;}
        /* the class named, else the one registered for the file's extension (the template's for OleCreateFromTemplate) */
        char cls[OLE_NAME];cls[0]=0;
        if(e->ordinal!=33 && a[2]){const char *named=text(c,s,a[2],&status);if(!named)break;copy(cls,named,OLE_NAME);}
        if(!cls[0] && e->ordinal!=34 && e->ordinal!=58 && !file_class(c,s,a[e->ordinal==33?2:3],cls))return 0;
        if(!server_status(c,cls,&status))return 0;
        break;
    }
    case 55: status=OLE_ERROR_HANDLE;break;   /* OleUnlockServer: no OleLockServer handle exists */
    default: {
        if(!(o=object_of(c,a[0]))){status=OLE_ERROR_OBJECT;break;}
        switch(e->ordinal) {
        case 2: case 40: o->method=OLE_DELETE;object_free(c,o);break;   /* OleDelete, OleRelease */
        case 3: {   /* OleSaveToStream */
            struct ole_stream t;
            if(!stream_open(c,a[1],1,&t)){stream_close(&t);status=OLE_ERROR_STREAM;break;}
            int r=save_object(&t,o);stream_close(&t);
            if(r<0)return 0;
            status=(unsigned)r;break;
        }
        case 56: {   /* OleQuerySize: the bytes OleSaveToStream writes */
            struct ole_stream t={c,0,0,0,0,1};
            int r=save_object(&t,o);if(r<0)return 0;
            if(r!=OLE_OK){status=(unsigned)r;break;}
            if(!o->native_size && !o->pres_size){status=OLE_ERROR_BLANK;break;}
            if(!a[1] || !w16ui_write(c,a[1],&t.count,4))status=OLE_ERROR_ADDRESS;
            break;
        }
        case 6: {   /* OleClone(obj, client, doc, name, lplpobj) */
            if(!object_new(c,s,a[2],a[1],a[3],&n,&status))return 0;
            if(!n)break;
            if(!object_copy(c,o,n)){object_free(c,n);status=OLE_ERROR_MEMORY;break;}
            object_give(c,n,a[4],&status);break;
        }
        case 32: {   /* OleObjectConvert(obj, "Static", client, doc, name, lplpobj) */
            const char *protocol=text(c,s,a[1],&status);if(!protocol)break;
            if(!same(protocol,"Static")){status=OLE_ERROR_PROTOCOL;break;}
            if(!standard_name(o->pformat)){status=o->pformat?OLE_ERROR_FORMAT:OLE_ERROR_BLANK;break;}
            if(!object_new(c,s,a[3],a[2],a[4],&n,&status))return 0;
            if(!n)break;
            if(!object_copy(c,o,n)){object_free(c,n);status=OLE_ERROR_MEMORY;break;}
            release(c,&n->native);n->native_size=0;n->type=OT_STATIC;n->cls[0]=n->topic[0]=n->item[0]=n->network[0]=0;
            object_give(c,n,a[5],&status);break;
        }
        case 8: {   /* OleEqual */
            struct ole_object *b=object_of(c,a[1]);if(!b){status=OLE_ERROR_OBJECT;break;}
            int equal=o->type==b->type && same(o->cls,b->cls);
            if(equal && o->type==OT_LINK)equal=same(o->topic,b->topic) && same(o->item,b->item);
            else if(equal && o->type==OT_EMBEDDED)equal=bytes_equal(o->native,o->native_size,b->native,b->native_size);
            else if(equal)equal=o->pformat==b->pformat && bytes_equal(o->pres,o->pres_size,b->pres,b->pres_size);
            status=equal?OLE_OK:OLE_ERROR_NOT_EQUAL;break;
        }
        case 13: {   /* OleCopyToClipboard (the caller opened and emptied the clipboard) */
            uint8_t *data=0;uint32_t size=0;int r=1;
            if(o->type==OT_EMBEDDED) {
                r=clip_put(c,format_of(c,"Native"),o->native,o->native_size);
                if(r==1){if(!link_data(c,o,&data,&size))return 0;r=clip_put(c,format_of(c,"OwnerLink"),data,size);}
            } else if(o->type==OT_LINK) {
                if(!link_data(c,o,&data,&size))return 0;
                r=clip_put(c,format_of(c,"ObjectLink"),data,size);
                if(r==1)r=clip_put(c,format_of(c,"OwnerLink"),data,size);
            }
            release(c,&data);
            if(r==1)r=clip_put_presentation(c,o);
            if(!r)return 0;
            status=r==1?OLE_OK:OLE_ERROR_CLIPBOARD;break;
        }
        case 14: {   /* OleQueryType */
            uint32_t type=o->type;
            if(!a[1] || !w16ui_write(c,a[1],&type,4))status=OLE_ERROR_ADDRESS;
            break;
        }
        case 15: {   /* OleSetHostNames: embedded objects only */
            if(o->type!=OT_EMBEDDED){status=o->type==OT_STATIC?OLE_ERROR_STATIC:OLE_ERROR_OBJECT;break;}
            const char *client=text(c,s,a[1],&status),*name=client?text(c,s,a[2],&status):0;
            if(name){copy(o->host[0],client,OLE_NAME);copy(o->host[1],name,OLE_NAME);}
            break;
        }
        case 16: case 49: if(o->type==OT_STATIC)status=OLE_ERROR_STATIC;break;   /* OleSetTargetDevice, OleSetColorScheme:
            kept by the server when it next opens the object; static objects have neither */
        case 17: {   /* OleSetBounds */
            if(o->type==OT_STATIC){status=OLE_ERROR_STATIC;break;}
            if(!a[1] || !w16ui_read(c,a[1],o->bounds,8))status=OLE_ERROR_ADDRESS;
            break;
        }
        case 18: {   /* OleQueryBounds: MM_HIMETRIC, y upward (the stored negated height) */
            int16_t r[4]={0,0,(int16_t)o->width,(int16_t)-o->height};
            if(!o->pformat){status=OLE_ERROR_BLANK;break;}
            if(!a[1] || !w16ui_write(c,a[1],r,8))status=OLE_ERROR_ADDRESS;
            break;
        }
        case 19: if(!draw(c,o,(uint16_t)a[1],a[2],&status))return 0;break;   /* OleDraw(obj, hdc, bounds, wbounds, hdcFormat) */
        case 20: status=o->type==OT_STATIC?OLE_ERROR_STATIC:OLE_ERROR_NOT_OPEN;break;   /* OleQueryOpen */
        case 21: case 22: case 201: case 217:   /* OleActivate, OleUpdate, Show, DoVerb */
            if(o->type==OT_STATIC){status=OLE_ERROR_STATIC;break;}
            o->method=(uint8_t)(e->ordinal==22?OLE_UPDATE:e->ordinal==201?OLE_SHOW:OLE_ACTIVATE);
            if(!server_status(c,o->cls,&status))return 0;
            break;
        case 23: case 7: case 209: case 54:   /* OleReconnect, OleCopyFromLink, LeCopyFromLink, OleLockServer */
            if(o->type!=OT_LINK && e->ordinal!=54){status=o->type==OT_STATIC?OLE_ERROR_STATIC:OLE_ERROR_NOT_LINK;break;}
            if(o->type==OT_STATIC){status=OLE_ERROR_STATIC;break;}
            o->method=(uint8_t)(e->ordinal==23?OLE_RECONNECT:e->ordinal==54?OLE_OTHER:OLE_COPYFROMLNK);
            if(!server_status(c,o->cls,&status))return 0;
            break;
        case 24: {   /* OleGetLinkUpdateOptions */
            if(o->type!=OT_LINK){status=OLE_ERROR_OBJECT;break;}
            if(!a[1] || !w16ui_write(c,a[1],&o->update,2))status=OLE_ERROR_ADDRESS;
            break;
        }
        case 25:   /* OleSetLinkUpdateOptions */
            if(o->type!=OT_LINK){status=OLE_ERROR_OBJECT;break;}
            if((uint16_t)a[1]>3){status=OLE_ERROR_OPTION;break;}
            o->update=(uint16_t)a[1];o->method=OLE_SETUPDATEOPTIONS;break;
        case 26: *out=next_format(c,o,(uint16_t)a[1]);return 1;   /* OleEnumFormats */
        case 27: o->method=OLE_CLOSE;break;   /* OleClose: no server holds it open */
        case 28: if(!get_data(c,o,(uint16_t)a[1],a[2],&status))return 0;break;   /* OleGetData */
        case 29:   /* OleSetData: the data goes to the object's server */
            if(o->type==OT_STATIC){status=OLE_ERROR_STATIC;break;}
            o->method=OLE_SETDATA;
            if(!server_status(c,o->cls,&status))return 0;
            break;
        case 30: {   /* OleQueryProtocol: the object for a protocol it speaks, else NULL */
            const char *protocol=text(c,s,a[1],&status);
            *out=protocol && ((o->type==OT_STATIC && same(protocol,"Static")) || (o->type!=OT_STATIC && same(protocol,"StdFileEditing")))?o->far:0;
            return 1;
        }
        case 31: case 35: break;   /* OleQueryOutOfDate, OleQueryReleaseStatus: nothing pending */
        case 36: break;            /* OleQueryReleaseError: the last operation completed (OLE_OK) */
        case 37: *out=o->method;return 1;   /* OleQueryReleaseMethod */
        case 46: {   /* OleRename */
            const char *name=text(c,s,a[1],&status);
            if(name){if(!*name)status=OLE_ERROR_NAME;else copy(o->name,name,OLE_NAME);}
            break;
        }
        case 48: {   /* OleQueryName(obj, buffer, UINT FAR *size): at most size-1 characters and a NUL; the size
            becomes the characters copied */
            uint16_t cap;
            if(!a[1] || !a[2] || !w16ui_read(c,a[2],&cap,2)){status=OLE_ERROR_ADDRESS;break;}
            unsigned n=length(o->name);
            if(!cap){status=OLE_ERROR_SIZE;break;}
            if(n>cap-1u)n=cap-1u;
            char zero=0;uint16_t copied=(uint16_t)n;
            if(!w16ui_write(c,a[1],o->name,n) || !w16ui_write(c,a[1]+n,&zero,1) || !w16ui_write(c,a[2],&copied,2))status=OLE_ERROR_ADDRESS;
            break;
        }
        case 50: case 57:   /* OleRequestData, OleExecute: only on an open object */
            status=o->type==OT_STATIC?OLE_ERROR_STATIC:OLE_ERROR_NOT_OPEN;
            o->method=(uint8_t)(e->ordinal==50?OLE_REQUESTDATA:OLE_OTHER);break;
        case 229: {   /* ObjectLong(obj, flags, LONG FAR *): OF_SET 1, OF_GET 2 (the handler's private long) */
            int32_t value;
            if(!a[2] || !w16ui_read(c,a[2],&value,4)){status=OLE_ERROR_ADDRESS;break;}
            int32_t old=o->user;
            if(a[1]&1u)o->user=value;
            if((a[1]&2u) && !w16ui_write(c,a[2],&old,4))status=OLE_ERROR_ADDRESS;
            break;
        }
        default: return w16ui_fail(c,50,"win16-olecli-export");
        }
    }
    }
    *out=status;return 1;
}

/* ------------------------------------------------------------------ OLESVR */
static struct ole_server *server_of(struct w16ui *c,uint32_t handle) {
    int slot=slot_of(handle,2,OLE_SERVERS);
    return slot>=0 && servers[slot].ui==c && servers[slot].handle==handle?&servers[slot]:0;
}
static struct ole_server_doc *server_doc_of(struct w16ui *c,uint32_t handle) {
    int slot=slot_of(handle,3,OLE_SERVER_DOCS);
    return slot>=0 && server_docs[slot].ui==c && server_docs[slot].handle==handle?&server_docs[slot]:0;
}
/* The Release method (vtable index 5 of OLESERVERVTBL and OLESERVERDOCVTBL) of a 16-bit server or document. */
static int call_release(struct w16ui *c,uint32_t object) {
    uint32_t vtbl,proc,result;
    if(!object || !w16ui_read(c,object,&vtbl,4) || !vtbl || !w16ui_read(c,vtbl+20,&proc,4) || !proc)return 1;
    uint16_t words[2]={(uint16_t)(object>>16),(uint16_t)object};
    return c->ops.invoke_words && c->ops.invoke_words(c->opaque,proc,0,words,2,1,&result);
}
static int server_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    unsigned status=OLE_OK;
    switch(e->ordinal) {
    case 2: {   /* OleRegisterServer(class, LPOLESERVER, LHSERVER FAR *, instance, OLE_SERVER_USE) */
        const char *cls=text(c,s,a[0],&status);if(!cls)break;
        if(!a[1] || !a[2]){status=OLE_ERROR_ADDRESS;break;}
        if((uint16_t)a[4]>1){status=OLE_ERROR_OPTION;break;}
        unsigned slot=0;while(slot<OLE_SERVERS && servers[slot].ui)slot++;
        if(slot==OLE_SERVERS){status=OLE_ERROR_MEMORY;break;}
        uint32_t handle=handle_new(2,slot);
        if(!w16ui_write(c,a[2],&handle,4)){status=OLE_ERROR_ADDRESS;break;}
        servers[slot]=(struct ole_server){c,handle,a[1],(uint16_t)a[3],(uint16_t)a[4],0,{0}};
        copy(servers[slot].cls,cls,OLE_NAME);
        w16ui_ole1_shutdown_hook=w16ui_ole1_shutdown;break;
    }
    case 3: {   /* OleRevokeServer: its documents, then the server, each told through its Release method */
        struct ole_server *v=server_of(c,a[0]);if(!v){status=OLE_ERROR_HANDLE;break;}
        for(unsigned i=0;i<OLE_SERVER_DOCS;i++)if(server_docs[i].ui==c && server_docs[i].server==a[0]) {
            uint32_t doc=server_docs[i].doc;server_docs[i]=(struct ole_server_doc){0};
            if(!call_release(c,doc))return 0;
        }
        uint32_t server=v->server;*v=(struct ole_server){0};
        if(!call_release(c,server))return 0;
        break;
    }
    case 4: case 5: {   /* OleBlockServer; OleUnblockServer(handle, BOOL FAR *): no client request is queued */
        struct ole_server *v=server_of(c,a[0]);if(!v){status=OLE_ERROR_HANDLE;break;}
        if(e->ordinal==4){v->blocked=1;break;}
        uint16_t none=0;
        if(!a[1] || !w16ui_write(c,a[1],&none,2)){status=OLE_ERROR_ADDRESS;break;}
        v->blocked=0;break;
    }
    case 6: {   /* OleRegisterServerDoc(server, document name, LPOLESERVERDOC, LHSERVERDOC FAR *) */
        if(!server_of(c,a[0])){status=OLE_ERROR_HANDLE;break;}
        const char *name=text(c,s,a[1],&status);if(!name)break;
        if(!a[2] || !a[3]){status=OLE_ERROR_ADDRESS;break;}
        unsigned slot=0;while(slot<OLE_SERVER_DOCS && server_docs[slot].ui)slot++;
        if(slot==OLE_SERVER_DOCS){status=OLE_ERROR_MEMORY;break;}
        uint32_t handle=handle_new(3,slot);
        if(!w16ui_write(c,a[3],&handle,4)){status=OLE_ERROR_ADDRESS;break;}
        server_docs[slot]=(struct ole_server_doc){c,handle,a[0],a[2],{0}};copy(server_docs[slot].name,name,OLE_PATH);
        break;
    }
    case 7: {   /* OleRevokeServerDoc */
        struct ole_server_doc *d=server_doc_of(c,a[0]);if(!d){status=OLE_ERROR_HANDLE;break;}
        uint32_t doc=d->doc;*d=(struct ole_server_doc){0};
        if(!call_release(c,doc))return 0;
        break;
    }
    case 8: {   /* OleRenameServerDoc */
        struct ole_server_doc *d=server_doc_of(c,a[0]);if(!d){status=OLE_ERROR_HANDLE;break;}
        const char *name=text(c,s,a[1],&status);
        if(name)copy(d->name,name,OLE_PATH);
        break;
    }
    case 9: case 10: if(!server_doc_of(c,a[0]))status=OLE_ERROR_HANDLE;break;   /* OleRevertServerDoc, OleSavedServerDoc */
    case 11: if(!a[0])status=OLE_ERROR_ADDRESS;break;   /* OleRevokeObject: no client is connected to an object */
    case 12: *out=0x00001001u;return 1;   /* OleQueryServerVersion: Windows 98 SE OLESVR.DLL MOV AX,1001h / CWD */
    default: return w16ui_fail(c,50,"win16-olesvr-export");
    }
    *out=status;return 1;
}

int w16ui_ole1_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    *out=0;
    return e->module[3]=='C'?client_export(c,e,a,s,out):server_export(c,e,a,s,out);
}
/* The group's records go with it; its guest blocks went with its tasks. */
void w16ui_ole1_shutdown(struct w16ui *c) {
    for(unsigned i=0;i<OLE_OBJECTS;i++)if(objects[i] && objects[i]->ui==c) {
        struct ole_object *o=objects[i];objects[i]=0;
        release(c,&o->native);release(c,&o->pres);c->ops.release(c->opaque,o);
    }
    for(unsigned i=0;i<OLE_DOCS;i++)if(docs[i].ui==c)docs[i]=(struct ole_doc){0};
    for(unsigned i=0;i<OLE_SERVERS;i++)if(servers[i].ui==c)servers[i]=(struct ole_server){0};
    for(unsigned i=0;i<OLE_SERVER_DOCS;i++)if(server_docs[i].ui==c)server_docs[i]=(struct ole_server_doc){0};
}
