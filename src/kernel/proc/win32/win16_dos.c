/* Win16 protected-mode frontend to the single VMM DOS file personality.
 * No DOS VM, second file policy or physical low-memory mapping.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/w32_objects.h>
#include <ciuki/storage.h>
#include "../../vm/dos_file.h"
#include "../../../../sdk/win16/rt/desc16.h"
#define W16_DOS_PINS 128u
struct w16_dos_session {
    struct process *process;
    struct dos_file files;
    struct vfs_table table;
    struct ua_pin pins[W16_DOS_PINS];
    uint32_t pin_count;
    struct {uint16_t selector;uint32_t low,high;} descriptors[64];
    uint32_t descriptor_count;
    uint16_t backing;
    bool table_live,busy;
};
static bool descriptor(struct w16_dos_session *s,uint16_t sel,uint32_t *lo,uint32_t *hi) {
    /* fx-inst-win16: an LDT selector of any RPL names its entry (a Windows
     * moveable handle is the selector minus one, RPL 2, and programs pass
     * it in DS; desc16.h w16_frame_data_ok). */
    if(!(sel&4u))return false;
    sel=(uint16_t)(sel|3u);
    for(unsigned n=0;n<s->descriptor_count;n++)if(s->descriptors[n].selector==sel) {
        *lo=s->descriptors[n].low;*hi=s->descriptors[n].high;return true;
    }
    struct w16_host *h=s->process->w32->w16_host;unsigned i=sel>>3;
    if((sel&7)!=7 || !h || i>=h->capacity || !h->allocated[i] || s->descriptor_count==64)return false;
    *lo=(uint32_t)h->ldt[i];*hi=(uint32_t)(h->ldt[i]>>32);
    unsigned n=s->descriptor_count++;s->descriptors[n].selector=sel;s->descriptors[n].low=*lo;s->descriptors[n].high=*hi;
    return true;
}
static uint32_t linear(void *p,uint16_t sel,uint16_t off) {
    struct w16_dos_session *s=p;uint32_t lo,hi;
    if(!descriptor(s,sel,&lo,&hi))return UINT32_MAX;
    uint32_t base=w16_desc_base(lo,hi);
    if(!w16_desc_present(hi) || w16_desc_system(hi) || w16_desc_dpl(hi)!=3 || base>UINT32_MAX-off)return UINT32_MAX;
    return base+off;
}
static bool segment_check(void *p,uint16_t sel,uint16_t off,size_t bytes,bool write) {
    struct w16_dos_session *s=p;uint32_t lo,hi;
    if(bytes>65536u-off || !descriptor(s,sel,&lo,&hi))return false;
    uint32_t limit=w16_desc_limit_bytes(lo,hi);
    if(!w16_desc_present(hi) || w16_desc_system(hi) || w16_desc_dpl(hi)!=3 ||
       (write?!w16_desc_writable_data(hi):(w16_desc_code(hi)&&!w16_desc_readable_code(hi))))return false;
    if(w16_desc_expand_down(hi))return off>limit;
    return off<=limit && (!bytes || bytes-1<=limit-off);
}
static bool check(void *p,uint32_t address,size_t bytes,bool write) {
    struct w16_dos_session *s=p;
    if(!bytes)return true;
    if(address<CIUKI_W32_LOW || address>=CIUKI_W32_APP_LIMIT || bytes>CIUKI_W32_APP_LIMIT-address)return false;
    for(unsigned i=0;i<s->pin_count;i++)if(s->pins[i].base<=address && s->pins[i].end>=address+bytes && (!write || s->pins[i].write))return true;
    if(s->pin_count==W16_DOS_PINS)return false;
    uint32_t base=address&~(PAGE_SIZE-1u),end=PAGE_ALIGN_UP(address+(uint32_t)bytes);
    if(ua_pin(s->process->memory,&s->pins[s->pin_count],base,end-base,write))return false;
    s->pin_count++;return true;
}
static void read_guest(void *p,uint32_t address,void *out,size_t bytes) {
    struct w16_dos_session *s=p;(void)ua_read(s->process->memory,out,address,(uint32_t)bytes);
}
static void write_guest(void *p,uint32_t address,const void *in,size_t bytes) {
    struct w16_dos_session *s=p;(void)ua_write(s->process->memory,address,in,(uint32_t)bytes);
}
static void release_pins(void *p) {
    struct w16_dos_session *s=p;
    while(s->pin_count)ua_unpin(s->process->memory,&s->pins[--s->pin_count]);
    s->descriptor_count=0;
}
static uint64_t wall(void *p){(void)p;return g_ticks*1000u;}
static void pause_io(void *p){(void)p;task_sleep_ms(1);}
static bool stopped(void *p){return ((struct w16_dos_session *)p)->process->state!=PROC_LIVE;}
static bool critical(void *p,uint64_t token,const struct dos_file_frame *f,uint8_t flags,uint8_t cause) {
    (void)p;(void)token;(void)f;(void)flags;(void)cause;return false; /* SEM_FAILCRITICALERRORS */
}
static int start(struct process *p,uint16_t backing) {
    struct storage *storage=storage_get();if(!storage || !storage->ready)return -FS_ENXIO;
    uint32_t charge=sizeof(struct w16_dos_session);
    if(charge>4u*1024u*1024u-p->w32->private_bytes)return -FS_ENOMEM;
    struct w16_dos_session *s=w32_alloc(charge);if(!s)return -FS_ENOMEM;
    memset(s,0,charge);s->process=p;s->backing=backing;
    struct dos_file_ops ops={.check=check,.read=read_guest,.write=write_guest,.release=release_pins,
        .wall=wall,.monitor=wall,.pause=pause_io,.critical=critical,.stopped=stopped,.arg=s};
    dos_file_init(&s->files,p->pid,p->w32->w16_group->generation,&ops);
    s->files.protected_address=linear;s->files.protected_check=segment_check;
    int e=vfs_table_init_subject(&storage->vfs,&s->table,2,p->subject);
    if(!e)s->table_live=true;
    for(unsigned drive=0;!e && drive<26;drive++)if(vfs_drive_present(&storage->vfs,drive))
        e=dos_file_map(&s->files,drive,&s->table,drive,false);
    struct dos_file_binding binding={.sda={0,backing},.sda_bytes=128,.lists={128,backing},
        .sft={256,backing},.sft_count=128,.indos={144,backing},.media={160,backing},
        .selected_psp={192,backing},.dta={194,backing}};
    if(!e)e=dos_file_bind(&s->files,&binding);
    static const char *const names[]={"CON","AUX","PRN","NUL"};
    for(unsigned i=0;!e && i<4;i++) {
        uint16_t off=(uint16_t)(8192+32*i);uint32_t at=linear(s,backing,off);uint8_t driver[18]={0};driver[5]=0x80;
        if(!segment_check(s,backing,off,sizeof(driver),true) || !check(s,at,sizeof(driver),true))e=-FS_EINVAL;
        else {write_guest(s,at,driver,sizeof(driver));release_pins(s);e=dos_file_register_device(&s->files,names[i],(struct dos_file_far){off,backing},0x83);}
    }
    if(e){release_pins(s);if(s->table_live)vfs_table_destroy(&s->table);w32_free(s,charge);return e;}
    p->w32->w16_host->dos=s;
    w32_accounts.metadata_bytes-=charge;p->w32->private_bytes+=charge;w32_accounts.private_bytes+=charge;
    return 0;
}
uint32_t w32_win16_dos_call(struct proc_thread *t,struct ciuki_w32_win16_dos_args *a) {
    struct process *p=t->process;
    if(!p->w32 || !p->w32->w16_host){a->error=5;return W32_STATUS_ACCESS_DENIED;}
    struct w16_host *h=p->w32->w16_host;
    int e=0;
    if(a->action==W32_W16_DOS_OPEN && !h->dos)e=start(p,a->backing);
    if(e){a->error=e==-FS_ENOMEM?8:87;return 0;}
    struct w16_dos_session *s=h->dos;
    if(!s){a->error=6;return 0;}
    if(s->busy){a->error=170;return 0;}s->busy=true;
    if(a->action==W32_W16_DOS_OPEN) {
        e=dos_file_lifecycle(&s->files,DOS_FILE_PSP_CREATE,a->psp,s->files.owning,(struct dos_file_far){0x100,a->psp});
    } else if(a->action==W32_W16_DOS_CLOSE) {
        e=dos_file_lifecycle(&s->files,DOS_FILE_PROCESS_EXIT,a->psp,0,(struct dos_file_far){0});
    } else {
        e=dos_file_lifecycle(&s->files,DOS_FILE_PSP_SELECT,a->psp,0,(struct dos_file_far){0});
        if(!e) {
            struct dos_file_frame frame={.ax=a->ax,.bx=a->bx,.cx=a->cx,.dx=a->dx,.ds=a->ds,.es=a->es,
                .si=a->si,.di=a->di,.bp=a->bp,.flags=a->flags};
            enum dos_file_result result=dos_file_dispatch(&s->files,&frame,DOS_FILE_HOST,0x21);
            if(result==DOS_FILE_PENDING)result=dos_file_complete(&s->files,s->files.token,3,&frame);
            if(result!=DOS_FILE_DONE){frame.ax=1;frame.flags|=1;}
            a->ax=frame.ax;a->bx=frame.bx;a->cx=frame.cx;a->dx=frame.dx;a->ds=frame.ds;a->es=frame.es;
            a->si=frame.si;a->di=frame.di;a->bp=frame.bp;a->flags=frame.flags;
        }
    }
    release_pins(s);s->busy=false;
    if(e){struct dos_file_error error;dos_file_error_from_fs(&error,e,false);a->error=error.code;}
    return 0;
}
void w32_win16_dos_cleanup(struct process *p) {
    struct w16_dos_session *s=p->w32->w16_host->dos;if(!s)return;
    dos_file_cancel(&s->files);release_pins(s);if(s->table_live)vfs_table_destroy(&s->table);
    uint32_t charge=sizeof(*s);p->w32->w16_host->dos=0;
    p->w32->private_bytes-=charge;w32_accounts.private_bytes-=charge;w32_accounts.metadata_bytes+=charge;w32_free(s,charge);
}
