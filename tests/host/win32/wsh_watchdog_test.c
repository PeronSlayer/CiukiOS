/* Production watchdog loop with deterministic clock/event/thread boundaries.
 * Real non-yielding engine scripts are separate reference tests. MIT */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <setjmp.h>
typedef void *HANDLE;
typedef uint32_t DWORD;
typedef int32_t LONG;
#define WINAPI
#define WAIT_OBJECT_0 0
#define WAIT_TIMEOUT 258
#define WAIT_FAILED UINT32_MAX
#define STD_ERROR_HANDLE ((DWORD)-12)
#define INFINITE UINT32_MAX
static DWORD now,waits,scenario,exited,writes,closed_handles,signals;
static unsigned event_failure,thread_failure;
static jmp_buf exit_target;
static DWORD (*worker)(void*);
static LONG ciuki_wsh_get_timeout(void);
static int32_t ciuki_wsh_set_timeout(LONG);
static LONG InterlockedCompareExchange(LONG *value,LONG set,LONG compare)
{LONG old=*value;if(old==compare)*value=set;return old;}
static DWORD WaitForSingleObject(HANDLE handle,DWORD timeout)
{
    if(timeout==INFINITE){assert(handle==(HANDLE)2);return WAIT_OBJECT_0;}
    assert(handle==(HANDLE)1&&timeout==50&&++waits<100);
    now+=50;
    if(scenario==1&&waits==3)return WAIT_OBJECT_0;
    if(scenario==2)return WAIT_FAILED;
    if(scenario==3&&waits==2)assert(!ciuki_wsh_set_timeout(1));
    if(scenario==4&&waits==2)assert(!ciuki_wsh_set_timeout(0));
    if(scenario==4&&waits==30)return WAIT_OBJECT_0;
    return WAIT_TIMEOUT;
}
static DWORD GetTickCount(void){return now;}
static HANDLE GetStdHandle(DWORD which){assert(which==STD_ERROR_HANDLE);return (HANDLE)3;}
static int WriteFile(HANDLE handle,const void *text,DWORD bytes,DWORD *wrote,void *overlap)
{
    static const char expected[]="Windows Script Host: script execution time exceeded.\r\n";
    assert(handle==(HANDLE)3&&!overlap&&bytes==sizeof(expected)-1&&!memcmp(text,expected,bytes));
    writes++;*wrote=bytes;return 1;
}
static _Noreturn void ExitProcess(unsigned code){exited=code;longjmp(exit_target,1);}
static HANDLE CreateEventW(void *security,int manual,int initial,const void *name)
{assert(!security&&manual&&!initial&&!name);return event_failure?NULL:(HANDLE)1;}
static HANDLE CreateThread(void *security,size_t stack,DWORD (*fn)(void*),void *argument,DWORD flags,DWORD *id)
{assert(!security&&!stack&&!argument&&!flags&&!id);worker=fn;return thread_failure?NULL:(HANDLE)2;}
static int CloseHandle(HANDLE handle){assert(handle==(HANDLE)1||handle==(HANDLE)2);closed_handles++;return 1;}
static int SetEvent(HANDLE handle){assert(handle==(HANDLE)1);signals++;return 1;}
#define CIUKI_WSH_WATCHDOG_HOST
#define main options_main
#include "wsh_options_test.c"
#undef main
static void run(unsigned mode,DWORD start,LONG seconds,unsigned expected_exit,unsigned expected_waits)
{
    now=start;waits=writes=exited=0;scenario=mode;
    assert(!ciuki_wsh_set_timeout(seconds));
    HANDLE thread=ciuki_watch_begin();assert(thread==(HANDLE)2&&worker);
    if(!setjmp(exit_target))assert(!worker(NULL)&&!expected_exit);
    assert(exited==expected_exit&&waits==expected_waits);
    assert(writes==(expected_exit&&mode!=2?1u:0u));
    ciuki_watch_end(thread);
}
int main(void)
{
    assert(!options_main());
    run(0,0,1,1,20);                    /* Non-yielding main engine. */
    run(0,UINT32_MAX-499u,1,1,20);       /* DWORD clock wraps. */
    run(1,0,0,0,3);                     /* Stop event, timeout disabled. */
    run(2,0,1,1,1);                     /* Failed wait cannot spin. */
    run(3,0,0,1,20);                    /* Script arms Timeout after start. */
    run(4,0,1,0,30);                    /* Script disables Timeout. */
    assert(signals==6&&closed_handles==12);
    event_failure=1;assert(!ciuki_watch_begin());event_failure=0;
    thread_failure=1;assert(!ciuki_watch_begin()&&!ciuki_watch_stop&&closed_handles==13);
    puts("PASS WSH watchdog: expiry, wrap, stop/failure, runtime Timeout changes and handle cleanup");
}
