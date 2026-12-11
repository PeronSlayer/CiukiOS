/* XP ProcessDebugPort regression: production native.c, no game inputs. */
/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/ntdll.h>
#include <ciuki/w32_core.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
_Thread_local struct w32_teb *w32_model_teb;
/* Synthetic host fault delivery through the production SEH guard/unwind. */
W32_NORETURN void w32_terminate(uint32_t status){(void)status;abort();}
void W32API RtlRaiseException(struct w32_exception *r){(void)r;abort();}
void *w32_copy(void *d,const void *s,uint32_t n){
    if(d==(void *)0x10000){
        struct w32_exception r={.ExceptionCode=0xc0000005};struct w32_context c={0};
        struct w32_seh *frame=NtCurrentTeb()->Tib.ExceptionList,*dispatch=0;
        frame->Handler(&r,frame,&c,&dispatch);abort();
    }
    return memmove(d,s,n);
}
void *w32_fill(void *d,uint8_t v,uint32_t n){return memset(d,v,n);}
uint32_t w32_strlen(const char *s){return (uint32_t)strlen(s);}
WCHAR w32_ansi_decode(uint8_t c){return c;}
void w32_diag(const char *event,const char *module,const char *text){(void)event;(void)module;(void)text;}
int32_t w32_ciuki_call(void *record,uint32_t size){
    struct ciuki_w32_system_args *a=record;
    if(size!=sizeof(*a)||a->action!=W32_S_PROCESS_BASIC)return -22;
    a->value=54;a->low=53;return 0;
}
extern NTSTATUS W32API NtQueryInformationProcess(void *,ULONG,void *,ULONG,ULONG *);
int main(void){
    struct w32_teb teb={0};w32_model_teb=&teb;
    uintptr_t port=0xdeadbeef;ULONG length=0xfeed;
    NTSTATUS status=NtQueryInformationProcess((void *)(intptr_t)-1,7,&port,sizeof(port),&length);
    if(status||port||length!=sizeof(port)){
        fprintf(stderr,"ProcessDebugPort: status=%08x port=%lx length=%u\n",(unsigned)status,(unsigned long)port,length);return 1;
    }
    teb.Tib.StackLimit=0;teb.Tib.StackBase=(void *)~(uintptr_t)0;
    struct w32_seh *before=teb.Tib.ExceptionList;
    status=NtQueryInformationProcess((void *)(intptr_t)-1,7,(void *)0x10000,sizeof(port),&length);
    if(status!=(NTSTATUS)0xc0000005||teb.Tib.ExceptionList!=before)return 2;
    status=NtQueryInformationProcess((void *)(intptr_t)-1,7,&port,sizeof(port),(ULONG *)0x10000);
    if(status!=(NTSTATUS)0xc0000005||teb.Tib.ExceptionList!=before)return 3;
    puts("PASS R14 ProcessDebugPort: XP success, zero port and exact length");return 0;
}
