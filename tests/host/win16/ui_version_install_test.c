/* fx-w16r7 #19-22: synthetic system-file install policy against bounded
 * native file/version seams. SPDX-License-Identifier: MIT */
#include "../../../sdk/win16/ui/internal.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct w16ui ui;
static uint8_t memory[65536],file[256],fixed[52];
static unsigned live,moves,old_deletes,temp_deletes;
static int metadata=1,move_ok=1;
static uint32_t last_error;
static const char temporary[]="C:\\WINDOWS\\SYSTEM\\VER0001.TMP";
static void put32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static int read_guest(void *o,uint32_t p,void *v,uint32_t n){(void)o;if(p>>16!=0x87 || n>65536u-(p&65535))return 0;memcpy(v,memory+(p&65535),n);return 1;}
static int write_guest(void *o,uint32_t p,const void *v,uint32_t n){(void)o;if(p>>16!=0x87 || n>65536u-(p&65535))return 0;memcpy(memory+(p&65535),v,n);return 1;}
static void *allocate(void *o,uint32_t n){(void)o;live++;return calloc(1,n?n:1);}
static void release(void *o,void *p){(void)o;assert(live);live--;free(p);}
static uint32_t W32API system_dir(char *p,uint32_t cap){assert(cap>=18);strcpy(p,"C:\\WINDOWS\\SYSTEM");return 17;}
static uint32_t W32API attributes(const char *p){return !strcmp(p,"C:\\OLD\\USER.EXE")?128:~0u;}
static uint32_t W32API temp_name(const char *dir,const char *prefix,uint32_t unique,char *out){
    assert(!strcmp(dir,"C:\\WINDOWS\\SYSTEM") && !strcmp(prefix,"ver") && !unique);strcpy(out,temporary);return 1;
}
static uint32_t W32API install(unsigned flags,const char *src,const char *dst,const char *sd,const char *dd,const char *cur,char *tmp,uint32_t *cap){
    (void)tmp;(void)cap;assert(flags==1 && !strcmp(src,"SOURCE.EXE") && !strcmp(dst,"VER0001.TMP") && !strcmp(sd,"C:\\MEDIA") && !strcmp(dd,"C:\\WINDOWS\\SYSTEM") && !cur);return 0;
}
static HANDLE W32API create(const char *path,uint32_t access,uint32_t share,void *sa,uint32_t mode,uint32_t flags,HANDLE template){
    (void)access;(void)share;(void)sa;(void)mode;(void)flags;(void)template;assert(!strcmp(path,temporary));return (HANDLE)1;
}
static int W32API read_file(HANDLE h,void *p,uint32_t n,uint32_t *got,void *overlapped){assert(h==(HANDLE)1 && n==sizeof file && !overlapped);memcpy(p,file,n);*got=n;return 1;}
static uint32_t W32API file_size(HANDLE h,uint32_t *high){assert(h==(HANDLE)1 && !high);return sizeof file;}
static int W32API close_file(HANDLE h){assert(h==(HANDLE)1);return 1;}
static uint32_t W32API version_size(const char *p,uint32_t *ignored){assert(!strcmp(p,temporary));*ignored=0;return metadata?sizeof fixed:0;}
static int W32API version_get(const char *p,uint32_t ignored,uint32_t n,void *out){assert(!strcmp(p,temporary) && !ignored && n==sizeof fixed);memcpy(out,fixed,n);return 1;}
static int W32API version_query(const void *p,const char *key,void **value,uint32_t *n){assert(!strcmp(key,"\\"));*value=(void *)p;*n=sizeof fixed;return 1;}
static int W32API remove_file(const char *p){if(!strcmp(p,temporary))temp_deletes++;else {assert(!strcmp(p,"C:\\OLD\\USER.EXE"));old_deletes++;}return 1;}
static int W32API move_file(const char *from,const char *to){assert(!strcmp(from,temporary) && !strcmp(to,"C:\\WINDOWS\\SYSTEM\\USER.EXE"));moves++;last_error=32;return move_ok;}
static uint32_t W32API error(void){return last_error;}
static uintptr_t resolve(void *o,const char *module,const char *symbol){
    (void)o;(void)module;
    static const struct {const char *name;void *fn;} functions[]={
        {"GetSystemDirectoryA",system_dir},{"GetFileAttributesA",attributes},{"GetTempFileNameA",temp_name},
        {"VerInstallFileA",install},{"CreateFileA",create},{"ReadFile",read_file},{"GetFileSize",file_size},{"CloseHandle",close_file},
        {"GetFileVersionInfoSizeA",version_size},{"GetFileVersionInfoA",version_get},{"VerQueryValueA",version_query},
        {"DeleteFileA",remove_file},{"MoveFileA",move_file},{"GetLastError",error}};
    for(unsigned i=0;i<sizeof functions/sizeof *functions;i++)if(!strcmp(symbol,functions[i].name))return (uintptr_t)functions[i].fn;
    return 0;
}
static uint32_t run(unsigned flags){
    struct w16ui_scope s;const struct w16ui_message empty={0};uintptr_t out;
    struct w16ui_export e={.module="VER",.ordinal=9};
    uint32_t a[8]={flags,0x870100,0x870200,0x870300,0x870400,0x870500,0x870600,0x870700};
    uint16_t capacity=64;memcpy(memory+0x700,&capacity,2);memset(memory+0x600,0,64);
    assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_version_export(&ui,&e,a,&s,&out));w16ui_cancel(&ui,&s);
    assert(!live);return (uint32_t)out;
}
int main(void){
    struct w16ui_ops ops={.read=read_guest,.write=write_guest,.allocate=allocate,.release=release,.resolve=resolve};
    w16ui_init(&ui,&ops,0,1);
    strcpy((char *)memory+0x100,"SOURCE.EXE");strcpy((char *)memory+0x200,"USER.EXE");strcpy((char *)memory+0x300,"C:\\MEDIA");
    strcpy((char *)memory+0x400,"C:\\WINDOWS\\SYSTEM");strcpy((char *)memory+0x500,"C:\\OLD");
    put32(fixed,0xfeef04bd);put32(fixed+4,0x10000);put32(fixed+8,0x4000a);put32(fixed+12,2222);put32(fixed+36,1);
    memcpy(file+64,fixed,52);
    /* Same version, application in place of a DLL: TEMPFILE|MISMATCH|DIFFTYPE. */
    assert(run(0)==0x23 && !moves && !old_deletes && !strcmp((char *)memory+0x600,"VER0001.TMP"));
    put32(fixed+36,2);put32(fixed+40,9);assert(run(0)==0x23 && !moves);put32(fixed+40,0);
    /* A high signature in an unversioned non-image is not a resource. */
    put32(file+64+8,0x50000);put32(file+64+36,2);put32(file+64+40,0);
    metadata=0;assert(run(0)==7 && !moves);metadata=1;
    /* Successful replacement removes the old current-directory file. */
    put32(fixed+12,2223);assert(!run(0) && moves==1 && old_deletes==1);
    assert(!run(2) && moves==2 && old_deletes==1); /* DONTDELETEOLD */
    move_ok=0;assert(run(0)==0x2400 && moves==3 && old_deletes==2 && temp_deletes==1);
    w16ui_shutdown(&ui);puts("PASS Win16 system installs: type/subtype, resource provenance, current directory, rename/sharing flags");return 0;
}
