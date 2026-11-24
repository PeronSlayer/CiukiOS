/* Execute each real witness against a separately modelled API boundary.
 * Fail each successful-path operation in turn; no false PASS or leaked owner.
 * SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#define W32API
typedef uint32_t DWORD;
typedef int BOOL;
typedef void *HANDLE;
typedef unsigned UINT;
typedef intptr_t LPARAM;
typedef uintptr_t WPARAM;
static DWORD failed;
static const char *mode_name;
static unsigned calls,fail_at,modules,objects,written_count;
static char written[16][232];
static int gate(void) {return ++calls!=fail_at;}
static char *append(char *out,size_t cap,const char *s) {size_t n=strlen(out);snprintf(out+n,cap-n,"%s",s);return out;}
static void stderr_line(const char *s) {assert(strstr(s,"[rtfm] ")==s);}
static void report(unsigned bit,unsigned step) {if(step)failed|=1u<<bit;}
static int same(const void *a,const void *b,size_t n) {return !memcmp(a,b,n);}
static int equal(const char *a,const char *b) {return !strcmp(a,b);}
static DWORD GetCurrentProcessId(void) {return 42;}
static HANDLE GetModuleHandleA(const char *s) {assert(!s);return (HANDLE)42;}
static void scratch_path(char *out,size_t cap,const char *name) {snprintf(out,cap,"C:\\Temp\\Area42\\%s",name);}
extern HANDLE CreateFileA(const char *,DWORD,DWORD,void *,DWORD,DWORD,HANDLE);
extern BOOL WriteFile(HANDLE,const void *,DWORD,DWORD *,void *);
extern BOOL CloseHandle(HANDLE);
#include "../../../src/probes/win32_rtfm/cxw32zip.inc"

HANDLE LoadLibraryA(const char *s) {assert(s && strstr(s,".dll"));if(!gate())return NULL;modules++;return (HANDLE)(uintptr_t)modules;}
BOOL FreeLibrary(HANDLE h) {assert(h && modules);modules--;return gate();}
#if RTFM_MODE == 16
void *GetProcAddress(HANDLE h,const char *name) {
    assert(h);
    if(!strcmp(name,"GetCurrentProcessId"))return gate() ? (void *)GetCurrentProcessId:NULL;
    assert(!strcmp(name,"CiukiAreaMissingExport42"));return gate() ? NULL:(void *)GetCurrentProcessId;
}
#elif RTFM_MODE == 17
HANDLE GetStdHandle(DWORD which) {assert(which==(DWORD)-10 || which==(DWORD)-11);return (HANDLE)(uintptr_t)which;}
BOOL GetConsoleMode(HANDLE h,DWORD *mode) {assert(h);*mode=3;return gate();}
BOOL WriteConsoleA(HANDLE h,const void *text,DWORD bytes,DWORD *done,void *reserved) {
    assert(h && !reserved && bytes==strlen(text));*done=bytes;return gate();
}
BOOL ReadConsoleA(HANDLE h,void *text,DWORD cap,DWORD *done,void *reserved) {
    assert(h && cap>=4 && !reserved);memcpy(text,"ok\r\n",4);*done=gate() ? 4:3;return 1;
}
#elif RTFM_MODE == 18
static void init_common(void) { }
static char *combine_path(char *out,const char *base,const char *leaf) {
    assert(!strcmp(base,"C:\\Area42") && !strcmp(leaf,"child.txt"));
    strcpy(out,"C:\\Area42\\child.txt");return gate() ? out:NULL;
}
void *GetProcAddress(HANDLE h,const char *name) {
    assert(h);if(!gate())return NULL;
    if(!strcmp(name,"InitCommonControls"))return (void *)init_common;
    assert(!strcmp(name,"PathCombineA"));return (void *)combine_path;
}
HANDLE CreateWindowExA(DWORD ex,const char *cls,const char *title,DWORD style,int x,int y,int w,int h,HANDLE parent,HANDLE menu,HANDLE instance,void *p) {
    assert(!ex && !*title && !style && !x && !y && w==200 && h==100 && !parent && !menu && instance && !p);
    assert(!strcmp(cls,"SysListView32") || !strcmp(cls,"RichEdit20A"));
    if(!gate())return NULL;objects++;return (HANDLE)(uintptr_t)(!strcmp(cls,"SysListView32") ? 100:101);
}
BOOL DestroyWindow(HANDLE h) {assert(h && objects);objects--;return gate();}
intptr_t SendMessageA(HANDLE h,UINT message,WPARAM w,LPARAM l) {
    assert(h);
    if(message==0x1004) {assert((uintptr_t)h==100 && !w && !l);return gate() ? 0:1;}
    if(message==0xc) {assert(!strcmp((char *)l,"Rich42") && !w);return gate();}
    assert(message==0xd && w>=7);memcpy((void *)l,"Rich42",7);return gate() ? 6:0;
}
#elif RTFM_MODE == 19
struct value {char target[260],cwd[260],args[64],icon[260];uint16_t key;int show,index;};
static struct value saved;
static struct object {cx_obj interface;struct value value;} pool[4];
static unsigned next_object,initializations;
static cx_hr initialize(void *p) {assert(!p);if(!gate())return -1;initializations++;return 0;}
static void uninitialize(void) {assert(initializations);initializations--;}
static struct object *object(cx_obj *p) {return (struct object *)p;}
static DWORD release(cx_obj *p) {assert(p && objects);objects--;return 0;}
static cx_hr query(cx_obj *p,const cx_guid *id,void **out) {
    assert(p && id->a==0x10b);if(!gate())return -1;objects++;*out=p;return 0;
}
static cx_hr set_path(cx_obj *p,const char *s) {strcpy(object(p)->value.target,s);return gate()?0:-1;}
static cx_hr set_cwd(cx_obj *p,const char *s) {strcpy(object(p)->value.cwd,s);return gate()?0:-1;}
static cx_hr set_args(cx_obj *p,const char *s) {strcpy(object(p)->value.args,s);return gate()?0:-1;}
static cx_hr set_key(cx_obj *p,uint16_t key) {object(p)->value.key=key;return gate()?0:-1;}
static cx_hr set_show(cx_obj *p,int show) {object(p)->value.show=show;return gate()?0:-1;}
static cx_hr set_icon(cx_obj *p,const char *s,int index) {strcpy(object(p)->value.icon,s);object(p)->value.index=index;return gate()?0:-1;}
static void wide_path(const uint16_t *path) {
    const char *want="C:\\Temp\\Area42\\roundtrip.lnk";
    for(unsigned i=0;i<=strlen(want);i++)assert(path[i]==(unsigned char)want[i]);
}
/* IPersistFile has a distinct interface pointer/vtable. */
static cx_obj persistence[2];static cx_obj *owners[2];
static cx_hr persist_save(cx_obj *p,const uint16_t *path,BOOL remember) {
    wide_path(path);assert(remember);saved=object(owners[p-persistence])->value;return gate()?0:-1;
}
static cx_hr persist_load(cx_obj *p,const uint16_t *path,DWORD flags) {
    wide_path(path);assert(!flags);object(owners[p-persistence])->value=saved;return gate()?0:-1;
}
static cx_hr query_persist(cx_obj *p,const cx_guid *id,void **out) {
    (void)query;assert(id->a==0x10b);if(!gate())return -1;
    unsigned n=p==&pool[0].interface?0:1;owners[n]=p;*out=&persistence[n];objects++;return 0;
}
static cx_hr get_path(cx_obj *p,char *s,int cap,void *data,DWORD flags) {assert(cap>=260 && !data && flags==4);strcpy(s,object(p)->value.target);return gate()?0:-1;}
static cx_hr get_cwd(cx_obj *p,char *s,int cap) {assert(cap>=260);strcpy(s,object(p)->value.cwd);return gate()?0:-1;}
static cx_hr get_args(cx_obj *p,char *s,int cap) {assert(cap>=64);strcpy(s,object(p)->value.args);return gate()?0:-1;}
static cx_hr get_key(cx_obj *p,uint16_t *key) {*key=object(p)->value.key;return gate()?0:-1;}
static cx_hr get_show(cx_obj *p,int *show) {*show=object(p)->value.show;return gate()?0:-1;}
static cx_hr get_icon(cx_obj *p,char *s,int cap,int *index) {assert(cap>=260);strcpy(s,object(p)->value.icon);*index=object(p)->value.index;return gate()?0:-1;}
static const void *const link_vt[]={query_persist,0,release,get_path,0,0,0,0,get_cwd,set_cwd,get_args,set_args,get_key,set_key,get_show,set_show,get_icon,set_icon,0,0,set_path};
static const void *const persist_vt[]={0,0,release,0,0,persist_load,persist_save};
static cx_hr create(const cx_guid *cls,void *outer,DWORD context,const cx_guid *iid,void **out) {
    assert(cls->a==0x21401 && !outer && context==1 && iid->a==0x214ee && next_object<4);
    if(!gate())return -1;
    pool[next_object].interface.vt=link_vt;*out=&pool[next_object++];objects++;
    persistence[0].vt=persistence[1].vt=persist_vt;return 0;
}
void *GetProcAddress(HANDLE h,const char *name) {
    assert(h);if(!gate())return NULL;
    if(!strcmp(name,"CoInitialize"))return (void *)initialize;
    if(!strcmp(name,"CoUninitialize"))return (void *)uninitialize;
    assert(!strcmp(name,"CoCreateInstance"));return (void *)create;
}
#elif RTFM_MODE == 20
DWORD GetModuleFileNameA(HANDLE h,char *out,DWORD cap) {
    assert(!h && cap==260);strcpy(out,"C:\\Stage\\stage.exe");return gate() ? (DWORD)strlen(out):cap;
}
HANDLE CreateFileA(const char *s,DWORD access,DWORD share,void *security,DWORD creation,DWORD flags,HANDLE template) {
    assert(!strcmp(s,"C:\\Stage\\ran.txt") && access==0x40000000u && !share && !security && creation==1 && flags==0x80 && !template);
    if(!gate())return (HANDLE)(intptr_t)-1;objects++;return (HANDLE)5;
}
BOOL WriteFile(HANDLE h,const void *data,DWORD bytes,DWORD *done,void *overlap) {
    assert(h && bytes==7 && !memcmp(data,"Stage42",7) && !overlap);*done=gate()?7:0;return 1;
}
BOOL CloseHandle(HANDLE h) {assert(h && objects);objects--;return gate();}
#endif
int main(void)
{
    run();assert(!failed && !modules && !objects);unsigned total=calls;
    for(unsigned n=1;n<=total;n++) {
        calls=failed=written_count=0;fail_at=n;memset(written,0,sizeof(written));
#if RTFM_MODE == 19
        next_object=initializations=0;memset(pool,0,sizeof(pool));memset(&saved,0,sizeof(saved));
#endif
        run();assert(failed && !modules && !objects);
#if RTFM_MODE == 19
        assert(!initializations);
#endif
    }
    printf("PASS cxw32zip mode=%u failure_points=%u\n",RTFM_MODE,total);
}
