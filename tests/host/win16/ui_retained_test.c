/* Real USER edit control + real runtime local heap. SPDX-License-Identifier: MIT */
#include "../../../sdk/win16/ui/runtime_binding.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct w16ui ui;
static struct w16ui_binding binding;
static struct w16_mock mock;
static struct w16_selector_manager selectors;
static struct w16_global_heap globals;
static struct w16_local_heap local;
static struct w16_task task;
static void *alloc(uint32_t n){return calloc(1,n);}
static int probe(void *o,uint32_t linear,uint32_t n,int write) {
    struct w16_mock *m=o;
    if(!n || linear<W16_MOCK_LINEAR_BASE || linear-W16_MOCK_LINEAR_BASE>W16_MOCK_LINEAR_BYTES ||
       n>W16_MOCK_LINEAR_BYTES-(linear-W16_MOCK_LINEAR_BASE))return 0;
    for(uint32_t i=(linear-W16_MOCK_LINEAR_BASE)/4096;i<=(linear+n-1-W16_MOCK_LINEAR_BASE)/4096;i++)
        if(!m->committed[i] || (write && m->committed[i]!=1))return 0;
    return 1;
}
static uintptr_t resolve(void *o,const char *module,const char *name) {
    (void)o;assert(!strcmp(module,"user32.dll"));
    return !strcmp(name,"SendMessageA")?(uintptr_t)SendMessageA:0;
}
void test_w16ui_retained(void) {
    uint8_t *space=calloc(1,W16_MOCK_LINEAR_BYTES);assert(space);
    w16_mock_init(&mock,space,alloc,free);
    assert(!w16_sel_init(&selectors,&w16_ldt_mock_ops,&mock,1024,W16_MOCK_LINEAR_BASE,W16_MOCK_LINEAR_BASE+W16_MOCK_LINEAR_BYTES));
    assert(!w16_global_init(&globals,&selectors,&w16_mock_memory_ops,&mock));
    uint16_t dgroup;uint32_t far;
    assert(!w16_global_alloc_ex(&globals,W16_GMEM_FIXED|W16_GMEM_ZEROINIT,65536,0x77,W16_GBLOCK_DGROUP,&dgroup));
    assert(!w16_global_lock(&globals,dgroup,&far));
    uint32_t size;uint8_t *segment=w16_global_pointer(&globals,dgroup,&size);
    assert(segment && !w16_local_init(&local,segment,size,far>>16,0x1000,0xff00));
    task=(struct w16_task){.handle=0x77,.flags=W16_TASK_LIVE,.dgroup=(uint16_t)(far>>16)};
    task.regs.ds=(uint16_t)(far>>16);
    binding=(struct w16ui_binding){.selectors=&selectors,.globals=&globals,.local=&local,
        .tasks=&task,.task_count=1,.current=&task,.probe=probe,.probe_cookie=&mock};
    struct w16ui_ops ops={.resolve=resolve};w16ui_init(&ui,&ops,&binding,7);
    assert(w16ui_runtime_bind(&binding,&ui) && w16ui_bind_controls(&ui));
    HWND edit=CreateWindowExA(0,"EDIT","original",4,0,0,160,80,0,0,0,0);assert(edit);
    uint16_t window;assert(w16ui_handle16(&ui,W16UI_WINDOW,(uintptr_t)edit,&window));
    struct w16ui_message m={window,0x40d,0,0};uint32_t result;
    assert(w16ui_send(&ui,&m,0,0,&result) && result);
    uint16_t h=(uint16_t)result,off=w16_local_lock(&local,h);
    assert(off && !strcmp((char *)segment+off,"original"));w16_local_unlock(&local,h);
    assert(SetWindowTextA(edit,"a longer native edit value"));
    assert(w16ui_send(&ui,&m,0,0,&result) && result==h);
    off=w16_local_lock(&local,h);assert(off && !strcmp((char *)segment+off,"a longer native edit value"));w16_local_unlock(&local,h);
    uint16_t replacement=w16_local_alloc(&local,W16_LMEM_MOVEABLE,64);assert(replacement);
    off=w16_local_lock(&local,replacement);assert(off);strcpy((char *)segment+off,"replacement");w16_local_unlock(&local,replacement);
    m.message=0x40c;m.wparam=replacement;assert(w16ui_send(&ui,&m,0,0,&result));
    char text[64];assert(GetWindowTextA(edit,text,sizeof(text))==11 && !strcmp(text,"replacement"));
    off=w16_local_lock(&local,replacement);assert(off);strcpy((char *)segment+off,"later mutation");w16_local_unlock(&local,replacement);
    assert(GetWindowTextA(edit,text,sizeof(text))==11 && !strcmp(text,"replacement"));
    assert(!w16ui_send(&ui,&m,0,1,&result) && ui.error==1159);
    uint32_t ka[]={2,16,0},value;
    assert(ui.ops.kernel(&binding,5,ka,&value) && value);uint16_t kh=(uint16_t)value;ka[0]=kh;
    assert(ui.ops.kernel(&binding,8,ka,&value) && value>>16==local.selector && (value&65535));
    assert(ui.ops.kernel(&binding,9,ka,&value) && !value);
    assert(ui.ops.kernel(&binding,7,ka,&value) && !value);
    uint32_t temporary;assert(ui.ops.temporary(&binding,64,&temporary));
    struct w16_localinfo info={.size=6};assert(w16ui_write(&ui,temporary,&info,sizeof(info)));
    uint32_t arguments[]={temporary,local.selector};
    assert(ui.ops.toolhelp(&binding,56,arguments,&result) && result);
    assert(w16ui_read(&ui,temporary,&info,sizeof(info)) && info.items==local.blocks_used);
    struct w16_localentry entry={.size=22};assert(w16ui_write(&ui,temporary,&entry,sizeof(entry)));
    assert(ui.ops.toolhelp(&binding,57,arguments,&result) && result);
    unsigned entries=0,found=0;
    do {
        assert(w16ui_read(&ui,temporary,&entry,sizeof(entry)) && entry.heap==local.selector);
        if(entry.handle==replacement){found++;assert(entry.flags==4 && !entry.locks && entry.bytes>=64);}
        entries++;assert(entries<=1024);
        assert(ui.ops.toolhelp(&binding,58,arguments,&result));
    }while(result);
    assert(found==1 && entries==local.blocks_used);ui.ops.free_temporary(&binding,temporary);
    assert(DestroyWindow(edit));w16ui_runtime_unbind(&binding);
    bool locked;assert(!w16_global_unlock(&globals,dgroup,&locked));assert(!w16_global_free(&globals,dgroup));
    assert(!globals.live && !globals.committed && selectors.used==W16_LDT_RESERVED && !mock.meta_live);
    free(space);puts("PASS Win16 retained edit on real USER/local heap: snapshot, resize, replacement, post refusal, teardown");
}
