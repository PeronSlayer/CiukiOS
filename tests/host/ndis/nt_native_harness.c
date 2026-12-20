/* fx-ndis round 19: the Linux side of nt_native_test.c, kept apart because
 * <signal.h> and <sys/mman.h> collide with ciuki/abi.h. A UD2 in a veneer
 * stands for INT 80h: the handler calls the test's service with EBX
 * (operation) and ECX (arguments) and returns EDX:EAX past the UD2.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>
uint64_t (*harness_service)(uint32_t operation,uint32_t arguments);
unsigned harness_traps;
static void on_sigill(int sig,siginfo_t *info,void *context)
{
    (void)sig;(void)info;
    ucontext_t *uc=context;greg_t *g=uc->uc_mcontext.gregs;
    const uint8_t *ip=(const uint8_t *)(uintptr_t)g[REG_EIP];
    if(ip[0]!=0x0f || ip[1]!=0x0b || !harness_service) abort();
    uint64_t result=harness_service((uint32_t)g[REG_EBX],(uint32_t)g[REG_ECX]);
    g[REG_EAX]=(greg_t)(uint32_t)result;g[REG_EDX]=(greg_t)(uint32_t)(result>>32);
    g[REG_EIP]+=2;harness_traps++;
}
int harness_init(void)
{
    struct sigaction sa;memset(&sa,0,sizeof(sa));
    sa.sa_sigaction=on_sigill;sa.sa_flags=SA_SIGINFO;sigemptyset(&sa.sa_mask);
    return sigaction(SIGILL,&sa,0);
}
/* At a fixed address below the 0xc0000000 limit of the driver ABI (a 32-bit
 * process on a 64-bit kernel otherwise maps near 4 GiB). */
void *harness_map(uint32_t address,uint32_t bytes,int executable)
{
    void *p=mmap((void *)(uintptr_t)address,bytes,PROT_READ|PROT_WRITE|(executable?PROT_EXEC:0),
                 MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    return p==MAP_FAILED?0:p;
}
