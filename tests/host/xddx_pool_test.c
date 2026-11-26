/* Allocation lifetime/fragmentation for reserved DDX memory.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../../src/kernel/drivers/video/xddx/include/xddx_pool.h"
int main(void)
{
    struct xddx_pool pool={0};void *p[64]={0};unsigned sizes[64]={0};
    assert(xddx_pool_reserve(&pool,8)==-22);
    assert(!xddx_pool_reserve(&pool,65536));
    uint32_t random=0x41533111;
    for(unsigned step=0;step<10000;step++){
        for(unsigned i=0;i<64;i++)if(p[i])for(unsigned j=0;j<sizes[i];j++)assert(((uint8_t *)p[i])[j]==(uint8_t)i);
        random^=random<<13;random^=random>>17;random^=random<<5;
        unsigned i=random&63;
        if(p[i]){xddx_pool_free(&pool,p[i]);p[i]=0;}
        else{
            if(!pool.base)assert(!xddx_pool_reserve(&pool,65536));
            sizes[i]=(random>>8)%1500+1;p[i]=xddx_pool_alloc(&pool,sizes[i]);
            if(p[i]){assert(!((uintptr_t)p[i]&15));memset(p[i],(int)i,sizes[i]);}
        }
    }
    for(unsigned i=0;i<64;i++)if(p[i])xddx_pool_free(&pool,p[i]);
    assert(!pool.base && !pool.used);
    puts("xddx reserved pool: 10,000 fragmented lifetime/guard checks PASS");return 0;
}
