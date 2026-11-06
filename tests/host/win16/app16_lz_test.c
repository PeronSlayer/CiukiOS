/* Independent literal LZEXPAND API and byte expectations, through P3.
 * SPDX-License-Identifier: MIT */
#include "../../../sdk/win16/host/host.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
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
