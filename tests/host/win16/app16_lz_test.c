/* Independent literal LZEXPAND API and byte expectations, through P3.
 * SPDX-License-Identifier: MIT */
#include "../../../sdk/win16/host/host.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
struct app16_dos_fault {unsigned mode,at,keep,calls;};
extern struct app16_dos_fault app16_dos_fault;
/* fx-wormsinst: every LZEXPAND entry point over a DOS backend that fails or
 * lies: short reads, a read fault at each call number, a transport error at
 * each call number, a byte count larger than asked. A clean result is a
 * negative error or a count not above the request; the guest buffers beyond
 * the request keep their bytes (the canary) and nothing else is touched. */
static void lz_one_pass(struct w16_host *h,unsigned task,uint16_t handle,uint8_t *data,uint32_t p,const char *label) {
    static const char *names[]={"A:\\NOTEPAD.EX_","CIUKI.TXT"};
    for(unsigned n=0;n<2;n++) {
        strcpy((char *)data,names[n]);strcpy((char *)data+128,"C:\\FAULT.TXT");
        memset(data+1024,0x5a,2048);
        uint32_t a[3]={p,p+256,0};
        int32_t source=(int32_t)w16_host_lz(h,task,2,a);                 /* LZOpenFile */
        if(source>=0) {
            a[0]=(uint32_t)source;a[1]=p+1024;a[2]=9;
            int32_t got=(int32_t)w16_host_lz(h,task,5,a);               /* LZRead 9 */
            assert(got<=9);
            for(unsigned i=9;i<2048;i++)if(got<0 || (unsigned)got<=i)assert(data[1024+i]==0x5a);
            a[1]=0;a[2]=0;w16_host_lz(h,task,4,a);                       /* LZSeek */
            a[0]=(uint32_t)source;w16_host_lz(h,task,6,a);               /* LZClose */
        }
        strcpy((char *)data,names[n]);
        a[0]=p;a[1]=p+1024;
        int32_t expanded=(int32_t)w16_host_lz(h,task,10,a);            /* GetExpandedName */
        assert(expanded==1 || expanded<0);
        strcpy((char *)data,names[n]);
        int32_t raw=w16_host_openfile(h,task,p,p+256,0);
        if(raw>=0) {
            a[0]=(uint32_t)raw;int32_t lz=(int32_t)w16_host_lz(h,task,3,a);   /* LZInit */
            assert(lz==raw || lz<0 || (lz>=0x400 && lz<0x410));
            if(lz>=0x400) {
                int32_t dest=w16_host_openfile(h,task,p+128,p+512,0x1000);
                if(dest>=0) {a[0]=(uint32_t)lz;a[1]=(uint32_t)dest;int32_t copied=(int32_t)w16_host_lz(h,task,8,a);(void)copied;  /* CopyLZFile */
                    a[0]=(uint32_t)dest;w16_host_lz(h,task,6,a);}
                a[0]=(uint32_t)lz;w16_host_lz(h,task,6,a);
            } else {a[0]=(uint32_t)raw;w16_host_lz(h,task,6,a);}
        }
    }
    (void)label;
}
void app16_lz_fault_checks(struct w16_host *h,unsigned task) {
    uint16_t handle;assert(!w16_global_alloc(&h->globals,0,4096,0,&handle));
    uint32_t n;uint8_t *data=w16_global_pointer(&h->globals,handle,&n);uint32_t p=w16_far(handle,0);
    for(unsigned at=1;at<=40;at++) {
        app16_dos_fault=(struct app16_dos_fault){1,at,0,0};lz_one_pass(h,task,handle,data,p,"fault");
        app16_dos_fault=(struct app16_dos_fault){4,at,0,0};lz_one_pass(h,task,handle,data,p,"transport");
    }
    for(unsigned keep=0;keep<=14;keep++) {app16_dos_fault=(struct app16_dos_fault){2,0,keep,0};lz_one_pass(h,task,handle,data,p,"short");}
    app16_dos_fault=(struct app16_dos_fault){3,0,0,0};lz_one_pass(h,task,handle,data,p,"oversize");
    app16_dos_fault=(struct app16_dos_fault){0};
    assert(!w16_global_free(&h->globals,handle));
    puts("PASS LZEXPAND over a failing DOS backend: read faults and transport errors at every call, short reads, oversized counts");
}
void app16_lz_checks(struct w16_host *h,unsigned task) {
    uint16_t handle;assert(!w16_global_alloc(&h->globals,0,4096,0,&handle));
    uint32_t n;uint8_t *data=w16_global_pointer(&h->globals,handle,&n);uint32_t p=w16_far(handle,0);
    strcpy((char *)data,"A:\\NOTEPAD.EX_");strcpy((char *)data+128,"C:\\EXPANDED.TXT");
    uint32_t a[3]={0};assert(w16_host_lz(h,task,7,a)==1);assert(!w16_host_lz(h,task,9,a));
    a[0]=p;a[1]=p+256;a[2]=0;uint32_t source=w16_host_lz(h,task,2,a);assert(source>=0x400 && source<0x410);
    a[0]=p+128;a[1]=p+512;a[2]=0x1000;uint32_t dest=w16_host_lz(h,task,2,a);assert(dest<0x400);
    a[0]=source;a[1]=dest;assert(w16_host_lz(h,task,1,a)==4);
    a[0]=source;a[1]=(uint32_t)-2;a[2]=2;assert(w16_host_lz(h,task,4,a)==2);
    a[1]=p+1024;a[2]=9;assert(w16_host_lz(h,task,5,a)==2 && !memcmp(data+1024,"of",2));
    assert(!w16_host_lz(h,task,5,a));a[0]=source;w16_host_lz(h,task,6,a);a[0]=dest;w16_host_lz(h,task,6,a);
    a[0]=p;a[1]=p+1024;assert(w16_host_lz(h,task,10,a)==1 && !strcmp((char *)data+1024,"A:\\NOTEPAD.EXE"));
    int32_t raw=w16_host_openfile(h,task,p,p+256,0);assert(raw>=0);a[0]=(uint32_t)raw;
    source=w16_host_lz(h,task,3,a);assert(source>=0x400 && source<0x410);a[0]=source;w16_host_lz(h,task,6,a);
    strcpy((char *)data,"CIUKI.TXT");raw=w16_host_openfile(h,task,p,p+256,0);assert(raw>=0);a[0]=(uint32_t)raw;
    assert(w16_host_lz(h,task,3,a)==(uint32_t)raw);
    a[0]=(uint32_t)raw;a[1]=p+1024;a[2]=4;assert(w16_host_lz(h,task,5,a)==4 && !memcmp(data+1024,"woof",4));
    a[0]=(uint32_t)raw;a[1]=0;a[2]=0;assert(!w16_host_lz(h,task,4,a));
    dest=(uint32_t)w16_host_openfile(h,task,p+128,p+512,0x1000);a[0]=(uint32_t)raw;a[1]=dest;
    assert(w16_host_lz(h,task,8,a)==4);a[0]=(uint32_t)raw;w16_host_lz(h,task,6,a);a[0]=dest;w16_host_lz(h,task,6,a);
    a[0]=0x40f;a[1]=p+1024;a[2]=1;assert((int32_t)w16_host_lz(h,task,5,a)==-1);
    strcpy((char *)data,"C:\\ABSENT.EX_");a[0]=p;a[1]=p+1024;
    assert((int32_t)w16_host_lz(h,task,10,a)==-7);
    assert(!w16_global_free(&h->globals,handle));puts("PASS LZEXPAND all ten ordinals: SZDD, plain copy, seek/read/EOF, close and invalid handles");
}
