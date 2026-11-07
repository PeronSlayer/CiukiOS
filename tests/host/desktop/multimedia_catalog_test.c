/* Original-media substitute: independently linked PE DriverProc module.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/control/multimedia.h"
#include <w32/base.h>
/* Real WinMM lifecycle with an authored foreign DriverProc. */
uintptr_t OpenDriver(const WCHAR *,const WCHAR *,intptr_t);
intptr_t CloseDriver(uintptr_t,uintptr_t,uintptr_t);
uintptr_t GetDriverModuleHandle(uintptr_t);
#define W32API
#include "../../../sdk/win32/codecs/properties.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include <sched.h>
static unsigned calls[64],count,mode,modules;
static pthread_mutex_t calls_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_barrier_t close_barrier;
static unsigned parallel_close;
static void *open_thread(void *arg)
{assert(!OpenDriver(arg,NULL,0));return NULL;}
static void *close_thread(void *arg)
{assert(CloseDriver((uintptr_t)arg,0,0));return NULL;}
void *LoadLibraryA(const char *p) {assert(!strcmp(p,"fixture.acm") || !strcmp(p,"caf\xc3\xa9.acm"));__atomic_add_fetch(&modules,1,__ATOMIC_SEQ_CST);return (void *)123;}
int FreeLibrary(void *p) {assert(p==(void *)123 && __atomic_load_n(&modules,__ATOMIC_SEQ_CST));__atomic_sub_fetch(&modules,1,__ATOMIC_SEQ_CST);return 1;}
void Sleep(uint32_t n) {(void)n;sched_yield();}
static intptr_t driver(uintptr_t id,uintptr_t module,uint32_t msg,uintptr_t p1,uintptr_t p2)
{
    assert(GetDriverModuleHandle(module)==123 && !p2);
    pthread_mutex_lock(&calls_lock);calls[count++]=msg;pthread_mutex_unlock(&calls_lock);
    if((msg==4 || (msg==3 && mode==5)) && parallel_close) {int e=pthread_barrier_wait(&close_barrier);assert(!e || e==PTHREAD_BARRIER_SERIAL_THREAD);}
    if(msg==1)return mode==1 ? 0 : 1;if(msg==3)return mode==2 || mode==5 ? 0 : 456;
    if(msg==8)return mode==3 ? 0 : 1;
    if(msg==4 && mode==4)return 0;
    if(msg==7) {assert(id==456 && p1==42);return 1;}
    return 1;
}
void *GetProcAddress(void *module,const char *name) {assert(module==(void *)123 && !strcmp(name,"DriverProc"));return (void *)driver;}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);assert(argc==2);struct cp_mm_view v;assert(!cp_mm_catalog(argv[1],&v));assert(v.count==1 && !strcmp(v.codecs[0].name,"fixture.acm") && v.codecs[0].image_bytes>=4096);
    WCHAR name[260];assert(cp_codec_utf16("fixture.acm",name));
    uintptr_t h=OpenDriver(name,NULL,0);assert(h && cp_codec_configure(h,42)==1 && CloseDriver(h,0,0));
    const unsigned expected[]={1,2,3,8,7,4,5,6};assert(count==8 && !memcmp(calls,expected,sizeof(expected)) && !modules);
    assert(!GetDriverModuleHandle(h) && !SendDriverMessage(h,8,0,0) && !CloseDriver(h,0,0));
    for(mode=1;mode<4;mode++) {count=0;h=OpenDriver(name,NULL,0);if(h) {assert(cp_codec_configure(h,42)<0);assert(CloseDriver(h,0,0));}else assert(mode<3);assert(!modules);}
    mode=0;count=0;h=OpenDriver(name,NULL,0);uintptr_t second=OpenDriver(name,NULL,0);assert(h && second && h!=second);
    assert(count==4 && calls[0]==1 && calls[3]==3);assert(CloseDriver(h,0,0) && modules==1 && calls[count-1]==4);
    mode=4;assert(!CloseDriver(second,0,0) && GetDriverModuleHandle(second)==123);mode=0;assert(CloseDriver(second,0,0) && !modules && calls[count-1]==6);
    assert(cp_codec_utf16("caf\xc3\xa9.acm",name));h=OpenDriver(name,NULL,0);assert(h && CloseDriver(h,0,0));
    assert(!cp_codec_utf16("\xc0\xaf",name) && !cp_codec_utf16("\xed\xa0\x80",name) && !cp_codec_utf16("\xf0",name));
    assert(cp_codec_configure(0,42)<0);
    assert(cp_codec_utf16("fixture.acm",name));count=0;
    h=OpenDriver(name,NULL,0);second=OpenDriver(name,NULL,0);assert(h && second);
    assert(!pthread_barrier_init(&close_barrier,NULL,2));parallel_close=1;
    pthread_t one,two;assert(!pthread_create(&one,NULL,close_thread,(void *)h));
    assert(!pthread_create(&two,NULL,close_thread,(void *)second));
    assert(!pthread_join(one,NULL) && !pthread_join(two,NULL));parallel_close=0;
    assert(!pthread_barrier_destroy(&close_barrier));
    unsigned disabled=0,freed=0;for(unsigned i=0;i<count;i++){disabled+=calls[i]==5;freed+=calls[i]==6;}
    assert(disabled==1 && freed==1 && !modules);
    assert(!GetDriverModuleHandle(h) && !GetDriverModuleHandle(second));
    /* A failed secondary OPEN can own last-instance retirement too. */
    count=0;h=OpenDriver(name,NULL,0);assert(h);mode=5;parallel_close=1;
    assert(!pthread_barrier_init(&close_barrier,NULL,2));
    assert(!pthread_create(&one,NULL,open_thread,name));
    /* The OPEN must reserve its slot before CLOSE begins. */
    for(;;) {pthread_mutex_lock(&calls_lock);unsigned entered=count>=4;pthread_mutex_unlock(&calls_lock);if(entered)break;sched_yield();}
    assert(!pthread_create(&two,NULL,close_thread,(void *)h));
    assert(!pthread_join(one,NULL) && !pthread_join(two,NULL));parallel_close=0;mode=0;
    assert(!pthread_barrier_destroy(&close_barrier));
    disabled=freed=0;for(unsigned i=0;i<count;i++){disabled+=calls[i]==5;freed+=calls[i]==6;}
    assert(disabled==1 && freed==1 && !modules);

    puts("PASS codec catalogue/foreign properties: actual PE32 DriverProc admission, malformed/noncodec refusal, driver lifecycle and refusal cleanup");return 0;
}
