/* MMIO buffer views and MCI parameter conversion over the native media core.
 * SPDX-License-Identifier: MIT */
#include "internal.h"
#include "../../win32/audio/mci.h"
struct mmioinfo {
    uint32_t flags,fourcc;uintptr_t procedure;uint32_t error;void *task;
    int32_t buffer_bytes;char *buffer,*next,*read_end,*write_end;
    int32_t buffer_offset,disk_offset;uint32_t info[3],reserved[2];uintptr_t handle;
};
struct io_lease {
    uintptr_t native;
    uint16_t guest;
    uint32_t buffer,capacity;
    void *memory;
    struct mmioinfo snapshot;
    uint8_t temporary;
};
struct w16ui_mmio {struct io_lease io[16];};
static uintptr_t resolve(struct w16ui *c,const char *name){return c->ops.resolve(c->opaque,"winmm.dll",name);}
static int init(struct w16ui *c) {
    if(c->mmio)return 1;
    if(!c->ops.allocate || !c->ops.release || !c->ops.temporary || !c->ops.free_temporary)return w16ui_fail(c,50,"win16-mmio-runtime-unbound");
    c->mmio=c->ops.allocate(c->opaque,sizeof(*c->mmio));if(!c->mmio)return w16ui_fail(c,8,"win16-mmio-ledger");
    uint8_t *p=(void *)c->mmio;for(unsigned i=0;i<sizeof(*c->mmio);i++)p[i]=0;return 1;
}
static uint32_t far_add(uint32_t base,uint32_t delta) {
    uint32_t offset=(base&65535)+delta,selector=(base>>16)+(offset>>16)*8;
    return selector<=65535?(selector<<16)|(offset&65535):0;
}
static int offset(uint32_t base,uint32_t pointer,uint32_t capacity,uint32_t *out) {
    if(!pointer){*out=0;return 1;}
    unsigned a=base>>16,b=pointer>>16;
    if(b<a || (b-a)%8)return 0;
    uint32_t delta=((b-a)/8)*65536u+(pointer&65535);
    if(delta<(base&65535) || delta-(base&65535)>capacity)return 0;
    *out=delta-(base&65535);return 1;
}
static int info16(struct w16ui *c,struct io_lease *io,const struct mmioinfo *n,struct w16_mmioinfo *g) {
    if(n->buffer_bytes<0 || (uint32_t)n->buffer_bytes>65536)return w16ui_fail(c,87,"win16-mmio-buffer-size");
    uint32_t capacity=(uint32_t)n->buffer_bytes;
    if(!io->buffer) {
        if(!c->ops.temporary(c->opaque,capacity?capacity:1,&io->buffer))return w16ui_fail(c,8,"win16-mmio-buffer-view");
        io->capacity=capacity;io->temporary=1;
    }
    if(capacity>io->capacity || (capacity && !n->buffer))return w16ui_fail(c,87,"win16-mmio-buffer-extent");
    const char *ends[]={n->next,n->read_end,n->write_end};uint32_t converted[3]={0};
    for(unsigned i=0;i<3;i++)if(ends[i]) {
        uintptr_t delta=(uintptr_t)ends[i]-(uintptr_t)n->buffer;
        if((uintptr_t)ends[i]<(uintptr_t)n->buffer || delta>capacity)return w16ui_fail(c,487,"win16-mmio-native-buffer-pointer");
        converted[i]=far_add(io->buffer,(uint32_t)delta);
    }
    if(capacity && !w16ui_write_huge(c,io->buffer,n->buffer,capacity))return 0;
    *g=(struct w16_mmioinfo){.flags=n->flags,.fourcc=n->fourcc,.error=(uint16_t)n->error,
        .buffer_bytes=n->buffer_bytes,.buffer=io->buffer,.next=converted[0],.read_end=converted[1],.write_end=converted[2],
        .buffer_offset=n->buffer_offset,.disk_offset=n->disk_offset,.handle=io->guest};
    for(unsigned i=0;i<3;i++)g->info[i]=n->info[i];io->snapshot=*n;return 1;
}
static int info32(struct w16ui *c,struct io_lease *io,const struct w16_mmioinfo *g,struct mmioinfo *n) {
    if(g->buffer!=io->buffer || g->buffer_bytes<0 || (uint32_t)g->buffer_bytes>io->capacity || g->procedure)
        return w16ui_fail(c,87,"win16-mmio-buffer-identity");
    *n=io->snapshot;uint32_t delta;
    if(!offset(io->buffer,g->next,io->capacity,&delta))return w16ui_fail(c,487,"win16-mmio-next-pointer");
    n->next=n->buffer+delta;n->flags=g->flags;
    if(io->memory && io->capacity && !w16ui_read_huge(c,io->buffer,io->memory,io->capacity))return 0;
    return 1;
}
static void dispose(struct w16ui *c,struct io_lease *io) {
    if(io->temporary)c->ops.free_temporary(c->opaque,io->buffer);
    if(io->memory)c->ops.release(c->opaque,io->memory);
    if(io->guest && !c->dying)w16ui_forget(c,W16UI_MMIO,io->guest);
    *io=(struct io_lease){0};
}
static int mmio(struct w16ui *c,unsigned ordinal,const uint32_t *a,struct w16ui_scope *scope,uintptr_t *out) {
    if(!init(c))return 0;
    if(ordinal==1220) {
        const char *text=w16ui_scope_string(c,scope,a[0],0);if(!text)return 0;
        uintptr_t address=resolve(c,"mmioStringToFOURCCA");if(!address)return w16ui_fail(c,127,"win16-mmio-native-export");
        *out=((uint32_t(W32API *)(const char *,unsigned))address)(text,a[1]);return 1;
    }
    if(ordinal==1210) {
        struct io_lease *io=0;for(unsigned i=0;i<16;i++)if(!c->mmio->io[i].native){io=&c->mmio->io[i];break;}
        if(!io){*out=0;return 1;}
        struct w16_mmioinfo g={0};struct mmioinfo native={0};
        if(a[1] && !w16ui_read(c,a[1],&g,sizeof(g)))return 0;
        if(g.procedure)return w16ui_fail(c,50,"win16-mmio-custom-ioproc");
        native.flags=g.flags;native.fourcc=g.fourcc;
        const char *name=w16ui_scope_string(c,scope,a[0],0);if(a[0] && !name)return 0;
        if(g.fourcc==0x204d454d) {
            if(g.buffer_bytes<0 || (uint32_t)g.buffer_bytes>65536 || !g.buffer)return w16ui_fail(c,87,"win16-mmio-memory-size");
            io->capacity=(uint32_t)g.buffer_bytes;io->buffer=g.buffer;
            io->memory=c->ops.allocate(c->opaque,io->capacity?io->capacity:1);
            if(!io->memory || !w16ui_read_huge(c,g.buffer,io->memory,io->capacity)){dispose(c,io);return 0;}
            native.buffer=io->memory;native.buffer_bytes=g.buffer_bytes;
        }
        uintptr_t address=resolve(c,"mmioOpenA");if(!address){dispose(c,io);return w16ui_fail(c,127,"win16-mmio-native-export");}
        io->native=((uintptr_t(W32API *)(const char *,struct mmioinfo *,uint32_t))address)(name,&native,a[2]);
        if(!io->native){dispose(c,io);*out=0;return 1;}
        int ok=w16ui_handle16(c,W16UI_MMIO,io->native,&io->guest) && info16(c,io,&native,&g) && (!a[1] || w16ui_write(c,a[1],&g,sizeof(g)));
        if(!ok) {
            uintptr_t close=resolve(c,"mmioClose");
            if(close && !((unsigned(W32API *)(uintptr_t,unsigned))close)(io->native,0))dispose(c,io);
            return 0;
        }
        *out=io->guest;return 1;
    }
    struct io_lease *io=0;for(unsigned i=0;i<16;i++)if(c->mmio->io[i].native && c->mmio->io[i].guest==a[0]){io=&c->mmio->io[i];break;}
    if(!io){*out=ordinal==1212 || ordinal==1213 || ordinal==1214?UINT32_MAX:5;return 1;}
    if(ordinal==1211 || ordinal==1218) {
        uintptr_t address=resolve(c,ordinal==1211?"mmioClose":"mmioFlush");if(!address)return w16ui_fail(c,127,"win16-mmio-native-export");
        *out=((unsigned(W32API *)(uintptr_t,unsigned))address)(io->native,a[1]);
        if(ordinal==1211 && !*out)dispose(c,io);return 1;
    }
    if(ordinal==1212 || ordinal==1213) {
        if((int32_t)a[2]<0 || a[2]>16u*1024*1024)return w16ui_fail(c,87,"win16-mmio-transfer-size");
        void *copy=c->ops.allocate(c->opaque,a[2]?a[2]:1);if(!copy)return w16ui_fail(c,8,"win16-mmio-transfer");
        int ok=ordinal!=1213 || w16ui_read_huge(c,a[1],copy,a[2]);
        uintptr_t address=resolve(c,ordinal==1212?"mmioRead":"mmioWrite");
        if(!address) {c->ops.release(c->opaque,copy);return w16ui_fail(c,127,"win16-mmio-native-export");}
        if(ok) {
            int32_t result=((int32_t(W32API *)(uintptr_t,void *,int32_t))address)(io->native,copy,(int32_t)a[2]);
            if(result>(int32_t)a[2])ok=w16ui_fail(c,487,"win16-mmio-native-transfer");
            if(ok && ordinal==1212 && result>0)ok=w16ui_write_huge(c,a[1],copy,(uint32_t)result);
            *out=(uint32_t)result;
        }
        c->ops.release(c->opaque,copy);return ok;
    }
    if(ordinal==1214) {
        uintptr_t address=resolve(c,"mmioSeek");if(!address)return w16ui_fail(c,127,"win16-mmio-native-export");
        *out=(uint32_t)((int32_t(W32API *)(uintptr_t,int32_t,int))address)(io->native,(int32_t)a[1],(int16_t)a[2]);return 1;
    }
    if(ordinal==1215 || ordinal==1216 || ordinal==1219) {
        struct w16_mmioinfo g;struct mmioinfo native={0};
        if(ordinal!=1215 && (!w16ui_read(c,a[1],&g,sizeof(g)) || !info32(c,io,&g,&native)))return 0;
        uintptr_t address=resolve(c,ordinal==1215?"mmioGetInfo":ordinal==1216?"mmioSetInfo":"mmioAdvance");
        if(!address)return w16ui_fail(c,127,"win16-mmio-native-export");
        *out=((unsigned(W32API *)(uintptr_t,struct mmioinfo *,unsigned))address)(io->native,&native,a[2]);
        if(*out || ordinal==1216)return 1;
        return info16(c,io,&native,&g) && w16ui_write(c,a[1],&g,sizeof(g));
    }
    if(ordinal==1223 || ordinal==1224 || ordinal==1225) {
        uint32_t chunk[5],parent[5];if(!w16ui_read(c,a[1],chunk,20))return 0;
        uintptr_t address=resolve(c,ordinal==1223?"mmioDescend":ordinal==1224?"mmioAscend":"mmioCreateChunk");
        if(!address)return w16ui_fail(c,127,"win16-mmio-native-export");
        if(ordinal==1223) {
            if(a[2] && !w16ui_read(c,a[2],parent,20))return 0;
            *out=((unsigned(W32API *)(uintptr_t,void *,const void *,unsigned))address)(io->native,chunk,a[2]?parent:0,a[3]);
        } else *out=((unsigned(W32API *)(uintptr_t,void *,unsigned))address)(io->native,chunk,a[2]);
        return *out || w16ui_write(c,a[1],chunk,20);
    }
    return w16ui_fail(c,50,"win16-mmio-operation");
}
int w16ui_mmio_stop(struct w16ui *c) {
    if(!c->mmio)return 1;
    uintptr_t close=resolve(c,"mmioClose");if(!close)return 0;
    for(unsigned i=0;i<16;i++)if(c->mmio->io[i].native) {
        if(((unsigned(W32API *)(uintptr_t,unsigned))close)(c->mmio->io[i].native,0))return 0;
        dispose(c,&c->mmio->io[i]);
    }
    c->ops.release(c->opaque,c->mmio);c->mmio=0;return 1;
}
int w16ui_mmio_retire_task(struct w16ui *c,uint16_t task) {
    if(!c->mmio)return 1;
    for(unsigned i=0;i<16;i++) {
        struct io_lease *io=&c->mmio->io[i];
        if(!io->native || !io->guest || c->handles[io->guest].owner!=task)continue;
        uintptr_t close=resolve(c,"mmioClose");if(!close)return 0;
        if(((unsigned(W32API *)(uintptr_t,unsigned))close)(io->native,0))return 0;
        dispose(c,io);
    }
    return 1;
}
static uint32_t dword(const uint8_t *p) {
    return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static void store32(uint8_t *p,uint32_t n) {for(unsigned b=0;b<4;b++)p[b]=(uint8_t)(n>>(8*b));}
static int mci_command(struct w16ui *c,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    unsigned message=a[1],bytes=4;uint32_t flags=a[2];uint8_t g[32]={0};
    switch(message) {
    case MCI_OPEN:bytes=20;break;
    case MCI_PLAY:case MCI_RECORD:bytes=12;break;
    case MCI_SEEK:case MCI_STEP:case MCI_LOAD:case MCI_SAVE:case MCI_ESCAPE:bytes=8;break;
    case MCI_STATUS:bytes=16;break;
    case MCI_INFO:case MCI_GETDEVCAPS:case MCI_SET:case MCI_BREAK:bytes=12;break;
    case MCI_SYSINFO:bytes=20;break;
    case MCI_CLOSE:case MCI_STOP:case MCI_PAUSE:case MCI_RESUME:case MCI_SPIN:case MCI_CUE:break;
    default:*out=MCIERR_UNRECOGNIZED_COMMAND;return 1;
    }
    if(a[3] && !w16ui_read(c,a[3],g,bytes))return 0;
    if(!a[3] && bytes>4){*out=MCIERR_NULL_PARAMETER_BLOCK;return 1;}
    uintptr_t callback=0;
    if((flags&MCI_NOTIFY) && !w16ui_handle32(c,W16UI_WINDOW,(uint16_t)dword(g),&callback))return 0;
    union {
        struct mci_open open;struct mci_play play;struct mci_seek seek;struct mci_status status;
        struct mci_info info;struct mci_caps caps;struct mci_sysinfo sysinfo;struct mci_set set;
        struct mci_break stop;struct {uintptr_t callback,text;} text;
    } n={0};
    n.open.callback=callback;
    if(message==MCI_OPEN) {
        uint32_t pointers[]={dword(g+8),dword(g+12),dword(g+16)};
        uintptr_t *targets[]={&n.open.type,&n.open.element,&n.open.alias};
        unsigned present[]={MCI_OPEN_TYPE,MCI_OPEN_ELEMENT,MCI_OPEN_ALIAS};
        unsigned numeric[]={MCI_OPEN_TYPE_ID,MCI_OPEN_ELEMENT_ID,0};
        for(unsigned i=0;i<3;i++)if(flags&present[i]) {
            *targets[i]=numeric[i] && (flags&numeric[i])?pointers[i]:(uintptr_t)w16ui_scope_string(c,s,pointers[i],0);
            if(pointers[i] && !*targets[i])return 0;
        }
        /* Extended wave/digital-video open blocks need their own schema. */
        if(flags&0xffff0000u){*out=MCIERR_UNSUPPORTED_FUNCTION;return 1;}
    } else if(message==MCI_PLAY || message==MCI_RECORD) {n.play.from=dword(g+4);n.play.to=dword(g+8);}
    else if(message==MCI_SEEK || message==MCI_STEP)n.seek.to=dword(g+4);
    else if(message==MCI_STATUS) {n.status.item=dword(g+8);n.status.track=dword(g+12);}
    else if(message==MCI_GETDEVCAPS)n.caps.item=dword(g+8);
    else if(message==MCI_SET) {
        if(flags&0xffff0000u){*out=MCIERR_UNSUPPORTED_FUNCTION;return 1;}
        n.set.time_format=dword(g+4);n.set.audio=dword(g+8);
    } else if(message==MCI_INFO || message==MCI_SYSINFO) {
        uint32_t size=dword(g+8);if(size>65536u-(dword(g+4)&65535))return w16ui_fail(c,487,"win16-mci-output-size");
        void *buffer=w16ui_scope_block(c,s,size?size:1);if(!buffer)return 0;
        if(message==MCI_INFO){n.info.text=(uintptr_t)buffer;n.info.size=size;}
        else {n.sysinfo.text=(uintptr_t)buffer;n.sysinfo.size=size;n.sysinfo.number=dword(g+12);n.sysinfo.type=dword(g+16)&65535;}
    } else if(message==MCI_BREAK) {
        n.stop.key=(int16_t)dword(g+4);
        if(!w16ui_handle32(c,W16UI_WINDOW,(uint16_t)dword(g+8),&n.stop.window))return 0;
    } else if(message==MCI_LOAD || message==MCI_SAVE || message==MCI_ESCAPE) {
        n.text.text=(uintptr_t)w16ui_scope_string(c,s,dword(g+4),0);if(dword(g+4) && !n.text.text)return 0;
    }
    uintptr_t address=resolve(c,"mciSendCommandA");if(!address)return w16ui_fail(c,127,"win16-mci-native-export");
    *out=((uint32_t(W32API *)(uint32_t,uint32_t,uintptr_t,uintptr_t))address)(a[0],message,flags,a[3]?(uintptr_t)&n:0);
    if(*out || !a[3])return 1;
    if(message==MCI_OPEN) {uint16_t device=(uint16_t)n.open.device;return w16ui_write(c,a[3]+4,&device,2);}
    if(message==MCI_STATUS) {store32(g+4,(uint32_t)n.status.value);return w16ui_write(c,a[3]+4,g+4,4);}
    if(message==MCI_GETDEVCAPS)return w16ui_write(c,a[3]+4,&n.caps.value,4);
    if(message==MCI_INFO || message==MCI_SYSINFO)
        return w16ui_write(c,dword(g+4),(void *)n.info.text,dword(g+8));
    return 1;
}
int w16ui_multimedia_extra(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    if(e->ordinal>=1200)return mmio(c,e->ordinal,a,s,out);
    if(e->ordinal==701)return mci_command(c,a,s,out);
    uintptr_t address=0;
    if(e->ordinal==702) {
        const char *command=w16ui_scope_string(c,s,a[0],0);if(!command)return 0;
        char *buffer=w16ui_scope_block(c,s,a[2]?a[2]:1);uintptr_t window;
        if(!buffer || !w16ui_handle32(c,W16UI_WINDOW,(uint16_t)a[3],&window))return 0;
        address=resolve(c,"mciSendStringA");if(!address)return w16ui_fail(c,127,"win16-mci-native-export");
        *out=((unsigned(W32API *)(const char *,char *,unsigned,uintptr_t))address)(command,buffer,a[2],window);
        return *out || !a[2] || w16ui_write(c,a[1],buffer,a[2]);
    }
    if(e->ordinal==703 || e->ordinal==712) {
        const char *text=w16ui_scope_string(c,s,a[0],0);if(!text)return 0;
        address=resolve(c,e->ordinal==703?"mciGetDeviceIDA":"mciExecute");if(!address)return w16ui_fail(c,127,"win16-mci-native-export");
        *out=((unsigned(W32API *)(const char *))address)(text);return 1;
    }
    if(e->ordinal==706) {
        char *buffer=w16ui_scope_block(c,s,a[2]?a[2]:1);if(!buffer)return 0;
        address=resolve(c,"mciGetErrorStringA");if(!address)return w16ui_fail(c,127,"win16-mci-native-export");
        *out=((int(W32API *)(uint32_t,char *,unsigned))address)(a[0],buffer,a[2]);
        return !*out || !a[2] || w16ui_write(c,a[1],buffer,a[2]);
    }
    return w16ui_fail(c,50,"win16-mci-command-schema");
}
