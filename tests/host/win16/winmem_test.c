/* SDK Appendix E semantics, independently scripted VM endpoints.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "../../../sdk/win16/host/winmem.h"
#include <w32/base.h>
static struct w16_mock mock;
static struct {uint32_t base,bytes;} regions[16];
static int fail_commit;
static void *allocate(uint32_t bytes){return calloc(1,bytes);}
static void *W32API vm_alloc(void *at,uint32_t bytes,uint32_t flags,uint32_t protect) {
    assert(protect==0x40);uint32_t base=(uint32_t)(uintptr_t)at;
    if(flags==0x2000) {
        assert(!at && !(bytes&4095));unsigned i;for(i=0;i<16 && regions[i].bytes;i++){}
        assert(i<16);base=0x800000+i*0x80000;assert(bytes<=0x80000);
        regions[i].base=base;regions[i].bytes=bytes;
        for(unsigned p=(base-0x10000)/4096;p<(base-0x10000+bytes)/4096;p++){assert(!mock.committed[p]);mock.committed[p]=3;}
        return (void *)(uintptr_t)base;
    }
    assert(flags==0x1000 && !(base&4095) && !(bytes&4095));if(fail_commit)return 0;
    for(unsigned p=(base-0x10000)/4096;p<(base-0x10000+bytes)/4096;p++) {
        assert(mock.committed[p]==3 || mock.committed[p]==1);if(mock.committed[p]==3)mock.commit_bytes+=4096;mock.committed[p]=1;
    }
    return at;
}
static int W32API vm_free(void *at,uint32_t bytes,uint32_t flags) {
    uint32_t base=(uint32_t)(uintptr_t)at;
    if(flags==0x8000) {
        assert(!bytes);unsigned i;for(i=0;i<16 && regions[i].base!=base;i++){}assert(i<16);
        bytes=regions[i].bytes;regions[i].bytes=0;
    } else assert(flags==0x4000);
    for(unsigned p=(base-0x10000)/4096;p<(base-0x10000+bytes)/4096;p++) {
        if(mock.committed[p]==1)mock.commit_bytes-=4096;
        mock.committed[p]=flags==0x4000?3:0;
    }
    return 1;
}
static uintptr_t resolve(void *p,const char *m,const char *n) {
    (void)p;assert(!strcmp(m,"kernel32.dll"));return !strcmp(n,"VirtualAlloc")?(uintptr_t)vm_alloc:!strcmp(n,"VirtualFree")?(uintptr_t)vm_free:0;
}
static uint32_t call(struct w16_winmem *w,unsigned op,uint32_t a,uint32_t b,uint32_t c,uint32_t d,uint32_t *out) {
    uint32_t args[]={a,b,c,d};return w16_winmem_call(w,op,args,out);
}
int main(void) {
    uint8_t *space=calloc(1,W16_MOCK_LINEAR_BYTES);w16_mock_init(&mock,space,allocate,free);
    struct w16_selector_manager *selectors=calloc(1,sizeof(*selectors));
    assert(!w16_sel_init(selectors,&w16_ldt_mock_ops,&mock,1024,0x10000,0x70000000));
    struct w16_winmem *w=calloc(1,sizeof(*w));w->selectors=selectors;w->resolve=resolve;
    uint32_t result,lo,hi;
    assert(!call(w,W16_MEM_VERSION,0,0,0,0,&result)&&result==0x100);
    assert(call(w,W16_MEM_ALLOC,4096,4096,1,0,&result)==2 && !result);
    assert(call(w,W16_MEM_ALLOC,0,4096,0,0,&result)==3);
    assert(!call(w,W16_MEM_ALLOC,0x22000,0x40000,0,0,&result));uint16_t owner=(uint16_t)result;
    assert(!w16_sel_descriptor(selectors,owner,&lo,&hi));assert(w16_desc_big(hi)&&w16_desc_limit_bytes(lo,hi)==0x21fff);
    uint32_t base=w16_desc_base(lo,hi);assert(mock.commit_bytes==0x22000);
    assert(!call(w,W16_MEM_POINTER,owner,0x10023,0x1000,0,&result));uint32_t pointer=result;
    assert(!w16_sel_descriptor(selectors,(uint16_t)(pointer>>16),&lo,&hi));
    assert(!w16_desc_big(hi)&&w16_desc_base(lo,hi)==base+0x10023&&w16_desc_limit_bytes(lo,hi)==0xfff);
    assert(!call(w,W16_MEM_CODE,owner,0,0,0,&result));uint16_t code=(uint16_t)result;
    assert(!w16_sel_descriptor(selectors,code,&lo,&hi)&&w16_desc_big(hi)&&w16_desc_code(hi));
    assert(!call(w,W16_MEM_REALLOC,owner,0x8000,0,0,&result));assert(mock.commit_bytes==0x8000);
    assert(!w16_sel_descriptor(selectors,(uint16_t)(pointer>>16),&lo,&hi)&&!w16_desc_present(hi));
    assert(!call(w,W16_MEM_REALLOC,owner,0x30000,0,0,&result));assert(mock.commit_bytes==0x30000);
    assert(!w16_sel_descriptor(selectors,(uint16_t)(pointer>>16),&lo,&hi)&&w16_desc_present(hi)&&!w16_desc_big(hi));
    mock.fail_set_after=mock.sets+2;
    assert(call(w,W16_MEM_REALLOC,owner,0x40000,0,0,&result)==4);mock.fail_set_after=0;
    assert(mock.commit_bytes==0x30000);
    assert(!w16_sel_descriptor(selectors,code,&lo,&hi)&&w16_desc_limit_bytes(lo,hi)==0x2ffff);
    assert(call(w,W16_MEM_POINTER_FREE,owner,pointer+1,0,0,&result)==3);
    assert(!call(w,W16_MEM_POINTER_FREE,owner,pointer,0,0,&result));
    assert(!call(w,W16_MEM_CODE_FREE,owner,code,0,0,&result));
    assert(!call(w,W16_MEM_FREE,owner,0,0,0,&result));assert(!mock.commit_bytes&&selectors->used==16);
    fail_commit=1;assert(call(w,W16_MEM_ALLOC,4096,4096,0,0,&result)==5);fail_commit=0;
    assert(!mock.commit_bytes&&selectors->used==16);w16_winmem_destroy(w);
    free(w);free(selectors);free(space);puts("PASS WINMEM32 all eight operations, stable reservations, USE32 code, USE16 aliases, resize rollback");
    return 0;
}
