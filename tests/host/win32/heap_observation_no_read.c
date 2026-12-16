/* Ordinary heap observations must never inspect program memory.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include <ciuki/w32_core.h>

static unsigned reads;
int ua_user_read_resident(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes) {
    (void)u; (void)dst; (void)src; (void)bytes;
    reads++;
    return -EFAULT;
}
struct ua_extent *ua_find(const struct uaddr *u, uint32_t address) {
    (void)u; (void)address;
    abort();
}
#include "../../../src/kernel/proc/win32/heap_observation.h"
static void lookup_header(struct process *p, uint32_t v[22]) {
    (void)p; (void)v;
    abort(); /* Only the oversized entry path may request caller code. */
}

static struct heap_match observe(struct heap_history *h, const char *api, bool before,
                                 uint32_t ptr, uint32_t size, uint32_t result, uint32_t seq) {
    struct ciuki_w32_trace r={.module="kernel32.dll"};
    strcpy(r.symbol,api);
    r.event=before?CIUKI_W32_TRACE_ENTER:CIUKI_W32_TRACE_LEAVE;
    r.value[0]=0x400000;r.value[1]=0;r.value[2]=ptr;r.value[3]=size;
    r.value[4]=api[4]=='R'?15:7;r.value[7]=result;r.value[9]=123;
    r.value[10]=0x10040432;r.value[11]=0x500000;r.value[12]=1;r.value[13]=before;
    /* No asserted readability or untrusted decoded bytes may survive. */
    r.value[5]=r.value[6]=r.value[8]=0xdeadbeef;
    for(unsigned i=14;i<22;i++)r.value[i]=0xdeadbeef;
    assert(heap_boundary(&r));
    reads=0;
    struct heap_match m=heap_observe(h,&r,seq);
    if(reads){
        fprintf(stderr,"%s %s performed %u program-memory reads\n",api,before?"entry":"completion",reads);
        exit(1);
    }
    assert(r.value[0]==0x400000 && r.value[2]==ptr && r.value[3]==size);
    assert(r.value[7]==result && r.value[9]==123 && r.value[10]==0x10040432);
    assert(r.value[11]==0x500000);
    assert(!(r.value[5]&~HEAP_HISTORY_WRAPPED) && !r.value[6] && !r.value[8]);
    for(unsigned i=14;i<22;i++)assert(!r.value[i]);
    return m;
}
int main(void) {
    struct heap_history h={0};
    /* Check HeapFree first so the old implementation fails on that path. */
    observe(&h,"HeapFree",true,0x401000,0,0,1);
    observe(&h,"HeapAlloc",false,0xf70,0,0x401000,2);
    observe(&h,"HeapFree",false,0x401000,0,0,3);
    struct heap_match m=observe(&h,"HeapAlloc",false,0x401000,0,0,4);
    assert(m.ptr==0x401000 && m.seq==2 && !m.released && m.bytes==0xf70);
    observe(&h,"HeapFree",false,0x401000,0,1,5);
    m=observe(&h,"HeapAlloc",false,0x401008,0,0,6);
    assert(m.ptr==0x401000 && m.seq==2 && m.released==5);
    /* A direct RTL free/reuse would leave exactly this stale history.
     * No memory is mapped for any address; all probes are counted. */
    observe(&h,"HeapFree",true,0x401000,0,0,7);
    observe(&h,"HeapFree",false,0x401000,0,1,8);
    observe(&h,"HeapAlloc",false,64,0,0x401000,9);
    observe(&h,"HeapReAlloc",true,0x401000,128,0,10);
    observe(&h,"HeapReAlloc",false,0x401000,128,0,11);
    observe(&h,"HeapReAlloc",false,0x401000,128,0x402000,12);
    observe(&h,"HeapSize",false,0x402000,0,128,13);
    observe(&h,"HeapSize",false,4,0,UINT32_MAX,14);
    m=observe(&h,"HeapAlloc",false,0x401000,0,0,15);
    assert(m.seq==9 && m.released==12 && m.bytes==64);
    m=observe(&h,"HeapAlloc",false,0x402008,0,0,16);
    assert(m.seq==12 && !m.released && m.bytes==128);
    /* Keep entry-only origin helpers referenced without requesting a read. */
    struct process p={0};struct proc_thread t={.process=&p};
    struct heap_site site={0};uint32_t ordinary[22]={0};
    assert(!heap_origin(&t,&h,ordinary,&site) && !reads);
    puts("PASS scalar heap observations: zero program-memory reads, including HeapFree");
    return 0;
}
