/* Real frozen runtime + UI binding; no emulated selector implementation.
 * SPDX-License-Identifier: MIT */
#include "../../../sdk/win16/ui/runtime_binding.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct w16_mock mock;
static struct w16_selector_manager selectors;
static struct w16_global_heap globals;
static struct w16_local_heap local;
static struct w16ui ui;
static struct w16ui_binding binding;
static struct w16_task tasks[2];
static struct w16_loader loader;
static struct w16_stub_table stubs;
/* Native USER is an explicit seam in this runtime-only fixture. Its
 * production implementation is covered by ui_production_test.c. */
int w16ui_send(struct w16ui *c,const struct w16ui_message *m,WNDPROC proc,int post,uint32_t *out) {
    (void)c;assert((uintptr_t)proc==0x12345678 && !post);
    assert(m->hwnd==0x33 && m->message==0x111 && m->wparam==0x44 && m->lparam==0x55667788);
    *out=0xabcdef01;return 1;
}
static void *alloc(uint32_t n){return calloc(1,n);}
static int probe(void *cookie,uint32_t linear,uint32_t n,int write) {
    struct w16_mock *m=cookie;
    if(linear<W16_MOCK_LINEAR_BASE || linear-W16_MOCK_LINEAR_BASE>W16_MOCK_LINEAR_BYTES ||
       n>W16_MOCK_LINEAR_BYTES-(linear-W16_MOCK_LINEAR_BASE))return 0;
    for(uint32_t i=(linear-W16_MOCK_LINEAR_BASE)/4096;i<=(linear+n-1-W16_MOCK_LINEAR_BASE)/4096;i++)
        if(!m->committed[i] || (write && m->committed[i]!=1))return 0;
    return 1;
}
static int enter(void *cookie,struct w16_task *task,const struct w16_callback_frame *f,uint32_t *out) {
    (void)cookie;assert(task==&tasks[0] && f->target==0x008f0040 && f->count==5);
    assert(task->regs.eax==0x12340087 && f->words[3]==0x1122 && f->words[4]==0x3344);
    assert(f->returns==(f->kind==W16_CB_TIMERPROC?W16_RET_VOID:f->kind==W16_CB_DLGPROC?W16_RET_WORD:W16_RET_LONG));
    *out=0x55667788;return 1;
}
int main(void) {
    uint8_t *space=calloc(1,W16_MOCK_LINEAR_BYTES);assert(space);
    w16_mock_init(&mock,space,alloc,free);
    assert(!w16_sel_init(&selectors,&w16_ldt_mock_ops,&mock,1024,W16_MOCK_LINEAR_BASE,W16_MOCK_LINEAR_BASE+W16_MOCK_LINEAR_BYTES));
    assert(!w16_global_init(&globals,&selectors,&w16_mock_memory_ops,&mock));
    tasks[0]=(struct w16_task){.handle=0x77,.thread=42,.instance=0x87,.flags=W16_TASK_LIVE,.regs={.eax=0x12345678}};
    tasks[1]=(struct w16_task){.handle=0x7f,.thread=43,.instance=0x8f,.flags=W16_TASK_LIVE};
    binding=(struct w16ui_binding){.selectors=&selectors,.globals=&globals,.tasks=tasks,.task_count=2,.current=tasks,
        .loader=&loader,.local=&local,.probe=probe,.probe_cookie=&mock,.invoke=enter};
    w16ui_init(&ui,0,&binding,9);assert(w16ui_runtime_bind(&binding,&ui));
    uintptr_t native;uint16_t guest;
    assert(w16ui_handle32(&ui,W16UI_TASK,0x77,&native) && native==42);
    assert(w16ui_handle16(&ui,W16UI_TASK,43,&guest) && guest==0x7f);
    assert(!w16ui_handle32(&ui,W16UI_INSTANCE,0x87,&native));
    loader.modules[0].state=W16_MOD_READY;loader.modules[0].handle=0x97;loader.modules[0].usage=2;
    loader.modules[0].instance[0]=0x87;strcpy(loader.modules[0].name,"FIXTURE");
    strcpy(loader.modules[0].path,"C:\\FIXTURE.EXE");
    assert(w16ui_handle32(&ui,W16UI_INSTANCE,0x87,&native) && native==0x87);
    uint32_t temp;assert(ui.ops.temporary(&binding,512,&temp));
    /* KERNEL adapters use the actual heap/selector/module objects. */
    uint32_t ka[4]={2,100,0,0},kr=0;
    assert(ui.ops.kernel(&binding,3,ka,&kr) && kr==0x070a6203);      /* Windows 98: 3.98, DOS 7.10 */
    tasks[0].compat=0x00200000u;                                      /* WIN.INI [Compatibility] <module>=0x00200000 */
    assert(ui.ops.kernel(&binding,3,ka,&kr) && kr==0x070a0a03);      /* Windows 3.10, the DOS version kept */
    tasks[0].compat=0x00000002u;                                      /* another flag: not the version flag */
    assert(ui.ops.kernel(&binding,3,ka,&kr) && kr==0x070a6203);
    tasks[0].compat=0;
    assert(ui.ops.kernel(&binding,15,ka,&kr) && kr && !(kr&1));
    uint16_t allocation=(uint16_t)kr;
    ka[0]=allocation;assert(ui.ops.kernel(&binding,18,ka,&kr));
    uint32_t locked=kr;assert((locked>>16)==allocation+1);
    assert(ui.ops.kernel(&binding,20,ka,&kr) && kr>=100);
    ka[0]=locked>>16;assert(ui.ops.kernel(&binding,171,ka,&kr) && kr);
    uint16_t alias=(uint16_t)kr;const struct w16_selector *entry=w16_sel_entry(&selectors,alias);
    assert(entry && (entry->flags&W16_SELF_CODE));
    ka[0]=alias;assert(ui.ops.kernel(&binding,176,ka,&kr) && !kr);
    ka[0]=allocation;assert(ui.ops.kernel(&binding,19,ka,&kr) && !kr);
    /* #11: a failed GlobalFree must preserve the pending native original. */
    ui.transfers[0]=(struct w16ui_transfer){.guest=allocation,.native=0x1234,.origin=2,.live=1};
    uint16_t pages;assert(!w16_global_page_lock(&globals,allocation,true,&pages));
    assert(ui.ops.kernel(&binding,17,ka,&kr) && kr==allocation && ui.transfers[0].guest==allocation);
    assert(!w16_global_page_lock(&globals,allocation,false,&pages));
    /* #9: system clipboard ownership survives task heap AND selector cleanup. */
    w16_global_block_of(&globals,allocation)->owner=0x777;
    selectors.entries[(allocation+1)>>3].owner=0x777;
    ka[1]=0;assert(ui.ops.kernel(&binding,403,ka,&kr));
    assert(!w16_global_block_of(&globals,allocation)->owner && !selectors.entries[(allocation+1)>>3].owner);
    w16_global_free_owner(&globals,0x777);
    assert(w16_global_size(&globals,allocation)>=100);
    assert(ui.ops.kernel(&binding,17,ka,&kr) && !kr);
    assert(ui.transfers[0].live && !ui.transfers[0].guest);ui.transfers[0].live=0;
    ka[0]=2;ka[1]=0x20000;assert(ui.ops.kernel(&binding,15,ka,&kr));uint16_t clipboard_huge=(uint16_t)kr;
    ka[0]=clipboard_huge;ka[1]=0;assert(ui.ops.kernel(&binding,403,ka,&kr));
    struct w16_global_block *huge_block=w16_global_block_of(&globals,clipboard_huge);assert(huge_block);
    unsigned huge_index=huge_block->selector>>3;assert(selectors.entries[huge_index].run>=2);
    for(unsigned i=0;i<selectors.entries[huge_index].run;i++)assert(!selectors.entries[huge_index+i].owner);
    assert(ui.ops.kernel(&binding,17,ka,&kr) && !kr);
    ka[0]=0x87;ka[1]=temp;ka[2]=32;
    assert(ui.ops.kernel(&binding,49,ka,&kr) && kr==14);
    char path[32];assert(w16ui_read(&ui,temp,path,15) && !strcmp(path,"C:\\FIXTURE.EXE"));
    /* fx-win16beta: the KRNL386 module and task identities of Windows 98's 16-bit programs (Wine 10.0
     * krnl386.exe16: GetModuleName16, GetExePtrHelper, LongPtrAdd16, GetExeVersion16, GetTaskDS16,
     * IsWinOldApTask16, GetInstanceData16). */
    {
        ka[0]=0x87;ka[1]=temp;ka[2]=5;
        assert(ui.ops.kernel(&binding,27,ka,&kr) && kr==1 && w16ui_read(&ui,temp,path,5) && !strcmp(path,"FIXT"));
        ka[2]=64;assert(ui.ops.kernel(&binding,27,ka,&kr) && kr==1 && w16ui_read(&ui,temp,path,8) && !strcmp(path,"FIXTURE"));
        ka[0]=0;assert(ui.ops.kernel(&binding,27,ka,&kr) && !kr);
        ka[0]=0x1234;assert(ui.ops.kernel(&binding,27,ka,&kr) && !kr);
        tasks[0].module=0x97;tasks[0].psp=0x1f7;
        tasks[1].instance=0;   /* the fixture's second instance is no block; a new block may take its selector */
        ka[0]=0x87;assert(ui.ops.kernel(&binding,133,ka,&kr) && kr==0x97);   /* an instance */
        ka[0]=0x97;assert(ui.ops.kernel(&binding,133,ka,&kr) && kr==0x97);   /* the module itself */
        ka[0]=0x77;assert(ui.ops.kernel(&binding,133,ka,&kr) && kr==0x97);   /* the task */
        ka[0]=0x1f7;assert(ui.ops.kernel(&binding,133,ka,&kr) && kr==0x97);  /* its PDB */
        ka[0]=0;assert(ui.ops.kernel(&binding,133,ka,&kr) && !kr);
        uint16_t owned,source,target;uint32_t source_far,target_far;
        assert(!w16_global_alloc(&globals,0,64,0x77,&owned));
        ka[0]=owned;assert(ui.ops.kernel(&binding,133,ka,&kr) && kr==0x97);  /* a block of the task: its owner's module */
        assert(!w16_global_alloc(&globals,0,256,0x99,&source) && !w16_global_alloc(&globals,0,256,0x77,&target));
        uint16_t stray;assert(!w16_global_alloc(&globals,0,16,0x99,&stray));
        assert(stray!=0x97 && stray!=0x87 && stray!=0x77 && stray!=0x7f);   /* not one of the fixture's fixed handles */
        ka[0]=stray;assert(ui.ops.kernel(&binding,133,ka,&kr) && !kr);      /* nobody's: 0 */
        assert(!w16_global_free(&globals,stray));
        assert(!w16_global_lock(&globals,source,&source_far) && !w16_global_lock(&globals,target,&target_far));
        const char pattern[8]="DGROUP!";assert(w16ui_write(&ui,source_far+0x10,pattern,8));
        uint16_t saved_ds=tasks[0].regs.ds;tasks[0].regs.ds=(uint16_t)(target_far>>16);
        ka[0]=source;ka[1]=0x10;ka[2]=8;
        assert(ui.ops.kernel(&binding,54,ka,&kr) && kr==8 && w16ui_read(&ui,target_far+0x10,path,8) && !strcmp(path,"DGROUP!"));
        ka[2]=0;assert(ui.ops.kernel(&binding,54,ka,&kr) && !kr);
        ka[0]=0x4444;ka[2]=8;assert(ui.ops.kernel(&binding,54,ka,&kr) && !kr);
        tasks[0].regs.ds=saved_ds;
        /* LongPtrAdd moves the selector's base, a negative add moves it back */
        uint32_t before,after;assert(!w16_sel_get_base(&selectors,(uint16_t)(source_far>>16),&before));
        ka[0]=source_far;ka[1]=0x20;assert(ui.ops.kernel(&binding,180,ka,&kr));
        assert(!w16_sel_get_base(&selectors,(uint16_t)(source_far>>16),&after) && after==before+0x20);
        ka[1]=(uint32_t)-0x20;assert(ui.ops.kernel(&binding,180,ka,&kr));
        assert(!w16_sel_get_base(&selectors,(uint16_t)(source_far>>16),&after) && after==before);
        assert(!w16_global_free(&globals,owned) && !w16_global_free(&globals,source) && !w16_global_free(&globals,target));
        static struct ne_image image={.expected_version=0x030a};
        loader.modules[0].image=&image;tasks[0].module=0x97;
        assert(ui.ops.kernel(&binding,105,ka,&kr) && kr==0x030a);
        loader.modules[0].image=0;
        assert(ui.ops.kernel(&binding,155,ka,&kr) && kr==0x87);
        ka[0]=0x77;assert(ui.ops.kernel(&binding,158,ka,&kr) && !kr);
        /* fx-win16beta: SetSwapAreaSize (obtained, FFFFh most), LocalShrink (the DS heap's size; another segment 0),
         * GlobalNotify (kept per task), GlobalLRUOldest/Newest (the discard order; -1 is DS), DirectResAlloc (a moveable
         * block owned by the instance's module) */
        ka[0]=0x40;assert(ui.ops.kernel(&binding,106,ka,&kr) && kr==0xffff0040u);
        static uint8_t dgroup[4096];assert(!w16_local_init(&local,dgroup,sizeof(dgroup),0x87,0x200,0xe00));
        uint16_t saved=tasks[0].regs.ds;tasks[0].regs.ds=0x87;
        ka[0]=0;ka[1]=0x100;assert(ui.ops.kernel(&binding,121,ka,&kr) && kr==local.end-local.start && kr);
        ka[0]=0x87;assert(ui.ops.kernel(&binding,121,ka,&kr) && kr==local.end-local.start);
        ka[0]=0x8f;assert(ui.ops.kernel(&binding,121,ka,&kr) && !kr);
        ka[0]=0x12340010;assert(ui.ops.kernel(&binding,154,ka,&kr) && binding.discard_notify[0]==0x12340010);
        uint16_t older,newer;assert(!w16_global_alloc(&globals,0x0102,32,0x77,&older) && !w16_global_alloc(&globals,0x0102,32,0x77,&newer));
        ka[0]=newer;assert(ui.ops.kernel(&binding,163,ka,&kr) && kr==newer && !globals.lru[w16_global_block_of(&globals,newer)-globals.blocks]);
        ka[0]=older;assert(ui.ops.kernel(&binding,164,ka,&kr) && kr==older);
        assert(globals.lru[w16_global_block_of(&globals,older)-globals.blocks]==globals.stamp);
        ka[0]=0xffff;assert(ui.ops.kernel(&binding,164,ka,&kr) && kr==0x87);
        assert(!w16_global_free(&globals,older) && !w16_global_free(&globals,newer));
        tasks[0].regs.ds=saved;tasks[0].module=0x97;
        ka[0]=0x87;ka[1]=0x10;ka[2]=48;assert(ui.ops.kernel(&binding,168,ka,&kr) && kr);
        struct w16_global_block *resource=w16_global_block_of(&globals,(uint16_t)kr);
        assert(resource && resource->owner==0x97 && w16_global_size(&globals,(uint16_t)kr)>=48);
        assert(!w16_global_free(&globals,(uint16_t)kr));
        ka[0]=0x1234;assert(ui.ops.kernel(&binding,168,ka,&kr) && !kr);   /* not an instance: no block */
        local=(struct w16_local_heap){0};
        tasks[0].module=0;tasks[0].psp=0;tasks[1].instance=0x8f;
    }
    uint8_t bytes[512];memset(bytes,0xa5,sizeof(bytes));
    assert(w16ui_write(&ui,temp,bytes,512));memset(bytes,0,sizeof(bytes));assert(w16ui_read(&ui,temp,bytes,512) && bytes[511]==0xa5);
    uint32_t base;assert(!w16_sel_get_base(&selectors,temp>>16,&base));
    unsigned page=(base-W16_MOCK_LINEAR_BASE)/4096;mock.committed[page]=2;
    assert(w16ui_read(&ui,temp,bytes,1) && !w16ui_write(&ui,temp,bytes,1));mock.committed[page]=1;
    assert(!w16ui_read(&ui,(temp&0xffff0000u)|65530,bytes,8));
    uint16_t code;assert(!w16_sel_alias(&selectors,temp>>16,true,&code));
    assert(!w16ui_write(&ui,w16_far(code,0),bytes,1));assert(!w16_sel_free(&selectors,code));
    struct w16_moduleentry module={.size=276};assert(w16ui_write(&ui,temp,&module,sizeof(module)));
    uint32_t a[]={temp,0,0,0},result;
    assert(ui.ops.toolhelp(&binding,59,a,&result) && result==1);
    assert(w16ui_read(&ui,temp,&module,sizeof(module)) && module.usage==2 && !strcmp(module.name,"FIXTURE") && !module.next);
    assert(ui.ops.toolhelp(&binding,60,a,&result) && !result);
    struct w16_taskentry task={.size=40};assert(w16ui_write(&ui,temp,&task,sizeof(task)));
    assert(ui.ops.toolhelp(&binding,63,a,&result) && result==1);
    assert(w16ui_read(&ui,temp,&task,sizeof(task)) && task.task==0x77 && task.next==0x7f);
    assert(ui.ops.toolhelp(&binding,64,a,&result) && result==1);
    assert(w16ui_read(&ui,temp,&task,sizeof(task)) && task.task==0x7f && !task.next);
    assert(ui.ops.toolhelp(&binding,64,a,&result) && !result);
    struct w16_globalinfo info={.size=10};assert(w16ui_write(&ui,temp,&info,sizeof(info)));
    assert(ui.ops.toolhelp(&binding,53,a,&result) && result);
    assert(w16ui_read(&ui,temp,&info,sizeof(info)) && info.items==1 && info.free_items==2047);
    struct w16ui_message m={1,0x111,2,0x11223344};
    assert(ui.ops.enter16(&binding,0x008f0040,0x87,&m,&result) && result==0x55667788 && tasks[0].regs.eax==0x12345678);
    assert(ui.ops.enter16_typed(&binding,0x008f0040,0x87,W16UI_PROC_TIMER,&m,&result));
    assert(ui.ops.enter16_typed(&binding,0x008f0040,0x87,W16UI_PROC_DIALOG,&m,&result));
    assert(w16ui_runtime_post_allowed(&binding,0x77,7) && !w16ui_runtime_post_allowed(&binding,0x77,8));
    assert(!ui.ops.queue_size(&binding,0) && !ui.ops.queue_size(&binding,121) && ui.ops.queue_size(&binding,120));
    assert(w16ui_runtime_post_allowed(&binding,0x77,119) && !w16ui_runtime_post_allowed(&binding,0x77,120));
    ui.ops.free_temporary(&binding,temp);assert(!w16ui_read(&ui,temp,bytes,1) && !globals.live);
    uint16_t huge;assert(!w16_global_alloc(&globals,0,0x21000,0x77,&huge));
    uint32_t far;assert(!w16_global_lock(&globals,huge,&far));
    uint8_t *data=malloc(0x21000);assert(data);memset(data,0x7e,0x21000);
    assert(w16ui_write_huge(&ui,far,data,0x21000));memset(data,0,0x21000);
    assert(w16ui_read_huge(&ui,far+65000,data,66000) && data[65999]==0x7e);
    assert(!w16ui_read_huge(&ui,far+65000,data,0x21000));
    assert(!w16_global_free(&globals,huge));free(data);
    /* A full fresh-context lifecycle, with no live descriptors/blocks after
     * each normal or revoked temporary-buffer return. */
    for(unsigned cycle=0;cycle<100;cycle++) {
        w16ui_init(&ui,0,&binding,cycle+1);assert(w16ui_runtime_bind(&binding,&ui));
        assert(ui.ops.temporary(&binding,128,&temp));
        if(cycle&1)w16ui_shutdown(&ui);
        ui.ops.free_temporary(&binding,temp);w16ui_runtime_unbind(&binding);
        if(globals.live || globals.committed || selectors.used!=W16_LDT_RESERVED || mock.meta_live)
            fprintf(stderr,"ledger %u: blocks=%u bytes=%u selectors=%u meta=%u\n",cycle,globals.live,globals.committed,selectors.used,mock.meta_live);
        assert(!globals.live && !globals.committed && selectors.used==W16_LDT_RESERVED && !mock.meta_live);
    }
    uint8_t emitted[64];
    static const uint8_t expected[]={0x55,0x89,0xe5,0xff,0x75,0x14,0xff,0x75,0x10,0xff,0x75,0x0c,
        0xff,0x75,0x08,0x68,0xbb,0xaa,0,0,0x68,0x66,0,0x77,0x88,0x68,0x44,0x33,0x22,0x11,
        0xb8,0x88,0x77,0x66,0x55,0xff,0xd0,0xc9,0xc2,0x10,0};
    assert(w16ui_runtime_emit_callback(emitted,0x11223344,0x88770066,0xaabb,0x55667788));
    assert(!memcmp(emitted,expected,sizeof(expected)));
    for(unsigned i=sizeof(expected);i<64;i++)assert(emitted[i]==0xcc);
    assert(w16ui_runtime_emit_abort(emitted,0x11223344,0x88770066,0xaabb,0x55667788));
    const uint8_t abort_head[]={0x55,0x89,0xe5,0xff,0x75,0x0c,0xff,0x75,0x08};
    assert(!memcmp(emitted,abort_head,sizeof(abort_head)) && emitted[32]==0xc2 && emitted[33]==8 && !emitted[34]);
    /* fx-pointprint c34: the MSGBOXCALLBACK entry: one stdcall argument, RET 4 */
    static const uint8_t help_expected[]={0x55,0x89,0xe5,0xff,0x75,0x08,0x68,0xbb,0xaa,0,0,0x68,0x66,0,0x77,0x88,
        0x68,0x44,0x33,0x22,0x11,0xb8,0x88,0x77,0x66,0x55,0xff,0xd0,0xc9,0xc2,4,0};
    assert(w16ui_runtime_emit_help(emitted,0x11223344,0x88770066,0xaabb,0x55667788));
    assert(!memcmp(emitted,help_expected,sizeof(help_expected)));
    for(unsigned i=sizeof(help_expected);i<64;i++)assert(emitted[i]==0xcc);
    w16ui_init(&ui,0,&binding,100);assert(w16ui_runtime_bind(&binding,&ui));
    binding.procedure_count=2;
    for(unsigned i=0;i<2;i++){binding.procedures[i].procedure=0x008f0040;binding.procedures[i].kind=W16UI_PROC_WINDOW;binding.procedures[i].instance=0x87;}
    binding.procedures[0].live=0;binding.procedures[1].live=1;
    assert(!w16ui_runtime_callback_target(&binding,1,W16UI_PROC_WINDOW,0x87,&result));
    assert(w16ui_runtime_callback_target(&binding,2,W16UI_PROC_WINDOW,0x87,&result) && result==0x008f0040);
    binding.procedure_count=0;binding.procedures[1].live=0;
    assert(!w16_stubs_init(&stubs,&globals));binding.stubs=&stubs;
    w16ui_init(&ui,0,&binding,101);assert(w16ui_runtime_bind(&binding,&ui));
    uint32_t farproc;assert(w16ui_callback16(&ui,0x12345678,&farproc));
    int32_t index=w16_stubs_lookup(&stubs,farproc>>16,farproc&65535);assert(index>0);
    const struct w16_export *export=stubs.entries[index].export_entry;
    assert(export->arg_bytes==10 && export->kind==W16_EXPORT_STUB && export->convention==W16_CC_PASCAL);
    assert(ui.ops.temporary(&binding,10,&temp));
    const uint8_t stack[]={0x88,0x77,0x66,0x55,0x44,0,0x11,1,0x33,0};assert(w16ui_write(&ui,temp,stack,10));
    typedef uint32_t (*invoke_fn)(struct w16ui *,const struct w16_export *,uint32_t,uint32_t *);
    assert(!((invoke_fn)export->implementation)(&ui,export,temp,&result) && result==0xabcdef01);
    /* fx-accmisc (acc-t23 acc-win16-install, run 68373420): USER32's caret blink is a
     * native TIMERPROC (user32/classic.c caret_timer). A Win16 program with a focused
     * EDIT gets its WM_TIMER from GetMessage: reverse.c gives lParam a W16NAT stub,
     * and DispatchMessage converts the message back. The stub must name the same
     * native procedure for every procedure kind and instance (Wine 10.0 user.exe16
     * WINPROC_AllocProc16, "check if the function is already a win proc"), never a
     * new 16-bit relay into the stub: that relay re-entered W16NAT.1 with lParam =
     * dwTime, failed "win16-callback-selector" and the program "performed an
     * illegal operation". */
    {
        const uintptr_t caret_timer=0x0badf00d;
        const struct w16ui_call posted={0,0x113,0xfffe,(LPARAM)caret_timer};
        struct w16ui_message guest;
        assert(w16ui_pack16(&ui,&posted,&guest) && guest.message==0x113 && guest.wparam==0xfffe);
        assert(w16_stubs_lookup(&stubs,guest.lparam>>16,guest.lparam&65535)>0);
        uint32_t again;assert(w16ui_callback16(&ui,caret_timer,&again) && again==guest.lparam);
        unsigned relays=binding.procedure_count;
        struct w16ui_scope scope;
        ui.error=0;ui.reason=0;
        if(!w16ui_begin(&ui,&scope,&guest,0,0))
            fprintf(stderr,"WM_TIMER dispatch conversion failed: %s:%u\n",ui.reason?ui.reason:"?",ui.error);
        assert(!ui.reason);
        assert(!scope.call.hwnd && scope.call.message==0x113 && scope.call.wparam==0xfffe);
        assert((uintptr_t)scope.call.lparam==caret_timer);
        w16ui_cancel(&ui,&scope);
        static const unsigned kinds[]={W16UI_PROC_WINDOW,W16UI_PROC_DIALOG,W16UI_PROC_TIMER,W16UI_PROC_WORDBREAK,W16UI_PROC_ABORT,W16UI_PROC_HELP};
        for(unsigned k=0;k<sizeof(kinds)/sizeof(kinds[0]);k++) {
            uintptr_t back=0;
            assert(w16ui_callback32_as(&ui,guest.lparam,0,kinds[k],&back) && back==caret_timer);
            assert(w16ui_callback32_as(&ui,guest.lparam,0x87,kinds[k],&back) && back==caret_timer);
        }
        assert(binding.procedure_count==relays && !ui.reason);
        /* The same procedure called by 16-bit code as TimerProc(hwnd,WM_TIMER,id,dwTime)
         * (CallWindowProc or the W16NAT stub itself): dwTime (80 s, the trial's uptime)
         * reaches the native procedure unchanged, a known far pointer as its native. */
        struct w16ui_message called=guest;called.lparam=0x00013880;
        assert(w16ui_begin(&ui,&scope,&called,caret_timer,0) && !ui.reason);
        assert(scope.call.message==0x113 && (uint32_t)scope.call.lparam==0x00013880);
        w16ui_cancel(&ui,&scope);
        called.lparam=guest.lparam;
        assert(w16ui_begin(&ui,&scope,&called,caret_timer,0) && (uintptr_t)scope.call.lparam==caret_timer);
        w16ui_cancel(&ui,&scope);
        assert(binding.procedure_count==relays && !ui.reason);
    }
    w16ui_shutdown(&ui);assert(export->kind==W16_EXPORT_REFUSED);
    assert(((invoke_fn)export->implementation)(&ui,export,temp,&result)==6);
    ui.ops.free_temporary(&binding,temp);assert(w16ui_runtime_dispose_callbacks(&binding));
    w16_stubs_destroy(&stubs);
    assert(!globals.live && !globals.committed && selectors.used==W16_LDT_RESERVED && !mock.meta_live);
    free(space);puts("PASS frozen-runtime UI binding: permissions, huge runs, identities, queues, TOOLHELP, callbacks, 100 lifecycles");
    return 0;
}
