/* Independent WinMM ABI/lifetime seam; native audio mixing is covered by
 * tests/host/win32/audio. SPDX-License-Identifier: MIT */
#include "../../../sdk/win16/ui/internal.h"
#include "../../../sdk/win32/audio/audio.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct w16ui ui;
static uint8_t memory[65536];
static unsigned allocations,wakes,callbacks,closed,revoked,drained=1,timer_mode,input_mode;
static void (W32API *completion)(uintptr_t,unsigned,uintptr_t,uintptr_t,uintptr_t);
static uintptr_t cookie;
static unsigned temporary_live;
static int temporary(void *p,uint32_t size,uint32_t *out){(void)p;assert(!temporary_live && size<=256);temporary_live=1;*out=0x870800;return 1;}
static void free_temporary(void *p,uint32_t at){(void)p;assert(temporary_live && at==0x870800);temporary_live=0;}
/* Independent Win32 field widths, including pointer-size alignment. */
struct wave {char *data;uint32_t bytes,recorded;uintptr_t user;uint32_t flags,loops;void *next;uintptr_t reserved;};
struct midi_header {char *data;uint32_t bytes,recorded;uintptr_t user;uint32_t flags;struct midi_header *next;uintptr_t reserved;uint32_t offset;uintptr_t extra[8];};
static struct midi_header *input_header;
static struct wa_header *retained;
static int read_guest(void *o,uint32_t p,void *out,uint32_t n){
    (void)o;if(revoked || p>>16!=0x87 || n>65536u-(p&65535))return 0;
    memcpy(out,memory+(p&65535),n);return 1;
}
static int write_guest(void *o,uint32_t p,const void *in,uint32_t n){
    (void)o;if(revoked || p>>16!=0x87 || n>65536u-(p&65535))return 0;
    memcpy(memory+(p&65535),in,n);return 1;
}
static void *allocate(void *o,uint32_t n){(void)o;void *p=malloc(n);if(p)allocations++;return p;}
static void release(void *o,void *p){(void)o;assert(allocations);allocations--;free(p);}
static int kernel(void *o,unsigned op,const uint32_t *a,uint32_t *out){(void)o;(void)a;assert(op==36);*out=0x77;return 1;}
static int wake(void *o,uint16_t task){(void)o;assert(task==0x77);wakes++;return 1;}
static int invoke(void *o,uint32_t proc,uint16_t instance,const uint16_t *words,unsigned count,unsigned returns,uint32_t *out){
    (void)o;assert(proc==0x870050 && !instance && count==8 && !returns);
    assert(words[2]==0xaabb && words[3]==0xccdd);
    if(input_mode)assert(words[1]==0x3c1 || words[1]==0x3c2 || (words[1]==0x3c4 && words[4]==0x87 && words[5]==0x100));
    else if(timer_mode)assert(!words[1] && words[4]==0x1122 && words[5]==0x3344 && words[6]==0x5566 && words[7]==0x7788);
    else if(words[1]==0x3bd)assert(words[4]==0x87 && words[5]==0x100 && words[6]==0x1234 && words[7]==0x5678);
    else assert(words[1]==0x3bb || words[1]==0x3bc);
    callbacks++;*out=0;return 1;
}
static unsigned W32API open_wave(uintptr_t *out,unsigned id,const struct wa_format *format,uintptr_t cb,uintptr_t user,unsigned flags){
    assert(id==UINT32_MAX && flags==0x30000 && format->tag==1 && !format->extra);
    completion=(void *)cb;cookie=user;*out=0x1234;
    completion(*out,0x3bb,user,0,0);return 0;
}
static unsigned W32API prepare(uintptr_t handle,struct wa_header *p,unsigned bytes){
    assert(handle==0x1234 && bytes==sizeof(*p) && p->bytes==8 && p->user==0x12345678);
    p->flags|=2;retained=p;return 0;
}
static unsigned W32API submit(uintptr_t handle,struct wa_header *p,unsigned bytes){
    assert(handle==0x1234 && bytes==sizeof(*p) && p==retained && !memcmp(p->data,"12345678",8));
    p->flags|=16;return 0;
}
static unsigned W32API unprepare(uintptr_t handle,struct wa_header *p,unsigned bytes){
    assert(handle==0x1234 && bytes==sizeof(*p) && p==retained);
    if(p->flags&16)return 33;p->flags&=~2u;return 0;
}
static unsigned W32API reset(uintptr_t handle){assert(handle==0x1234);if(retained)retained->flags&=~16u;return 0;}
static unsigned W32API close_wave(uintptr_t handle){assert(handle==0x1234);closed++;drained=0;return 0;}
static int W32API native_drained(uintptr_t instance){assert(instance==cookie);return drained;}
static void W32API native_audio_guard(void){}
static unsigned W32API set_timer(unsigned delay,unsigned resolution,uintptr_t cb,uintptr_t user,unsigned flags) {
    assert(delay==10 && resolution==1 && flags<=1);completion=(void *)cb;cookie=user;return 0x7777;
}
static unsigned W32API kill_timer(unsigned id){assert(id==0x7777);drained=0;return 0;}
static unsigned W32API open_input(uintptr_t *out,unsigned id,uintptr_t cb,uintptr_t user,unsigned flags) {
    assert(!id && flags==0x30000);completion=(void *)cb;cookie=user;*out=0x3333;completion(*out,0x3c1,user,0,0);return 0;
}
static unsigned W32API input_prepare(uintptr_t h,struct midi_header *p,unsigned bytes) {
    assert(h==0x3333 && bytes==sizeof(*p) && p->bytes==8 && p->user==0x12345678);p->flags|=2;input_header=p;return 0;
}
static unsigned W32API input_add(uintptr_t h,struct midi_header *p,unsigned bytes) {
    assert(h==0x3333 && p==input_header && bytes==sizeof(*p));p->flags|=4;return 0;
}
static unsigned W32API input_unprepare(uintptr_t h,struct midi_header *p,unsigned bytes) {
    assert(h==0x3333 && p==input_header && bytes==sizeof(*p));if(p->flags&4)return 65;p->flags&=~2u;return 0;
}
static unsigned W32API input_reset(uintptr_t h){assert(h==0x3333);input_header->flags&=~4u;return 0;}
static unsigned W32API input_close(uintptr_t h){assert(h==0x3333);drained=0;return 0;}
static int resource(void *o,uint16_t instance,const char *type,uint32_t name,const uint8_t **out,uint32_t *size) {
    (void)o;assert(instance==0x97 && name==7 && !strcmp(type,"WAVE"));
    static const uint8_t wave[]={'R','I','F','F',4,0,0,0,'W','A','V','E'};*out=wave;*size=sizeof(wave);return 1;
}
static int W32API sound(const char *data,void *module,uint32_t flags) {
    assert(!module && flags==5 && !memcmp(data,"RIFF",4) && !memcmp(data+8,"WAVE",4));return 1;
}
struct native_mci_open {uintptr_t callback;uint32_t id;uintptr_t type,element,alias;uint32_t style;uintptr_t parent;};
struct native_mci_status {uintptr_t callback,value;uint32_t item,track;};
struct mmioinfo {
    uint32_t flags,fourcc;uintptr_t procedure;uint32_t error;void *task;
    int32_t buffer_bytes;char *buffer,*next,*read_end,*write_end;
    int32_t buffer_offset,disk_offset;uint32_t info[3],reserved[2];uintptr_t handle;
};
static char io_data[16]="buffer snapshot";
static uintptr_t W32API open_io(const char *name,struct mmioinfo *info,uint32_t flags) {
    assert(!strcmp(name,"input.wav") && !flags && !info->procedure);
    *info=(struct mmioinfo){.buffer_bytes=16,.buffer=io_data,.next=io_data+4,.read_end=io_data+16,.write_end=io_data+16,.handle=0x8888};return 0x8888;
}
static unsigned W32API close_io(uintptr_t handle,unsigned flags){assert(handle==0x8888 && !flags);return 0;}
static unsigned W32API get_io(uintptr_t handle,struct mmioinfo *info,unsigned flags) {
    assert(handle==0x8888 && !flags);*info=(struct mmioinfo){.buffer_bytes=16,.buffer=io_data,.next=io_data+8,.read_end=io_data+16,.write_end=io_data+16};return 0;
}
static unsigned W32API set_io(uintptr_t handle,struct mmioinfo *info,unsigned flags) {
    assert(handle==0x8888 && !flags && info->buffer==io_data && info->next==io_data+8);return 0;
}
static int32_t W32API read_io(uintptr_t handle,void *data,int32_t size){assert(handle==0x8888 && size==4);memcpy(data,"DATA",4);return 4;}
static uint32_t W32API command(uint32_t id,uint32_t msg,uintptr_t flags,uintptr_t p) {
    if(msg==0x803) {
        struct native_mci_open *open=(void *)p;assert(!id && flags==0x2600 && !open->callback);
        assert(!strcmp((char *)open->type,"waveaudio") && !strcmp((char *)open->element,"sample.wav") && !strcmp((char *)open->alias,"sample"));
        open->id=0x1234;return 0;
    }
    assert(msg==0x814 && id==0x1234 && flags==0x100);
    struct native_mci_status *status=(void *)p;assert(status->item==2 && status->track==3);status->value=0x12345678;return 0;
}
static uintptr_t resolve(void *o,const char *module,const char *name){
    (void)o;assert(!strcmp(module,"winmm.dll"));
#define EXPORT(n,f) if(!strcmp(name,n))return (uintptr_t)f
    EXPORT("waveOutOpen",open_wave);EXPORT("waveOutPrepareHeader",prepare);EXPORT("waveOutWrite",submit);
    EXPORT("waveOutUnprepareHeader",unprepare);EXPORT("waveOutReset",reset);EXPORT("waveOutClose",close_wave);
    EXPORT("CiukiAudioCallbackDrained",native_drained);
    EXPORT("CiukiAudioLock",native_audio_guard);EXPORT("CiukiAudioUnlock",native_audio_guard);
    EXPORT("timeSetEvent",set_timer);EXPORT("timeKillEvent",kill_timer);EXPORT("PlaySoundA",sound);
    EXPORT("mciSendCommandA",command);
    EXPORT("mmioOpenA",open_io);EXPORT("mmioClose",close_io);EXPORT("mmioGetInfo",get_io);EXPORT("mmioSetInfo",set_io);EXPORT("mmioRead",read_io);
    EXPORT("midiInOpen",open_input);EXPORT("midiInPrepareHeader",input_prepare);EXPORT("midiInAddBuffer",input_add);
    EXPORT("midiInUnprepareHeader",input_unprepare);EXPORT("midiInReset",input_reset);EXPORT("midiInClose",input_close);
    return 0;
}
static uintptr_t call(unsigned ordinal,const uint32_t *a){
    struct w16ui_export e={.module="MMSYSTEM",.ordinal=(uint16_t)ordinal};
    e.name=ordinal==404?"waveOutOpen":ordinal==406?"waveOutPrepareHeader":ordinal==407?"waveOutUnprepareHeader":
        ordinal==408?"waveOutWrite":ordinal==602?"timeSetEvent":ordinal==603?"timeKillEvent":ordinal==3?"PlaySound":"waveOutClose";
    if(ordinal==304)e.name="midiInOpen";
    if(ordinal==306)e.name="midiInPrepareHeader";
    if(ordinal==307)e.name="midiInUnprepareHeader";
    if(ordinal==308)e.name="midiInAddBuffer";
    struct w16ui_scope scope;const struct w16ui_message empty={0};uintptr_t result=99;
    assert(w16ui_begin(&ui,&scope,&empty,0,0));assert(w16ui_multimedia_export(&ui,&e,a,&scope,&result));
    w16ui_cancel(&ui,&scope);return result;
}
int main(void){
    struct w16ui_ops ops={.read=read_guest,.write=write_guest,.huge_read=read_guest,.huge_write=write_guest,
        .allocate=allocate,.release=release,.resolve=resolve,.kernel=kernel,.wake16=wake,.invoke_words=invoke,.named_resource=resource,
        .temporary=temporary,.free_temporary=free_temporary};
    for(unsigned cycle=0;cycle<100;cycle++) {
        memset(memory,0,sizeof(memory));retained=0;revoked=0;callbacks=0;
        w16ui_init(&ui,&ops,0,cycle+1);memory[512]=1;memory[514]=1;
        uint32_t open[]={0x870080,65535,0x870200,0x870050,0xaabbccdd,0x30000};
        assert(!call(404,open) && wakes && !callbacks);
        uint16_t handle;memcpy(&handle,memory+128,2);assert(handle);
        assert(w16ui_multimedia_poll(&ui) && callbacks==1);
        struct w16_wavehdr header={.data=0x870400,.bytes=8,.user=0x12345678};
        memcpy(memory+256,&header,32);memcpy(memory+1024,"12345678",8);
        uint32_t args[]={handle,0x870100,32};
        assert(!call(406,args) && (memory[272]&2));
        assert(!call(408,args) && (memory[272]&16));
        /* Scope destruction and guest mutation cannot invalidate native data. */
        memcpy(memory+1024,"changed!",8);assert(!memcmp(retained->data,"12345678",8));
        assert(call(407,args)==33);
        retained->flags=(retained->flags&~16u)|1;
        completion(0x1234,0x3bd,cookie,(uintptr_t)retained,0x12345678);
        assert(callbacks==1 && (memory[272]&16));
        assert(w16ui_multimedia_poll(&ui) && callbacks==2 && !(memory[272]&16) && (memory[272]&1));
        assert(!call(407,args));
        assert(!w16ui_multimedia_release(&ui));
        if(cycle&1)w16ui_shutdown(&ui);
        assert(w16ui_multimedia_stop(&ui));w16ui_shutdown(&ui);
        /* A fetched native event may still enter before worker join. */
        completion(0x1234,0x3bd,cookie,(uintptr_t)retained,0);
        assert(!w16ui_multimedia_release(&ui));
        completion(0x1234,0x3bc,cookie,0,0);drained=1;
        assert(w16ui_multimedia_release(&ui) && !allocations && !ui.depth && !ui.copies);
    }
    assert(closed==100);
    /* Repeated operations in ONE group reclaim their slots and bytes only
     * after native acknowledgement and bridge notification consumption. */
    w16ui_init(&ui,&ops,0,101);revoked=0;
    for(unsigned cycle=0;cycle<100;cycle++) {
        retained=0;callbacks=0;
        uint32_t open[]={0x870080,65535,0x870200,0x870050,0xaabbccdd,0x30000};
        assert(!call(404,open) && w16ui_multimedia_poll(&ui));
        uint16_t handle;memcpy(&handle,memory+128,2);
        struct w16_wavehdr header={.data=0x870400,.bytes=8,.user=0x12345678};
        memcpy(memory+256,&header,32);memcpy(memory+1024,"12345678",8);uint32_t args[]={handle,0x870100,32};
        assert(!call(406,args) && !call(408,args));
        retained->flags=(retained->flags&~16u)|1;completion(0x1234,0x3bd,cookie,(uintptr_t)retained,0x12345678);
        assert(w16ui_multimedia_poll(&ui) && !call(407,args) && !call(405,args));
        completion(0x1234,0x3bc,cookie,0,0);drained=1;assert(w16ui_multimedia_poll(&ui));
    }
    w16ui_shutdown(&ui);assert(w16ui_multimedia_stop(&ui) && w16ui_multimedia_release(&ui) && !allocations);
    w16ui_init(&ui,&ops,0,102);timer_mode=1;callbacks=0;
    uint32_t timer[]={10,1,0x870050,0xaabbccdd,0};
    assert(call(602,timer));completion(0x7777,0,cookie,0x11223344,0x55667788);
    assert(!callbacks && w16ui_multimedia_poll(&ui) && callbacks==1);
    timer[4]=1;uint32_t periodic[]={0};periodic[0]=(uint32_t)call(602,timer);assert(periodic[0]);
    completion(0x7777,0,cookie,0x11223344,0x55667788);
    assert(w16ui_multimedia_retire_task(&ui,0x88)); /* other task remains live */
    assert(!w16ui_multimedia_retire_task(&ui,0x77));
    drained=1;revoked=1;assert(w16ui_multimedia_retire_task(&ui,0x77));revoked=0;
    assert(callbacks==1);w16ui_shutdown(&ui);assert(w16ui_multimedia_stop(&ui));
    assert(w16ui_multimedia_release(&ui) && !allocations);
    w16ui_init(&ui,&ops,0,103);uint32_t wave[]={7,0x97,0x40005};assert(call(3,wave)==1);
    strcpy((char *)memory+0x300,"waveaudio");strcpy((char *)memory+0x320,"sample.wav");strcpy((char *)memory+0x340,"sample");
    struct w16_mci_open open={.type=0x870300,.element=0x870320,.alias=0x870340};memcpy(memory+0x100,&open,sizeof(open));
    uint32_t mci[]={0,0x803,0x2600,0x870100};assert(!call(701,mci));memcpy(&open,memory+0x100,sizeof(open));assert(open.device==0x1234);
    uint32_t status[]={0,0,2,3};memcpy(memory+0x100,status,sizeof(status));mci[0]=0x1234;mci[1]=0x814;mci[2]=0x100;
    assert(!call(701,mci));memcpy(status,memory+0x100,sizeof(status));assert(status[1]==0x12345678 && !allocations);
    memset(memory+0x100,0,sizeof(struct w16_mmioinfo));strcpy((char *)memory+0x300,"input.wav");
    uint32_t io[]={0x870300,0x870100,0};uint32_t ioh=(uint32_t)call(1210,io);assert(ioh && temporary_live);
    struct w16_mmioinfo info;memcpy(&info,memory+0x100,sizeof(info));
    assert(info.buffer==0x870800 && info.next==0x870804 && info.read_end==0x870810 && info.handle==ioh);
    assert(!memcmp(memory+0x800,io_data,16));
    uint32_t info_args[]={ioh,0x870100,0};assert(!call(1215,info_args));memcpy(&info,memory+0x100,sizeof(info));assert(info.next==0x870808);
    assert(!call(1216,info_args));uint32_t transfer[]={ioh,0x870400,4};assert(call(1212,transfer)==4 && !memcmp(memory+0x400,"DATA",4));
    uint32_t close_args[]={ioh,0};assert(!call(1211,close_args) && !temporary_live);
    memset(memory+0x100,0,sizeof(struct w16_mmioinfo));
    assert(call(1210,io) && temporary_live);
    assert(w16ui_mmio_retire_task(&ui,102) && temporary_live);
    assert(w16ui_mmio_retire_task(&ui,103) && !temporary_live);
    assert(w16ui_mmio_stop(&ui) && !allocations);
    w16ui_init(&ui,&ops,0,104);timer_mode=0;input_mode=1;callbacks=0;
    uint32_t input[]={0x870080,0,0x870050,0xaabbccdd,0x30000};assert(!call(304,input));
    uint16_t in;memcpy(&in,memory+128,2);assert(in && w16ui_multimedia_poll(&ui) && callbacks==1);
    struct w16_midihdr ih={.data=0x870400,.bytes=8,.user=0x12345678};memcpy(memory+256,&ih,sizeof(ih));
    uint32_t ia[]={in,0x870100,sizeof(ih)};assert(!call(306,ia) && !call(308,ia));assert(call(307,ia)==65);
    memcpy(input_header->data,"CAPTURE",7);input_header->recorded=7;input_header->flags=(input_header->flags&~4u)|1;
    completion(0x3333,0x3c4,cookie,(uintptr_t)input_header,0);assert(callbacks==1);
    assert(w16ui_multimedia_poll(&ui) && callbacks==2 && !memcmp(memory+1024,"CAPTURE",7));
    memcpy(&ih,memory+256,sizeof(ih));assert(ih.recorded==7 && !(ih.flags&4));assert(!call(307,ia));
    w16ui_shutdown(&ui);assert(w16ui_multimedia_stop(&ui));drained=1;assert(w16ui_multimedia_release(&ui) && !allocations);
    puts("PASS Win16 multimedia: 100 normal/revoked lifecycles, retained headers, timer drain, named WAVE, MCI open/status, MMIO pointer views and cleanup");
    return 0;
}
