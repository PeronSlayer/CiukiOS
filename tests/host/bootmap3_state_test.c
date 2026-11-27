/* Production reservations: failed first/second allocations, publication,
 * zeroing, unchanged lifetime and idempotence. No automatic fixture startup. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/boot_buffers.h>
#ifdef TEST_LWIP
#include <lwip/memp.h>
static struct memp_desc model[MEMP_MAX];
const struct memp_desc *const memp_pools[MEMP_MAX] = {
#define LWIP_MEMPOOL(name,num,size,desc) &model[MEMP_##name],
#include <lwip/priv/memp_std.h>
};
struct memp_desc memp_PPP_PCB = {.size=64,.num=3};
struct memp_desc memp_PPPOS_PCB = {.size=32,.num=2};
#endif

static unsigned calls, fail_at=1, runs;
static void *memory[4];
static size_t sizes[4];
void *__real_calloc(size_t, size_t);
void *__wrap_calloc(size_t n, size_t bytes)
{
    calls++;
    if (calls==fail_at) return NULL;
    void *p=__real_calloc(n,bytes);
    assert(p && runs<4);
    for (size_t i=0;i<n*bytes;i++) assert(!((unsigned char *)p)[i]);
    memory[runs]=p; sizes[runs++]=n*bytes;
    return p;
}
int main(void)
{
#ifdef TEST_LWIP
    for (unsigned i=0;i<MEMP_MAX;i++) model[i]=(struct memp_desc){.size=48,.num=2};
    assert(!cu_boot_ready());
#endif
    assert(BOOT_RESERVE()==-12 && calls==1 && !runs);
#if EXPECTED_ALLOCS == 2
    fail_at=3;
    assert(BOOT_RESERVE()==-12 && calls==3 && runs==1);
    memset(memory[0],0x5a,sizes[0]);
#endif
    fail_at=0;
    assert(!BOOT_RESERVE() && runs==EXPECTED_ALLOCS);
#if EXPECTED_ALLOCS == 2
    for (size_t i=0;i<sizes[0];i++) assert(((unsigned char *)memory[0])[i]==0x5a);
#endif
    unsigned before=calls;
    for (unsigned n=0;n<runs;n++) memset(memory[n],0x5a,sizes[n]);
    assert(!BOOT_RESERVE() && calls==before);
    for (unsigned n=0;n<runs;n++)
        for (size_t i=0;i<sizes[n];i++) assert(((unsigned char *)memory[n])[i]==0x5a);
#ifdef TEST_LWIP
    assert(cu_boot_ready());
    for (unsigned i=0;i<MEMP_MAX;i++) {
        assert(model[i].base>=(unsigned char *)memory[1]);
        assert(model[i].base+model[i].num*(MEMP_SIZE+MEMP_ALIGN_SIZE(model[i].size)) <=
               (unsigned char *)memory[1]+sizes[1]);
        if (i) assert(model[i].base>model[i-1].base);
    }
#endif
    /* Backing stays referenced by the production owner for the whole boot. */
    puts("PASS allocation refusal/partial retry, zeroing, lifetime, capacity and idempotence");
    return 0;
}
