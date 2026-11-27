/* Stable WinMM header/data leases and deferred callbacks. All device work
 * uses the existing WinMM implementation. SPDX-License-Identifier: MIT */
#include "internal.h"
#include "../../win32/audio/audio.h"
enum { DEVICES=32, HEADERS=64, EVENTS=512, BUFFER_MAX=0x00ff0000u };
struct midi_header {
    char *data;uint32_t bytes,recorded;uintptr_t user;uint32_t flags;
    struct midi_header *next;uintptr_t reserved;uint32_t offset;uintptr_t extra[8];
};
struct mmtime {uint32_t type,value[2];};
struct device {
    struct w16ui *ui;uintptr_t native;uint32_t callback,user,flags;
    uint16_t guest,task;uint8_t family,live;
    void (W32API *lock_audio)(void);
    void (W32API *unlock_audio)(void);
};
struct header {
    union {struct wa_header wave;struct midi_header midi;} native;
    uint32_t guest,data,capacity;uint16_t device;uint8_t used;
};
struct event {struct device *device;unsigned message;uintptr_t p1,p2;uint32_t flags,recorded;};
struct w16ui_multimedia {
    struct device devices[DEVICES];struct header headers[HEADERS];
    struct event events[EVENTS];uint32_t lock,head,count,overflow,stopped,bytes;
};
static void lock(struct w16ui_multimedia *m){while(__atomic_exchange_n(&m->lock,1,__ATOMIC_ACQUIRE)){} }
static void unlock(struct w16ui_multimedia *m){__atomic_store_n(&m->lock,0,__ATOMIC_RELEASE);}
static int reap(struct w16ui *c) {
    struct w16ui_multimedia *m=c->multimedia;if(!m)return 1;
    uintptr_t address=c->ops.resolve(c->opaque,"winmm.dll","CiukiAudioCallbackDrained");
    if(!address)return w16ui_fail(c,50,"win16-audio-callback-drain-unbound");
    typedef int (W32API *fn)(uintptr_t);
    for(unsigned d=0;d<DEVICES;d++) {
        struct device *owner=&m->devices[d];if(!owner->ui || !((fn)address)((uintptr_t)owner))continue;
        /* Native queue and fetched callbacks are drained. The bridge may
         * still own notifications that point into a retired header. */
        int pending=0;lock(m);
        for(unsigned i=0;i<m->count;i++)if(m->events[(m->head+i)%EVENTS].device==owner){pending=1;break;}
        unlock(m);if(pending)continue;
        for(unsigned i=0;i<HEADERS;i++) {
            struct header *h=&m->headers[i];
            if(h->used && h->device==owner->guest && (h->used==2 || !owner->live)) {
                c->ops.release(c->opaque,h->native.wave.data);m->bytes-=h->capacity;*h=(struct header){0};
            }
        }
        if(!owner->live)*owner=(struct device){0};
    }
    return 1;
}
static int init(struct w16ui *c) {
    if(c->multimedia)return 1;
    if(!c->ops.allocate || !c->ops.release)return w16ui_fail(c,50,"win16-multimedia-allocator-unbound");
    c->multimedia=c->ops.allocate(c->opaque,sizeof(*c->multimedia));
    if(!c->multimedia)return w16ui_fail(c,8,"win16-multimedia-allocation");
    uint8_t *p=(void *)c->multimedia;for(unsigned i=0;i<sizeof(*c->multimedia);i++)p[i]=0;return 1;
}
static unsigned kind(unsigned family){return family==4?W16UI_WAVEOUT:family==5?W16UI_WAVEIN:family==3?W16UI_MIDIIN:W16UI_MIDIOUT;}
static struct device *device(struct w16ui *c,unsigned family,uint16_t h) {
    if(!c->multimedia)return 0;
    for(unsigned i=0;i<DEVICES;i++) {
        struct device *d=&c->multimedia->devices[i];
        if(d->live && d->family==family && d->guest==h)return d;
    }
    return 0;
}
static void W32API completed(uintptr_t handle,unsigned message,uintptr_t parameter,uintptr_t p1,uintptr_t p2) {
    (void)handle;struct device *d=(void *)parameter;struct w16ui *c=d->ui;
    struct w16ui_multimedia *m=c->multimedia;
    struct event event={d,message,p1,p2,0,0};
    if(message==0x3bd || message==0x3c0 || message==0x3c9 || message==0x3c4 || message==0x3c6) {
        uintptr_t base=(uintptr_t)m->headers;
        if(p1>=base && p1-base<sizeof(m->headers) && !((p1-base)%sizeof(struct header))) {
            struct header *h=&m->headers[(p1-base)/sizeof(struct header)];
            if(__atomic_load_n(&h->used,__ATOMIC_ACQUIRE)) {
                d->lock_audio();event.flags=h->native.wave.flags;event.recorded=h->native.wave.recorded;d->unlock_audio();
            }
        }
    }
    lock(m);
    if(!m->stopped) {
        if(m->count==EVENTS)m->overflow=1;
        else {m->events[(m->head+m->count)%EVENTS]=event;m->count++;}
    }
    unlock(m);
    /* Runtime wakes are thread-safe and do not take the Win16 token. */
    if(c->ops.wake16)c->ops.wake16(c->opaque,d->task);
}
int w16ui_multimedia_poll(struct w16ui *c) {
    struct w16ui_multimedia *m=c->multimedia;if(!m)return 1;
    if(c->dying)return 0;
    uint32_t task=0,args[1]={0};
    if(!c->ops.kernel || !c->ops.kernel(c->opaque,36,args,&task))return w16ui_fail(c,50,"win16-multimedia-task-unbound");
    unsigned available;
    lock(m);available=m->count;int overflow=m->overflow;unlock(m);
    if(overflow)return w16ui_fail(c,8,"win16-multimedia-event-overflow");
    /* Process a bounded snapshot. Events for another worker remain queued. */
    while(available--) {
        struct event event;
        lock(m);if(!m->count){unlock(m);break;}
        event=m->events[m->head];m->head=(m->head+1)%EVENTS;m->count--;
        if(event.device->task!=task){m->events[(m->head+m->count)%EVENTS]=event;m->count++;unlock(m);continue;}
        unlock(m);
        struct device *d=event.device;uint32_t p1=(uint32_t)event.p1;
        if(event.message==0x3bd || event.message==0x3c0 || event.message==0x3c9 || event.message==0x3c4 || event.message==0x3c6) {
            struct header *h=0;
            for(unsigned i=0;i<HEADERS;i++)if(m->headers[i].used && event.p1==(uintptr_t)&m->headers[i].native){h=&m->headers[i];break;}
            if(!h)return w16ui_fail(c,6,"win16-multimedia-completion-header");
            if(event.recorded>h->capacity)return w16ui_fail(c,487,"win16-multimedia-recorded-size");
            if(!w16ui_write(c,h->guest+16,&event.flags,4) || !w16ui_write(c,h->guest+8,&event.recorded,4))return 0;
            if((d->family==5 || d->family==3) && event.recorded && !w16ui_write_huge(c,h->data,h->native.wave.data,event.recorded))return 0;
            p1=h->guest;
        }
        unsigned callback_kind=d->flags&0x70000;
        if(callback_kind==0x30000 && d->callback) {
            uint16_t words[]={d->guest,(uint16_t)event.message,(uint16_t)(d->user>>16),(uint16_t)d->user,
                (uint16_t)(p1>>16),(uint16_t)p1,(uint16_t)(event.p2>>16),(uint16_t)event.p2};
            uint32_t ignored;
            if(!c->ops.invoke_words || !c->ops.invoke_words(c->opaque,d->callback,0,words,8,0,&ignored))return 0;
        } else if(callback_kind==0x10000 || callback_kind==0x20000) {
            uintptr_t target=0;
            if(!w16ui_handle32(c,callback_kind==0x10000?W16UI_WINDOW:W16UI_TASK,(uint16_t)d->callback,&target))return 0;
            uintptr_t address=c->ops.resolve(c->opaque,"user32.dll",callback_kind==0x10000?"PostMessageA":"PostThreadMessageA");
            if(!address)return w16ui_fail(c,127,"win16-multimedia-notification-export");
            typedef int (W32API *fn)(uintptr_t,unsigned,uintptr_t,intptr_t);
            if(!((fn)address)(target,event.message,d->guest,p1))return w16ui_fail(c,1816,"win16-multimedia-notification-queue");
        }
        if(c->dying)return 0;
        if(d->family==6 && !(d->flags&1)) {
            d->live=0;w16ui_forget(c,W16UI_MM_TIMER,d->guest);
        }
    }
    return 1;
}
static int sync_header(struct w16ui *c,struct device *d,struct header *h) {
    d->lock_audio();uint32_t flags=h->native.wave.flags,recorded=h->native.wave.recorded;d->unlock_audio();
    return w16ui_write(c,h->guest+16,&flags,4) && w16ui_write(c,h->guest+8,&recorded,4);
}
static uintptr_t symbol(struct w16ui *c,const struct w16ui_export *e) {
    char name[64];unsigned i=0;
    while(e->name[i] && i+2<sizeof(name)){name[i]=e->name[i];i++;}
    if(e->ordinal==2 || e->ordinal==3 || (e->ordinal>=200 && e->ordinal<600 &&
        (e->ordinal%100==2 || e->ordinal%100==3)))name[i++]='A';
    name[i]=0;
    return c->ops.resolve(c->opaque,"winmm.dll",name);
}
int w16ui_multimedia_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,
                              struct w16ui_scope *s,uintptr_t *out) {
    if((e->ordinal>=700 && e->ordinal<800) || e->ordinal>=1200)return w16ui_multimedia_extra(c,e,a,s,out);
    if(c->multimedia && !reap(c))return 0;
    unsigned family=e->ordinal/100,operation=e->ordinal%100;
    uintptr_t address=symbol(c,e);
    if(e->ordinal==303)address=c->ops.resolve(c->opaque,"winmm.dll","midiOutGetErrorTextA");
    if(!address)return w16ui_fail(c,127,"win16-multimedia-native-export-missing");
    if(e->ordinal==2 || e->ordinal==3) {
        uint32_t flags=a[e->ordinal==2?1:2];const char *name=0;
        if((flags&0x40004)==0x40004) {
            const uint8_t *resource;uint32_t size;
            if(e->ordinal!=3 || !c->ops.named_resource || !c->ops.named_resource(c->opaque,(uint16_t)a[1],"WAVE",a[0],&resource,&size)) {
                *out=0;return 1;
            }
            if(size<12 || size>2u*1024*1024 || resource[0]!='R' || resource[1]!='I' || resource[2]!='F' || resource[3]!='F') {*out=0;return 1;}
            uint32_t declared=(uint32_t)resource[4]|(uint32_t)resource[5]<<8|(uint32_t)resource[6]<<16|(uint32_t)resource[7]<<24;
            if(declared>size-8){*out=0;return 1;}
            typedef int (W32API *fn)(const char *,void *,uint32_t);
            *out=((fn)address)((const char *)resource,0,(flags&~0x40004u)|4u);return 1;
        }
        if(flags&4) {
            uint8_t header[12];if(!w16ui_read(c,a[0],header,12))return 0;
            uint32_t bytes=(uint32_t)header[4]|(uint32_t)header[5]<<8|(uint32_t)header[6]<<16|(uint32_t)header[7]<<24;
            if(bytes>2*1024*1024-8 || !c->ops.allocate || !c->ops.release)return w16ui_fail(c,87,"win16-sound-memory-size");
            void *copy=c->ops.allocate(c->opaque,bytes+8);if(!copy)return w16ui_fail(c,8,"win16-sound-memory-allocation");
            int ok=w16ui_read_huge(c,a[0],copy,bytes+8);
            if(ok) {
                if(e->ordinal==2){typedef int (W32API *fn)(const char *,unsigned);*out=((fn)address)(copy,flags);}
                else {typedef int (W32API *fn)(const char *,void *,uint32_t);*out=((fn)address)(copy,0,flags);}
            }
            /* The native PlaySound implementation snapshots RIFF samples. */
            c->ops.release(c->opaque,copy);return ok;
        }
        name=w16ui_scope_string(c,s,a[0],0);if(a[0] && !name)return 0;
        if(e->ordinal==2){typedef int (W32API *fn)(const char *,unsigned);*out=((fn)address)(name,flags);}
        else {typedef int (W32API *fn)(const char *,void *,uint32_t);*out=((fn)address)(name,0,flags);}
        return 1;
    }
    if(e->ordinal==601) {
        if(a[1]<sizeof(struct w16_mmtime)){*out=97;return 1;}
        uint32_t native[3]={0};typedef unsigned (W32API *fn)(uint32_t *,unsigned);
        *out=((fn)address)(native,sizeof(native));struct w16_mmtime g={.type=(uint16_t)native[0]};
        for(unsigned i=0;i<6;i++)g.value[i]=((uint8_t *)(native+1))[i];
        return *out || w16ui_write(c,a[0],&g,sizeof(g));
    }
    if(e->ordinal==602) {
        *out=0;
        if(a[4]&~1u || !a[2])return 1;
        if(!c->ops.kernel || !c->ops.wake16 || !init(c))return w16ui_fail(c,50,"win16-timer-runtime-unbound");
        struct device *d=0;for(unsigned i=0;i<DEVICES;i++)if(!c->multimedia->devices[i].ui){d=&c->multimedia->devices[i];break;}
        if(!d)return 1;
        uint32_t task,zero[1]={0};if(!c->ops.kernel(c->opaque,36,zero,&task))return 0;
        *d=(struct device){.ui=c,.callback=a[2],.user=a[3],.flags=0x30000|(a[4]&1),.task=(uint16_t)task,.family=6};
        typedef unsigned (W32API *fn)(unsigned,unsigned,uintptr_t,uintptr_t,unsigned);
        d->native=((fn)address)(a[0],a[1],(uintptr_t)completed,(uintptr_t)d,a[4]);
        if(!d->native){*d=(struct device){0};return 1;}
        d->live=1;
        if(!w16ui_handle16(c,W16UI_MM_TIMER,d->native,&d->guest)) {
            uintptr_t kill=c->ops.resolve(c->opaque,"winmm.dll","timeKillEvent");
            if(kill)((unsigned(W32API *)(unsigned))kill)((unsigned)d->native);
            d->live=0;return 0;
        }
        *out=d->guest;return 1;
    }
    if(e->ordinal==603) {
        struct device *d=device(c,6,(uint16_t)a[0]);if(!d){*out=97;return 1;}
        typedef unsigned (W32API *fn)(unsigned);*out=((fn)address)((unsigned)d->native);
        if(!*out){d->live=0;w16ui_forget(c,W16UI_MM_TIMER,d->guest);}return 1;
    }
    if(e->ordinal==604) {
        if(a[1]<4){*out=97;return 1;}
        uint32_t caps[2]={0};typedef unsigned (W32API *fn)(uint32_t *,unsigned);
        *out=((fn)address)(caps,sizeof(caps));uint16_t guest[2]={(uint16_t)caps[0],(uint16_t)(caps[1]>65535?65535:caps[1])};
        return *out || w16ui_write(c,a[0],guest,4);
    }
    if(family!=2 && family!=3 && family!=4 && family!=5)return w16ui_fail(c,50,"win16-multimedia-export");
    if(operation==1){typedef unsigned (W32API *fn)(void);*out=((fn)address)();return 1;}
    if(operation==3) {
        char *buffer=w16ui_scope_block(c,s,a[2]);if(!buffer)return 0;
        typedef unsigned (W32API *fn)(unsigned,char *,unsigned);*out=((fn)address)(a[0],buffer,a[2]);
        return *out || w16ui_write(c,a[1],buffer,a[2]);
    }
    if(operation==2) {
        uint8_t native[64]={0},guest[64]={0};
        typedef unsigned (W32API *fn)(uintptr_t,void *,unsigned);
        *out=((fn)address)(a[0]==65535?UINT32_MAX:a[0],native,sizeof(native));
        if(*out)return 1;
        guest[0]=native[0];guest[1]=native[1];guest[2]=native[2];guest[3]=native[3];
        /* MMVERSION is a WORD in Windows 3.1, a DWORD in Win32. */
        guest[4]=native[4];guest[5]=native[5];
        for(unsigned i=0;i<32;i++)guest[6+i]=native[8+i];
        unsigned tail=family==2?12:family==3?0:family==4?10:6;
        for(unsigned i=0;i<tail;i++)guest[38+i]=native[40+i];
        if(family==4)for(unsigned i=0;i<4;i++)guest[44+i]=native[48+i];
        unsigned size=38+tail;if(a[2]<size)size=a[2];
        return w16ui_write(c,a[1],guest,size);
    }
    if(operation==4) {
        uint32_t flags=a[family<=3?4:5],callback=a[family<=3?2:3],user=a[family<=3?3:4];
        if((flags&0x70000)>0x30000)return w16ui_fail(c,10,"win16-multimedia-callback-flags");
        if(!(flags&1) && (!c->ops.kernel || !c->ops.wake16))return w16ui_fail(c,50,"win16-multimedia-worker-wake-unbound");
        if(!init(c))return 0;
        if(!reap(c))return 0;
        struct device *d=0;for(unsigned i=0;i<DEVICES;i++)if(!c->multimedia->devices[i].ui){d=&c->multimedia->devices[i];break;}
        if(!d){*out=4;return 1;}
        uintptr_t audio_lock=c->ops.resolve(c->opaque,"winmm.dll","CiukiAudioLock");
        uintptr_t audio_unlock=c->ops.resolve(c->opaque,"winmm.dll","CiukiAudioUnlock");
        if(!audio_lock || !audio_unlock)return w16ui_fail(c,127,"win16-audio-callback-guard-unbound");
        uint32_t current=0,empty[1]={0};if(c->ops.kernel && !c->ops.kernel(c->opaque,36,empty,&current))return 0;
        *d=(struct device){.ui=c,.callback=callback,.user=user,.flags=flags,.task=(uint16_t)current,.family=(uint8_t)family,
            .lock_audio=(void *)audio_lock,.unlock_audio=(void *)audio_unlock};
        uintptr_t native=0;unsigned id=a[1]==65535?UINT32_MAX:a[1];
        if(family<=3) {
            typedef unsigned (W32API *fn)(uintptr_t *,unsigned,uintptr_t,uintptr_t,unsigned);
            *out=((fn)address)(&native,id,(uintptr_t)completed,(uintptr_t)d,(flags&~0x70000u)|0x30000);
        } else {
            /* PCM WAVEFORMAT predates WAVEFORMATEX's cbSize. */
            struct wa_format format={0};if(!w16ui_read(c,a[2],&format,16))return 0;
            if(format.tag!=1 && !w16ui_read(c,a[2]+16,&format.extra,2))return 0;
            typedef unsigned (W32API *fn)(uintptr_t *,unsigned,const struct wa_format *,uintptr_t,uintptr_t,unsigned);
            *out=((fn)address)(&native,id,&format,(uintptr_t)completed,(uintptr_t)d,(flags&~0x70000u)|0x30000);
        }
        d->native=native;
        if(*out || (flags&1)){d->live=native!=0;return 1;}
        d->live=1;
        if(!w16ui_handle16(c,kind(family),native,&d->guest))return 0;
        return w16ui_write(c,a[0],&d->guest,2);
    }
    struct device *d=device(c,family,(uint16_t)a[0]);
    if(!d){*out=5;return 1;}
    if(operation==6 || operation==7 || (operation==8 && family!=2) || (operation==9 && family==2)) {
        unsigned expected=family<=3?sizeof(struct w16_midihdr):sizeof(struct w16_wavehdr);
        if(a[2]<expected){*out=11;return 1;}
        struct w16_wavehdr g={0};if(!w16ui_read(c,a[1],&g,expected))return 0;
        struct header *h=0;
        for(unsigned i=0;i<HEADERS;i++)if(c->multimedia->headers[i].used==1 && c->multimedia->headers[i].guest==a[1] &&
            c->multimedia->headers[i].device==d->guest){h=&c->multimedia->headers[i];break;}
        if(!h && operation!=6){*out=34;return 1;}
        if(!h) {
            for(unsigned i=0;i<HEADERS;i++)if(!c->multimedia->headers[i].used){h=&c->multimedia->headers[i];break;}
            if(!h){*out=7;return 1;}
            if(!g.bytes || g.bytes>BUFFER_MAX){*out=11;return 1;}
            if(g.bytes>4u*1024*1024-c->multimedia->bytes){*out=7;return 1;}
            void *data=c->ops.allocate(c->opaque,g.bytes);if(!data){*out=7;return 1;}
            c->multimedia->bytes+=g.bytes;
            *h=(struct header){.guest=a[1],.data=g.data,.capacity=g.bytes,.device=d->guest,.used=1};
            h->native.wave.data=data;
            if(family<=3){h->native.midi.bytes=g.bytes;h->native.midi.user=g.user;}
            else {h->native.wave.bytes=g.bytes;h->native.wave.user=g.user;h->native.wave.loops=g.loops;}
        }
        if(g.bytes>h->capacity || g.data!=h->data){*out=11;return 1;}
        d->lock_audio();
        if(h->native.wave.flags&(family<=3?4u:16u)){d->unlock_audio();*out=family<=3?65:33;return 1;}
        int submitting=operation!=6 && operation!=7;
        if(submitting && family!=5 && family!=3 && !w16ui_read_huge(c,g.data,h->native.wave.data,g.bytes)){d->unlock_audio();return 0;}
        if(family<=3)h->native.midi.bytes=g.bytes;
        else {h->native.wave.bytes=g.bytes;h->native.wave.loops=g.loops;
            h->native.wave.flags=(h->native.wave.flags&~12u)|(g.flags&12);}
        if(family<=3) {
            typedef unsigned (W32API *fn)(uintptr_t,struct midi_header *,unsigned);
            *out=((fn)address)(d->native,&h->native.midi,sizeof(h->native.midi));
        } else {
            typedef unsigned (W32API *fn)(uintptr_t,struct wa_header *,unsigned);
            *out=((fn)address)(d->native,&h->native.wave,sizeof(h->native.wave));
        }
        d->unlock_audio();int ok=sync_header(c,d,h);
        if((operation==7 && !*out) || (operation==6 && *out)) {
            /* Keep the immutable native header address until producer drain:
             * the native worker may already have fetched its final event. */
            __atomic_store_n(&h->used,2,__ATOMIC_RELEASE);
        }
        return ok;
    }
    if(operation==5 || (family==2 && operation==10) || (family==4 && operation>=9 && operation<=11) ||
        (family==4 && operation==19) || (family==5 && operation>=9 && operation<=11) || (family==3 && operation>=9 && operation<=11)) {
        typedef unsigned (W32API *fn)(uintptr_t);*out=((fn)address)(d->native);
        if(operation==5 && !*out){d->live=0;w16ui_forget(c,kind(family),d->guest);}
        return 1;
    }
    if((family==2 && (operation==8 || operation==12)) || (family==4 && (operation==14 || operation==16 || operation==18))) {
        typedef unsigned (W32API *fn)(uintptr_t,uint32_t);*out=((fn)address)(d->native,a[1]);return 1;
    }
    if((family==2 && (operation==11 || operation==15)) || (family==4 && (operation==13 || operation==15 || operation==17 || operation==20)) ||
       (family==5 && operation==13) || (family==3 && operation==12)) {
        uint32_t value=0;typedef unsigned (W32API *fn)(uintptr_t,uint32_t *);*out=((fn)address)(d->native,&value);
        unsigned size=(family==2 && operation==15) || (family==4 && operation==20) || family==5 || family==3?2:4;
        return *out || w16ui_write(c,a[1],&value,size);
    }
    if(operation==12 && family>=4) {
        struct w16_mmtime g;if(a[2]<sizeof(g)){*out=11;return 1;}
        if(!w16ui_read(c,a[1],&g,sizeof(g)))return 0;
        struct mmtime time={.type=g.type};
        typedef unsigned (W32API *fn)(uintptr_t,struct mmtime *,unsigned);*out=((fn)address)(d->native,&time,sizeof(time));
        g.type=(uint16_t)time.type;for(unsigned i=0;i<6;i++)g.value[i]=((uint8_t *)time.value)[i];
        return *out || w16ui_write(c,a[1],&g,sizeof(g));
    }
    return w16ui_fail(c,50,"win16-multimedia-export");
}
static int stop_devices(struct w16ui *c,uint16_t task) {
    struct w16ui_multimedia *m=c->multimedia;if(!m)return 1;
    int ok=1;
    for(unsigned i=0;i<DEVICES;i++) {
        struct device *d=&m->devices[i];if(!d->live || (task && d->task!=task))continue;
        if(d->family==6) {
            uintptr_t address=c->ops.resolve(c->opaque,"winmm.dll","timeKillEvent");
            if(!address){ok=0;continue;}
            unsigned error=((unsigned(W32API *)(unsigned))address)((unsigned)d->native);
            if(error && error!=97){ok=0;continue;}d->live=0;continue;
        }
        const char *reset=d->family==2?"midiOutReset":d->family==3?"midiInReset":d->family==4?"waveOutReset":"waveInReset";
        const char *close=d->family==2?"midiOutClose":d->family==3?"midiInClose":d->family==4?"waveOutClose":"waveInClose";
        typedef unsigned (W32API *fn)(uintptr_t);
        uintptr_t r=c->ops.resolve(c->opaque,"winmm.dll",reset),q=c->ops.resolve(c->opaque,"winmm.dll",close);
        if(!r || !q || ((fn)r)(d->native) || ((fn)q)(d->native)){ok=0;continue;}
        d->live=0;
    }
    return ok;
}
int w16ui_multimedia_stop(struct w16ui *c) {
    struct w16ui_multimedia *m=c->multimedia;if(!m)return 1;
    lock(m);m->stopped=1;unlock(m);return stop_devices(c,0);
}
int w16ui_multimedia_retire_task(struct w16ui *c,uint16_t task) {
    struct w16ui_multimedia *m=c->multimedia;if(!m)return 1;
    if(!task || !stop_devices(c,task))return 0;
    /* Discard only this task's queued events, before freeing its selectors.
     * Fetched native callbacks retain their device cookie until drain. */
    lock(m);unsigned count=m->count,kept=0;
    for(unsigned i=0;i<count;i++) {
        struct event event=m->events[(m->head+i)%EVENTS];
        if(event.device->task!=task)m->events[(m->head+kept++)%EVENTS]=event;
    }
    m->count=kept;unlock(m);
    if(!reap(c))return 0;
    for(unsigned i=0;i<DEVICES;i++)if(m->devices[i].ui && m->devices[i].task==task)return 0;
    return 1;
}
int w16ui_multimedia_release(struct w16ui *c) {
    struct w16ui_multimedia *m=c->multimedia;if(!m)return 1;
    if(!c->dying || c->depth || !m->stopped)return 0;
    for(unsigned i=0;i<DEVICES;i++)if(m->devices[i].live)return 0;
    lock(m);m->count=0;unlock(m);
    if(!reap(c))return 0;
    for(unsigned i=0;i<DEVICES;i++)if(m->devices[i].ui)return 0;
    c->ops.release(c->opaque,m);c->multimedia=0;return 1;
}
