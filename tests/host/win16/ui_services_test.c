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
static unsigned temp_length=3,creates;
static const char *temp_text; /* fx-layout L5: the session's GetTempPath answer, when set */
static char created[260];
static uint32_t W32API temp_path(uint32_t cap,char *out){
    if(temp_text){assert(cap>strlen(temp_text));strcpy(out,temp_text);return (uint32_t)strlen(temp_text);}
    assert(cap>temp_length);memset(out,'x',temp_length);memcpy(out,"C:\\",3);out[temp_length]=0;return temp_length;}
static uint32_t W32API ticks(void){return 1;}
static HANDLE W32API create(const char *path,uint32_t access,uint32_t share,void *sa,uint32_t mode,uint32_t flags,HANDLE template){
    (void)access;(void)share;(void)sa;(void)mode;(void)flags;(void)template;assert(strlen(path)<144);creates++;strcpy(created,path);return (HANDLE)1;
}
static int W32API close_file(HANDLE h){assert(h==(HANDLE)1);return 1;}
static uintptr_t resolve(void *o,const char *module,const char *name){
    (void)o;(void)module;
    if(!strcmp(name,"GetTempPathA"))return (uintptr_t)temp_path;
    if(!strcmp(name,"CreateFileA"))return (uintptr_t)create;
    if(!strcmp(name,"CloseHandle"))return (uintptr_t)close_file;
    if(!strcmp(name,"GetTickCount"))return (uintptr_t)ticks;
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
    /* fx-w16r7 #5: exact 144-byte boundary, orphan prevention and a TEMP
     * path near MAX_PATH. ASan catches the old suffix writes at 259. */
    e=(struct w16ui_export){.module="KERNEL",.name="GetTempFileName",.ordinal=97};
    memcpy(memory+256,"PRE",4);a[0]='C';a[1]=0x870100;a[2]=0;a[3]=0x870600;
    const unsigned lengths[]={130,131,259};
    for(unsigned i=0;i<3;i++) {
        temp_length=lengths[i];unsigned before=creates;
        assert(w16ui_begin(&ui,&scope,&empty,0,0));
        int ok=w16ui_kernel_export(&ui,&e,a,&scope,&out);
        if(i==0)assert(ok && out==1 && creates==before+1 && strlen((char *)memory+1536)==143);
        else assert(!ok && ui.error==206 && creates==before);
        w16ui_cancel(&ui,&scope);
    }
    /* fx-layout L5, fx-instexit round 2 (lead decision 1, 2026-11-27): a
     * native session's kernel32 GetTempPath names Windows 98's C:\WINDOWS\TEMP
     * (Resource Kit chapter 5: tmp=c:\windows\temp), the name at which the
     * kernel shows the user's private Temp. KERNEL.92 GetTempDrive names its
     * drive; KERNEL.97 GetTempFileName creates ~PREuuuu.TMP in it and writes
     * the name within the 144-byte Win16 buffer; TF_FORCEDRIVE without a
     * usable drive falls back to the same folder. A TEMP the user points at
     * the long spelling of the private Temp (an inherited value wins) still
     * fits the buffer. */
    static const char *const temps[]={"c:\\WINDOWS\\TEMP\\","c:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Temp\\"};
    static const char *const files[]={"C:\\WINDOWS\\TEMP\\~SET0001.TMP","C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Temp\\~SET0001.TMP"};
    for(unsigned t=0;t<2;t++) {
        temp_text=temps[t];
        e=(struct w16ui_export){.module="KERNEL",.name="GetTempDrive",.ordinal=92};a[0]=0;
        assert(w16ui_begin(&ui,&scope,&empty,0,0) && w16ui_kernel_export(&ui,&e,a,&scope,&out) && out==((uintptr_t)'C'|(uintptr_t)':'<<8|1u<<16));
        w16ui_cancel(&ui,&scope);
        e=(struct w16ui_export){.module="KERNEL",.name="GetTempFileName",.ordinal=97};
        memcpy(memory+256,"SETUP",6);a[1]=0x870100;a[2]=0;a[3]=0x870600;
        static const unsigned drives[]={0,'C',0x80|'Q'};
        for(unsigned i=0;i<3;i++) {
            a[0]=drives[i];unsigned before=creates;memset(memory+1536,0,160);
            assert(w16ui_begin(&ui,&scope,&empty,0,0) && w16ui_kernel_export(&ui,&e,a,&scope,&out) && out==1 && creates==before+1);
            assert(!strcmp((char *)memory+1536,files[t]) && !strcmp(created,(char *)memory+1536));
            w16ui_cancel(&ui,&scope);
        }
    }
    temp_text=0;
    assert(!live && !ui.depth && !ui.copies);w16ui_shutdown(&ui);
    puts("PASS Win16 native session: GetTempDrive and GetTempFileName use the session's C:\\WINDOWS\\TEMP (and an inherited long TEMP) within the 144-byte buffer");
    puts("PASS Win16 services: shared registry roots/DWORD keys, required lengths, large index, segmented string bounds");return 0;
}
