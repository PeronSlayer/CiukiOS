/* Shared registry and bounded-string adapter oracles. SPDX-License-Identifier: MIT */
#include "../../../sdk/win16/ui/internal.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct w16ui ui;static uint8_t memory[65536];static unsigned live;
static int read_guest(void *o,uint32_t p,void *out,uint32_t n){(void)o;if(p>>16!=0x87 || n>65536u-(p&65535))return 0;memcpy(out,memory+(p&65535),n);return 1;}
static int write_guest(void *o,uint32_t p,const void *in,uint32_t n){(void)o;if(p>>16!=0x87 || n>65536u-(p&65535))return 0;memcpy(memory+(p&65535),in,n);return 1;}
static void *allocate(void *o,uint32_t n){(void)o;void *p=malloc(n);if(p)live++;return p;}
static void release(void *o,void *p){(void)o;assert(live);live--;free(p);}
static uint32_t W32API open_key(uint32_t key,const char *path,uint32_t *out){assert(key==0x80000000 && !strcmp(path,"Ciuki.fixture"));*out=0x12345678;return 0;}
static uint32_t W32API query(uint32_t key,const char *path,char *out,uint32_t *size){
    assert(key==0x12345678 && !path);unsigned n=*size;*size=4;if(n<4)return 234;if(out)memcpy(out,"dog",4);return 0;
}
static uint32_t W32API enum_key(uint32_t key,uint32_t index,char *out,uint32_t size){
    assert(key==0x12345678 && index==65536 && size==32);memcpy(out,"key",4);return 0;
}
static uintptr_t resolve(void *o,const char *module,const char *name){
    (void)o;assert(!strcmp(module,"advapi32.dll"));
    if(!strcmp(name,"RegOpenKeyA"))return (uintptr_t)open_key;
    if(!strcmp(name,"RegQueryValueA"))return (uintptr_t)query;
    if(!strcmp(name,"RegEnumKeyA"))return (uintptr_t)enum_key;return 0;
}
int main(void){
    struct w16ui_ops ops={.read=read_guest,.write=write_guest,.allocate=allocate,.release=release,.resolve=resolve};
    w16ui_init(&ui,&ops,0,1);strcpy((char *)memory+256,"Ciuki.fixture");
    struct w16ui_scope scope;const struct w16ui_message empty={0};uintptr_t out;
    struct w16ui_export e={.module="SHELL",.ordinal=1};uint32_t a[]={1,0x870100,0x870200,0};
    assert(w16ui_begin(&ui,&scope,&empty,0,0) && w16ui_shell_export(&ui,&e,a,&scope,&out) && !out);
    uint32_t key;memcpy(&key,memory+512,4);assert(key==0x12345678);w16ui_cancel(&ui,&scope);
    a[0]=key;a[1]=0;a[2]=0x870300;a[3]=0x870400;uint32_t size=2;memcpy(memory+1024,&size,4);memory[768]=0x55;
    e.ordinal=6;assert(w16ui_begin(&ui,&scope,&empty,0,0) && w16ui_shell_export(&ui,&e,a,&scope,&out) && out==234);
    memcpy(&size,memory+1024,4);assert(size==4 && memory[768]==0x55);w16ui_cancel(&ui,&scope);
    assert(w16ui_begin(&ui,&scope,&empty,0,0) && w16ui_shell_export(&ui,&e,a,&scope,&out) && !out && !strcmp((char *)memory+768,"dog"));
    w16ui_cancel(&ui,&scope);a[1]=65536;a[3]=32;e.ordinal=7;
    assert(w16ui_begin(&ui,&scope,&empty,0,0) && w16ui_shell_export(&ui,&e,a,&scope,&out) && !out && !strcmp((char *)memory+768,"key"));
    w16ui_cancel(&ui,&scope);
    strcpy((char *)memory+256,"abcdef");a[0]=0x87fffd;a[1]=0x870100;a[2]=3;
    e=(struct w16ui_export){.module="KERNEL",.name="lstrcpy"};
    assert(w16ui_begin(&ui,&scope,&empty,0,0) && !w16ui_kernel_export(&ui,&e,a,&scope,&out) && ui.error==487);
    w16ui_cancel(&ui,&scope);e.name="lstrcpyn";
    assert(w16ui_begin(&ui,&scope,&empty,0,0) && w16ui_kernel_export(&ui,&e,a,&scope,&out) && out==a[0]);
    assert(!memcmp(memory+65533,"ab",3));w16ui_cancel(&ui,&scope);
    memcpy(memory+65533,"ABC",3);a[0]=0x870600;a[1]=0x87fffd;
    assert(w16ui_begin(&ui,&scope,&empty,0,0) && w16ui_kernel_export(&ui,&e,a,&scope,&out));
    assert(!memcmp(memory+1536,"AB",3));w16ui_cancel(&ui,&scope);
    assert(!live && !ui.depth && !ui.copies);w16ui_shutdown(&ui);
    puts("PASS Win16 services: shared registry roots/DWORD keys, required lengths, large index, segmented string bounds");return 0;
}
