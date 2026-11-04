/* Host instruction/scheduler proof alongside the production lazy-owner model.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#if !defined(__x86_64__)
#error This host scheduler proof uses the x86-64 Linux syscall ABI
#endif
static cpu_set_t affinity;
static void *worker(void *arg) {
  unsigned id=(unsigned)(uintptr_t)arg;
  assert(!pthread_setaffinity_np(pthread_self(),sizeof(affinity),&affinity));
  uint8_t state[512] __attribute__((aligned(16)));
  uint8_t original[512] __attribute__((aligned(16)));
  uint8_t actual[512] __attribute__((aligned(16)));
  __asm__ volatile("fxsave %0":"=m"(state));
  *(uint32_t*)(state+24)=0x1f80u+(id<<13);
  for(unsigned i=0;i<128;i++)state[160+i]=(uint8_t)(i*37+id*71);
  for(unsigned round=0;round<2000;round++) {
    unsigned long call=SYS_sched_yield;
    __asm__ volatile("fxsave %0; fxrstor %2; syscall; fxsave %1; fxrstor %0"
      : "=m"(original),"=m"(actual),"+m"(state),"+a"(call)
      : : "rcx","r11","memory","cc","xmm0","xmm1","xmm2","xmm3",
          "xmm4","xmm5","xmm6","xmm7","xmm8","xmm9","xmm10","xmm11",
          "xmm12","xmm13","xmm14","xmm15");
    assert(!call && !memcmp(state+160,actual+160,128));
    assert(*(uint32_t*)(actual+24)==0x1f80u+(id<<13));
  }
  return 0;
}
int main(void) {
  cpu_set_t allowed;assert(!sched_getaffinity(0,sizeof(allowed),&allowed));
  unsigned cpu=0;while(cpu<CPU_SETSIZE && !CPU_ISSET(cpu,&allowed))cpu++;
  assert(cpu<CPU_SETSIZE);CPU_ZERO(&affinity);CPU_SET(cpu,&affinity);
  pthread_t t[2];
  for(unsigned i=0;i<2;i++)assert(!pthread_create(&t[i],0,worker,(void*)(uintptr_t)i));
  for(unsigned i=0;i<2;i++)assert(!pthread_join(t[i],0));
  puts("PASS host FXSAVE/FXRSTOR and 4000 same-CPU thread yields: XMM0-7 and distinct MXCSR round modes");
}
