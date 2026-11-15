/* WinMM master/wave controls use the calling process's actual PCM gain.
 * SPDX-License-Identifier: MIT */
#include "../../../../sdk/win32/audio/audio.h"
#include <assert.h>
#include <stdio.h>
struct details { uint32_t size,control,channels;uintptr_t owner;uint32_t detail_size;void *details; };
extern uint32_t W32API mixerOpen(uintptr_t *,uint32_t,uintptr_t,uintptr_t,uint32_t);
extern uint32_t W32API mixerClose(uintptr_t);
extern uint32_t W32API mixerSetControlDetails(uintptr_t,struct details *,uint32_t);
extern uint32_t W32API mixerGetControlDetailsA(uintptr_t,struct details *,uint32_t);
extern uint32_t W32API mixerGetControlDetailsW(uintptr_t,struct details *,uint32_t);
static struct wa_engine process[2];
static unsigned current,locked;
struct wa_engine *wa_process_engine(void) { assert(locked==1);return &process[current]; }
struct wa_engine *W32API CiukiAudioAcquire(uint32_t rate,uint32_t *error)
{ assert(rate==44100);*error=0;return &process[current]; }
void W32API CiukiAudioLock(void) { assert(!locked);locked=1; }
void W32API CiukiAudioUnlock(void) { assert(locked==1);locked=0; }
void wa_master(uint32_t out[2]) { (void)out;assert(!"Win32 mixer controls must not use the system master"); }
int main(void)
{
    process[0].volume[0]=process[0].volume[1]=65535;
    process[1].volume[0]=17000;process[1].volume[1]=19000;
    uintptr_t handle=0;assert(!mixerOpen(&handle,0,0,0,0) && handle);
    uint32_t values[]={12345,54321};struct details d={.size=sizeof(d),.control=1,.channels=2,.detail_size=4,.details=values};
    assert(!mixerSetControlDetails(handle,&d,0));
    assert(process[0].volume[0]==12345 && process[0].volume[1]==54321);
    values[0]=values[1]=0;assert(!mixerGetControlDetailsA(handle,&d,0) && values[0]==12345 && values[1]==54321);
    d.control=2;values[0]=values[1]=0;assert(!mixerGetControlDetailsW(handle,&d,0) && values[0]==12345 && values[1]==54321);
    current=1;values[0]=values[1]=0;assert(!mixerGetControlDetailsA(handle,&d,0) && values[0]==17000 && values[1]==19000);
    current=0;d.channels=1;values[0]=20000;assert(!mixerSetControlDetails(0,&d,0));
    assert(process[0].volume[0]==20000 && process[0].volume[1]==20000);
    values[0]=65536;assert(mixerSetControlDetails(handle,&d,0)==11 && process[0].volume[0]==20000);
    d.control=9;assert(mixerSetControlDetails(handle,&d,0)==1025);
    assert(!mixerClose(handle));d.control=1;assert(mixerGetControlDetailsA(handle,&d,0)==5 && !locked);
    puts("PASS fx-hlfix WinMM master/wave set/readback, stereo/mono, caller isolation, invalid values and handle lifetime; no system-master access");return 0;
}
