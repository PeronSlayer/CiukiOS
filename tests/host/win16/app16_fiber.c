/* fx-inst-win16: the native threads behind the Win16 fixture's tasks. Each task after the first runs on its own
 * thread but only while it holds the baton (a semaphore per slot), so the harness remains one logical thread of
 * control (app16_host_test.c, "more tasks"). Kept apart because <pthread.h> cannot be included beside the
 * kernel ABI headers (CLOCKS_PER_SEC).
 * SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <pthread.h>
#include <sys/mman.h>
#include <semaphore.h>
#include <stdint.h>
#include <string.h>

#define SLOTS 8
#define STACK_BYTES (16u<<20)
static struct {pthread_t thread;sem_t baton;int live;void (*entry)(unsigned);void *stack;} slots[SLOTS];

static void *thread_main(void *arg) {
    unsigned k=(unsigned)(uintptr_t)arg;
    while(sem_wait(&slots[k].baton));
    slots[k].entry(k);
    return 0;
}
/* A new thread for slot k, waiting for its baton; 0 on success. */
int app16_fiber_create(unsigned k,void (*entry)(unsigned)) {
    if(k>=SLOTS || slots[k].live)return 1;
    if(sem_init(&slots[k].baton,0,0))return 1;
    slots[k].entry=entry;
    /* The kernel model passes pointers as 32-bit addresses (user32_test.c runs on a MAP_32BIT stack): so does
     * each task's thread. */
    slots[k].stack=mmap(0,STACK_BYTES,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_32BIT|MAP_STACK,-1,0);
    if(slots[k].stack==MAP_FAILED){slots[k].stack=0;sem_destroy(&slots[k].baton);return 1;}
    pthread_attr_t attr;pthread_attr_init(&attr);pthread_attr_setstack(&attr,slots[k].stack,STACK_BYTES);
    int made=pthread_create(&slots[k].thread,&attr,thread_main,(void *)(uintptr_t)k);
    pthread_attr_destroy(&attr);
    if(made){munmap(slots[k].stack,STACK_BYTES);sem_destroy(&slots[k].baton);return 1;}
    slots[k].live=1;return 0;
}
/* The calling thread (the first task's) takes part with a baton and no thread of its own. */
int app16_fiber_adopt(unsigned k) {
    if(k>=SLOTS || slots[k].live==1)return 1;
    if(slots[k].live==2)sem_destroy(&slots[k].baton);
    if(sem_init(&slots[k].baton,0,0))return 1;
    slots[k].live=2;return 0;
}
void app16_fiber_post(unsigned k) {if(k<SLOTS && slots[k].live)sem_post(&slots[k].baton);}
void app16_fiber_wait(unsigned k) {if(k<SLOTS && slots[k].live)while(sem_wait(&slots[k].baton));}
/* After its entry returned: collect the thread so the slot can be reused. */
void app16_fiber_reap(unsigned k) {
    if(k>=SLOTS || !slots[k].live)return;
    if(slots[k].live==1){pthread_join(slots[k].thread,0);if(slots[k].stack)munmap(slots[k].stack,STACK_BYTES);}
    sem_destroy(&slots[k].baton);memset(&slots[k],0,sizeof slots[k]);
}
